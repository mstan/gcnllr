/* SPDX-License-Identifier: MIT */
#include "gcnllr/memory_watch.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static DWORD WINAPI write_page(void* data) {
    volatile uint32_t* word=data;
    for(uint32_t i=0;i<100;i++)*word=i;
    return 0;
}
#endif
int main(void) {
    uint64_t epoch=0;
    assert(!gcn_memory_watch_epoch(NULL,0,1,&epoch));
    assert(!gcn_memory_watch_snapshot_dirty(NULL,NULL,0));
    assert(!gcn_memory_watch_snapshot_commit(NULL));
    assert(gcn_memory_watch_close(NULL));
    assert(!gcn_memory_watch_snapshot_dirty_range(NULL,0,4096,NULL,1));
    if(!gcn_memory_watch_available()) {
        void* bytes=malloc(32768);assert(bytes);
        assert(!gcn_memory_watch_open(bytes,32768));free(bytes);
        puts("portable memory generations: actual-content fallback selected");return 0;
    }
#ifdef _WIN32
    SYSTEM_INFO info;GetSystemInfo(&info);const uint32_t page=info.dwPageSize;
    uint8_t* bytes=VirtualAlloc(NULL,page*3,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);assert(bytes);
    memset(bytes,0,page*3);
    assert(!gcn_memory_watch_open(bytes+1,page));
    GcnMemoryWatch* w=gcn_memory_watch_open(bytes,page*3);assert(w);
    assert(!gcn_memory_watch_open(bytes,page*3));
    uint64_t a,b,c;
    assert(gcn_memory_watch_epoch(w,0,page,&a));
    assert(!gcn_memory_watch_stats(w).write_faults);
    SetLastError(0x12345678u);
    *(volatile uint32_t*)(bytes+16)=123;
    assert(GetLastError()==0x12345678u);
    assert(*(volatile uint32_t*)(bytes+16)==123);
    assert(gcn_memory_watch_epoch(w,0,page,&b) && b>a);
    assert(gcn_memory_watch_epoch(w,0,page,&c) && c==b);
    assert(gcn_memory_watch_epoch(w,page,page,&a));
    *(volatile uint32_t*)(bytes+page+16)=456;
    assert(gcn_memory_watch_epoch(w,0,page*2,&c) && c>b);
    assert(gcn_memory_watch_epoch(w,0,page,&a) && a==b);
    uint8_t copy[64];memset(copy,0xA7,sizeof(copy));
    memcpy(bytes+page-32,copy,sizeof(copy));
    assert(!memcmp(bytes+page-32,copy,sizeof(copy)));
    assert(gcn_memory_watch_epoch(w,0,page*2,&a) && a>c);
    HANDLE threads[2]={CreateThread(NULL,0,write_page,bytes+32,0,NULL),CreateThread(NULL,0,write_page,bytes+page+32,0,NULL)};
    assert(threads[0] && threads[1]);assert(WaitForMultipleObjects(2,threads,TRUE,INFINITE)==WAIT_OBJECT_0);
    CloseHandle(threads[0]);CloseHandle(threads[1]);
    assert(gcn_memory_watch_epoch(w,0,page*2,&b) && b>a);
    assert(*(uint32_t*)(bytes+32)==99 && *(uint32_t*)(bytes+page+32)==99);
    /* An actual kernel file read into a watched buffer must be prepared;
     * raw CPU writes alone cannot observe/recover a rejected kernel probe. */
    char temporary[MAX_PATH],filename[MAX_PATH];
    assert(GetTempPathA(sizeof(temporary),temporary));assert(GetTempFileNameA(temporary,"gcw",0,filename));
    HANDLE file=CreateFileA(filename,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,NULL);assert(file!=INVALID_HANDLE_VALUE);
    DWORD actual;assert(WriteFile(file,copy,sizeof(copy),&actual,NULL) && actual==sizeof(copy));
    LARGE_INTEGER zero;zero.QuadPart=0;assert(SetFilePointerEx(file,zero,NULL,FILE_BEGIN));
    assert(gcn_memory_watch_epoch(w,0,page,&a));
    assert(gcn_memory_watch_prepare_write(w,16,sizeof(copy)));
    assert(ReadFile(file,bytes+16,sizeof(copy),&actual,NULL) && actual==sizeof(copy));
    assert(!memcmp(bytes+16,copy,sizeof(copy)));
    assert(gcn_memory_watch_epoch(w,0,page,&c) && c>a);CloseHandle(file);
    assert(!gcn_memory_watch_epoch(w,page*3,1,&epoch));
    assert(!gcn_memory_watch_epoch(w,1,UINT32_MAX,&epoch));
    assert(!gcn_memory_watch_epoch(w,0,0,&epoch));
    const GcnMemoryWatchStats stats=gcn_memory_watch_stats(w);
    assert(stats.watched_pages==2 && stats.write_faults>=6 && !stats.disabled);
    uint8_t dirty[3];
    assert(!gcn_memory_watch_snapshot_dirty(w,dirty,2));
    assert(gcn_memory_watch_snapshot_dirty(w,dirty,3) && dirty[0] && dirty[1] && dirty[2]);
    assert(gcn_memory_watch_snapshot_commit(w));
    assert(gcn_memory_watch_snapshot_dirty(w,dirty,3));
    assert(!dirty[0] && !dirty[1] && !dirty[2]);
    // A second, disjoint writer domain cannot clear or consume MEM1 writes.
    // The logical image begins 16 bytes into an allocation; its unprotected
    // edges stay dirty and interior flags cover both overlapping OS pages.
    uint8_t* auxiliary=VirtualAlloc(NULL,page*5,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);assert(auxiliary);
    GcnMemoryWatch* other=gcn_memory_watch_open(auxiliary+page,page*3);assert(other);
    assert(!gcn_memory_watch_open(auxiliary,page)); // bounded owner slots
    uint8_t span[4];
    assert(gcn_memory_watch_snapshot_dirty_range(other,page-16,page*4,span,4));
    assert(span[0] && span[1] && span[2] && span[3]);
    assert(gcn_memory_watch_snapshot_commit(other));
    assert(gcn_memory_watch_snapshot_dirty_range(other,page-16,page*4,span,4));
    assert(span[0] && !span[1] && !span[2] && span[3]);
    const uint32_t offsets[]={0,4095,4096,8191,8192,12287,12288,16383};
    for(unsigned i=0;i<sizeof(offsets)/sizeof(*offsets);++i) {
        assert(gcn_memory_watch_snapshot_commit(other));
        *(volatile uint8_t*)(auxiliary+16+offsets[i])^=1;
        assert(gcn_memory_watch_snapshot_dirty_range(other,page-16,page*4,span,4));
        assert(span[offsets[i]/4096]);
        assert(gcn_memory_watch_snapshot_dirty(w,dirty,3));
        assert(!dirty[0] && !dirty[1] && !dirty[2]);
    }
    assert(!gcn_memory_watch_snapshot_dirty_range(other,page-16,page*4,span,3));
    assert(!gcn_memory_watch_snapshot_dirty_range(other,page,page*4,span,4));
    assert(gcn_memory_watch_close(other));assert(VirtualFree(auxiliary,0,MEM_RELEASE));
    bytes[page*2+7]=91;
    assert(gcn_memory_watch_epoch(w,page*2,page,&epoch));
    assert(gcn_memory_watch_snapshot_dirty(w,dirty,3));
    assert(!dirty[0] && !dirty[1] && dirty[2]); // cache rearming must retain dirty writes
    assert(gcn_memory_watch_prepare_write(w,16,sizeof(copy)));
    memcpy(bytes+16,copy,sizeof(copy));
    assert(gcn_memory_watch_snapshot_dirty(w,dirty,3) && dirty[0] && dirty[2]);
    assert(gcn_memory_watch_snapshot_commit(w));
    assert(gcn_memory_watch_snapshot_dirty(w,dirty,3));
    assert(!dirty[0] && !dirty[1] && !dirty[2]);
    assert(gcn_memory_watch_close(w));
    DWORD original;assert(VirtualProtect(bytes,page*3,PAGE_READONLY,&original));
    assert(!gcn_memory_watch_open(bytes,page*3));
    DWORD ignored;assert(VirtualProtect(bytes,page*3,original,&ignored));memset(bytes,0,page*3);
    assert(VirtualFree(bytes,0,MEM_RELEASE));
    puts("memory write watch: raw/native writes, ranges, rearm, parallel writers and restoration passed");
#endif
    return 0;
}
