/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_card.h"
#include "gcnllr/recompcore_firmware.h"
#include "gcnllr/memory_access.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#define make_directory(p) _mkdir(p)
#define remove_directory(p) _rmdir(p)
#else
#include <unistd.h>
#define make_directory(p) mkdir(p,0700)
#define remove_directory(p) rmdir(p)
#endif
static void create(const char* p,u32 size) {
#ifdef _WIN32
    /* Legacy MSVCRT does not implement fopen's C11 x mode. Preserve exclusive
     * creation on both supported Windows CRTs instead of truncating a file. */
    const int fd=_open(p,_O_WRONLY|_O_BINARY|_O_CREAT|_O_EXCL,_S_IREAD|_S_IWRITE);assert(fd>=0);
    FILE* f=_fdopen(fd,"wb");assert(f);
#else
    FILE* f=fopen(p,"wbx");assert(f);
#endif
    for(u32 i=0;i<size;i++)assert(fputc(0xFF,f)!=EOF);
    assert(!fclose(f));
}
static u8 file_byte(const char* p,u32 address) {
    FILE* f=fopen(p,"rb");assert(f);assert(!fseek(f,address,SEEK_SET));int b=fgetc(f);assert(b!=EOF);fclose(f);return (u8)b;
}
static void program(GcnMemcard* m,u32 address,const u8* bytes) {
    gcn_memcard_set_cs(m,1);u8 header[]={0xF2,(u8)(address>>17),(u8)(address>>9),(u8)((address>>7)&3),(u8)(address&127)};
    for(u32 i=0;i<5;i++)gcn_memcard_transfer_byte(m,header+i);
    for(u32 i=0;i<128;i++){u8 byte=bytes[i];gcn_memcard_transfer_byte(m,&byte);}
    gcn_memcard_set_cs(m,0);
}
static void write_reg(GcnRecompcoreFirmware* f,u32 address,u32 v) {assert(gcn_recompcore_firmware_write(f,address,4,v,0));}
static void send(GcnRecompcoreFirmware* f,u8 b) {write_reg(f,0xCC006810,(u32)b<<24);write_reg(f,0xCC00680C,5);}
static void command(GcnRecompcoreFirmware* f,u8 op,u32 address) {
    write_reg(f,0xCC006800,0x80);send(f,op);send(f,(u8)(address>>17));send(f,(u8)(address>>9));
    send(f,(u8)((address>>7)&3));send(f,(u8)(address&127));
}
static CPUState* observed_cpu;
static u8 pending_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
static unsigned preparations;
static bool reject_observation;
static bool prepare_memory(void* user,u32 offset,u32 size,bool writing) {
    const u8* pattern=user;assert(offset==0x6000 && size==128 && !writing);++preparations;
    if(reject_observation)return false;
    memcpy(observed_cpu->ram+offset,pattern,size);pending_pages[offset/4096]=0;return true;
}
int main(int argc,char** argv) {
    assert(argc==2);const char* path=argv[1];char temporary[4096];
    assert(strlen(path)+32<sizeof temporary);snprintf(temporary,sizeof temporary,"%s.gcnllr-tmp",path);
    create(path,0x80000);
    GcnNativeCard* store=gcn_native_card_open(path);assert(store);
    assert(!gcn_native_card_open(path)); /* another writer cannot mount it */
    GcnMemcard* card=gcn_native_card_device(store);assert(card->size_bytes==0x80000 && !card->dirty);
    u8 pattern[128];for(u32 i=0;i<128;i++)pattern[i]=(u8)(i^0x5A);
    program(card,0x2000,pattern);assert(card->dirty && !memcmp(card->data+0x2000,pattern,128));
    assert(file_byte(path,0x2000)==0xFF); /* flush is deliberately coalesced */
    create(temporary,8); /* Unique shared temporaries leave old sidecars intact. */
    char retained[4096];snprintf(retained,sizeof retained,"%s.retained",path);
    assert(!rename(path,retained));assert(!make_directory(path));
    assert(!gcn_native_card_flush(store) && card->dirty);
    assert(file_byte(retained,0x2000)==0xFF && file_byte(temporary,0)==0xFF);
    assert(!remove_directory(path));assert(!rename(retained,path));
    assert(gcn_native_card_flush(store) && !card->dirty);
    assert(file_byte(temporary,0)==0xFF);assert(!remove(temporary));
    assert(file_byte(path,0x2000)==pattern[0] && file_byte(path,0x2001)==pattern[1]);
    assert(file_byte(path,0x2080)==0xFF && gcn_native_card_close(store));
    store=gcn_native_card_open(path);assert(store);
    assert(!memcmp(gcn_native_card_device(store)->data+0x2000,pattern,128));assert(gcn_native_card_close(store));

    /* Exercise the same flash program and DMA read over actual EXI registers,
     * then reopen the backing store after the firmware provider is destroyed. */
    CPUState cpu;assert(cpu_init(&cpu));u8* ipl=calloc(1,0x200000);assert(ipl);
    GcnFirmwareConfig config={0};config.cpu=&cpu;config.scrambled_ipl=ipl;config.ipl_size=0x200000;config.memory_card[0]=path;
    GcnRecompcoreFirmware* f=gcn_recompcore_firmware_create(&config);free(ipl);assert(f);
    command(f,0xF2,0x3000);for(u32 i=0;i<128;i++)send(f,pattern[i]);write_reg(f,0xCC006800,0);
    assert(gcn_recompcore_firmware_flush(f,0,true));
    assert(gcn_recompcore_firmware_stats(f).card_flushes==1 && file_byte(path,0x3000)==pattern[0]);
    command(f,0x52,0x3000);for(u32 i=0;i<4;i++)send(f,0);
    write_reg(f,0xCC006804,0x4000);write_reg(f,0xCC006808,128);write_reg(f,0xCC00680C,3);
    assert(!memcmp(cpu.ram+0x4000,pattern,128));write_reg(f,0xCC006800,0);
    /* Card program must observe actual pending GPU-produced MEM1 bytes,
     * and a failed observation must never program the stale RAM sentinel. */
    observed_cpu=&cpu;memset(cpu.ram+0x6000,0xa5,128);pending_pages[6]=1;
    gcn_native_memory_bind(pending_pages,prepare_memory,pattern);
    command(f,0xf2,0x3100);write_reg(f,0xCC006804,0x6000);write_reg(f,0xCC006808,128);
    write_reg(f,0xCC00680C,7);write_reg(f,0xCC006800,0);
    assert(preparations==1 && gcn_recompcore_firmware_flush(f,0,true));
    for(u32 i=0;i<128;i++)assert(file_byte(path,0x3100+i)==pattern[i]);
    pending_pages[6]=1;reject_observation=true;memset(cpu.ram+0x6000,0xa5,128);
    command(f,0xf2,0x3180);write_reg(f,0xCC006804,0x6000);write_reg(f,0xCC006808,128);
    write_reg(f,0xCC00680C,7);write_reg(f,0xCC006800,0);
    assert(preparations==2 && gcn_recompcore_firmware_flush(f,0,true));
    for(u32 i=0;i<128;i++)assert(file_byte(path,0x3180+i)==0xff);
    pending_pages[6]=0;gcn_native_memory_bind(NULL,NULL,NULL);
    gcn_recompcore_firmware_destroy(f);cpu_free(&cpu);
    store=gcn_native_card_open(path);assert(store);
    assert(!memcmp(gcn_native_card_device(store)->data+0x3000,pattern,128));assert(gcn_native_card_close(store));
    assert(!remove(path));create(path,8);assert(!gcn_native_card_open(path));
    assert(file_byte(path,0)==0xFF);assert(!remove(path));
#ifndef _WIN32
    snprintf(temporary,sizeof temporary,"%s.gcnllr-lock",path);assert(!remove(temporary));
#endif
    puts("native card: exclusive writer, no autoformat, atomic failure preservation, native EXI program/DMA and reopen passed");return 0;
}
