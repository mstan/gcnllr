/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_card.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
typedef HANDLE Lock;
#define NO_LOCK INVALID_HANDLE_VALUE
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
typedef int Lock;
#define NO_LOCK (-1)
#endif
struct GcnNativeCard {GcnMemcard device;char *path,*temporary,*lock_path;Lock lock;};
static char* suffix(const char* path,const char* extra) {
    const size_t a=strlen(path),b=strlen(extra);if(a>SIZE_MAX-b-1)return NULL;
    char* result=malloc(a+b+1);if(result){memcpy(result,path,a);memcpy(result+a,extra,b+1);}return result;
}
static Lock lock_writer(const char* path) {
#ifdef _WIN32
    /* CREATE_NEW preserves unexpected existing sidecars. Delete-on-close also
     * releases the sidecar after a process crash; no stale-lock deletion. */
    return CreateFileA(path,GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,NULL);
#else
    int fd=open(path,O_CREAT|O_RDWR,0600);if(fd<0)return NO_LOCK;
    if(flock(fd,LOCK_EX|LOCK_NB)){close(fd);return NO_LOCK;}return fd;
#endif
}
static void unlock_writer(Lock lock) {
    if(lock==NO_LOCK)return;
#ifdef _WIN32
    CloseHandle(lock);
#else
    /* Keep the tiny advisory-lock inode: unlinking it would let a concurrent
     * opener lock another inode for the same image. */
    close(lock);
#endif
}
GcnNativeCard* gcn_native_card_open(const char* path) {
    if(!path || !*path)return NULL;
    GcnNativeCard* s=calloc(1,sizeof(*s));if(!s)return NULL;s->lock=NO_LOCK;
    s->path=suffix(path,"");s->temporary=suffix(path,".gcnllr-tmp");s->lock_path=suffix(path,".gcnllr-lock");
    if(!s->path || !s->temporary || !s->lock_path || (s->lock=lock_writer(s->lock_path))==NO_LOCK)goto failed;
    FILE* file=fopen(path,"rb");if(!file)goto failed;
    if(fseek(file,0,SEEK_END)){fclose(file);goto failed;}
    const long length=ftell(file);
    if(length<0x80000 || length>0x1000000 || ((unsigned long)length&((unsigned long)length-1)) || fseek(file,0,SEEK_SET)) {
        fclose(file);goto failed;
    }
    u8* data=malloc((size_t)length);if(!data){fclose(file);goto failed;}
    const bool loaded=fread(data,1,(size_t)length,file)==(size_t)length && fgetc(file)==EOF && !ferror(file);
    fclose(file);if(!loaded){free(data);goto failed;}
    gcn_memcard_init(&s->device,data,(u32)length);
    return s;
failed:
    fprintf(stderr,"[system-card] cannot mount existing raw image: %s\n",path);
    gcn_native_card_close(s);return NULL;
}
GcnMemcard* gcn_native_card_device(GcnNativeCard* s) {return s?&s->device:NULL;}
bool gcn_native_card_flush(GcnNativeCard* s) {
    if(!s || !s->device.dirty)return true;
    bool ok=false;
#ifdef _WIN32
    HANDLE file=CreateFileA(s->temporary,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE)return false;
    DWORD written=0;
    ok=WriteFile(file,s->device.data,s->device.size_bytes,&written,NULL) && written==s->device.size_bytes && FlushFileBuffers(file);
    if(!CloseHandle(file))ok=false;
    if(ok)ok=MoveFileExA(s->temporary,s->path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
    if(!ok)DeleteFileA(s->temporary); /* only the scratch file created above */
#else
    int fd=open(s->temporary,O_WRONLY|O_CREAT|O_EXCL,0600);if(fd<0)return false;
    size_t done=0;
    while(done<s->device.size_bytes) {
        ssize_t n=write(fd,s->device.data+done,s->device.size_bytes-done);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;done+=(size_t)n;
    }
    ok=done==s->device.size_bytes && fsync(fd)==0;
    if(close(fd))ok=false;
    if(ok)ok=rename(s->temporary,s->path)==0;
    if(!ok)unlink(s->temporary);
#endif
    if(ok)s->device.dirty=0;
    else fprintf(stderr,"[system-card] persistence failed, old image retained: %s\n",s->path);
    return ok;
}
bool gcn_native_card_close(GcnNativeCard* s) {
    if(!s)return true;const bool ok=gcn_native_card_flush(s);
    gcn_memcard_free(&s->device);unlock_writer(s->lock);
    free(s->path);free(s->temporary);free(s->lock_path);free(s);return ok;
}
