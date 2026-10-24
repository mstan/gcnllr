/* SPDX-License-Identifier: MIT */
#include "cpu/ipl_font.h"
#include "cpu/interpreter.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while(0)
static CPUState context(CPUState c,u32 character,u16 encoding) {
    c.pc=0x813096F4;c.lr=0x80001000;c.gpr[1]=0x80100000;c.gpr[13]=0x80110000;
    c.gpr[3]=character;c.cycles=0;c.cr=0x12345678;c.xer=0xA0000000;
    const u32 offset=(c.gpr[13]-31828u)&0x1FFFFFFFu;
    c.ram[offset]=encoding>>8;c.ram[offset+1]=encoding;
    for (u32 i=14;i<32;i++) c.gpr[i]=0x12340000+i;
    return c;
}
typedef struct {u8 data[56];unsigned size;} Stream;
static void output(CPUState* c,u32 address,u64 value,u8 size) {
    Stream* stream=c->external_user_data;
    if(address!=0xCC008000u || stream->size+size>sizeof(stream->data)) {stream->size=1000;return;}
    for (unsigned n=0;n<size;n++) stream->data[stream->size++]=(u8)(value>>(8*(size-1-n)));
}
static void put(u8* p,u32 value) {p[0]=value>>24;p[1]=value>>16;p[2]=value>>8;p[3]=value;}
static CPUState quad(CPUState base,unsigned n,Stream* stream) {
    CPUState c=context(base,0,1);c.pc=0x813095A8;
    c.external_write=output;c.external_user_data=stream;
    for(unsigned i=21;i<32;i++) {c.gpr[i]=(n*0x9713u)^(i*0x0197u);put(c.ram+0x10002c+(i-21)*4,0xABC000+i);}
    put(c.ram+0x10005c,0x80001000);
    put(c.ram+0x108330,n*0x123459u);put(c.ram+0x108334,n*0x391728u);
    return c;
}
static void put16(u8* p,u16 value) {p[0]=value>>8;p[1]=value;}
static CPUState text_layout(CPUState base,unsigned n) {
    CPUState c=context(base,0,1);c.pc=0x81308B6C;
    c.gpr[3]=0x80020000;c.gpr[4]=0x80040000;c.gpr[5]=0x80050000;
    c.gpr[6]=n&1u ? 0x80050100:0;c.gpr[7]=n&2u;c.gpr[8]=n&4u;c.gpr[9]=n&8u;
    c.gpr[10]=n%3 ? 0 : n%7+1;
    memset(c.ram+0x20000,0,28);put16(c.ram+0x20008,65535);
    put16(c.ram+0x20016,(u16)((s32)(n%7)-3));put16(c.ram+0x2001A,14+n%3);
    memset(c.ram+0x145F200,0,20);put16(c.ram+0x145F208,12);put16(c.ram+0x145F20A,4);
    put16(c.ram+0x145F210,16);put16(c.ram+0x145F212,16);
    put(c.ram+0x108324,0x80030000);put(c.ram+0x100008,n&1u ? 3:0);
    for(unsigned i=0;i<224;i++) c.ram[0x30000+i]=(u8)(i%5+1);
    for(unsigned i=0;i<n%35;i++) c.ram[0x40000+i]=(u8)(32+(i*7+n)%224);
    c.ram[0x40000+n%35]=0;
    memset(c.ram+0x50000,0xA5,8);memset(c.ram+0x50100,0xA5,8);
    return c;
}
static CPUState placement(CPUState base,unsigned n) {
    CPUState c=context(base,0,1);c.pc=0x81309474;
    c.gpr[3]=n*197;c.gpr[4]=n*83;c.gpr[5]=1+n%64;c.gpr[6]=n%2048;
    memset(c.ram+0x145F200,0,80);put16(c.ram+0x145F208,12+n%8);
    put16(c.ram+0x145F20A,4+n%5);put16(c.ram+0x145F210,16+n%9);
    put16(c.ram+0x145F212,20+n%7);put16(c.ram+0x145F21A,16);
    put16(c.ram+0x145F21E,512);put16(c.ram+0x145F220,512);
    put(c.ram+0x108328,256);put(c.ram+0x10832C,c.gpr[6]/256);
    memset(c.ram+0xFFF80,0xA5,136);return c;
}
int main(int argc,char** argv) {
    CPUState owner;CHECK(cpu_init(&owner));
    for (u32 n=0;n<300;n++) {
        CPUState c=context(owner,n,1),entry=c;
        CHECK(gcn_ipl_font_glyph(&c));CHECK(c.gpr[3]==(n>32 && n<=255 ? n-32 : 0));
        CHECK(c.pc==entry.lr && c.gpr[1]==entry.gpr[1] && c.lr==entry.lr &&
            !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)) && c.xer==entry.xer);
    }
    CPUState c=context(owner,65,1);c.gpr[1]=0;CPUState entry=c;
    CHECK(!gcn_ipl_font_glyph(&c) && !memcmp(&c,&entry,sizeof(c)));
    c=context(owner,65,1);entry=c;CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
    if (argc==2) {
        u8* image=malloc(2097152);CHECK(image);FILE* f=fopen(argv[1],"rb");CHECK(f);
        CHECK(fread(image,1,2097152,f)==2097152);fclose(f);
        memcpy(owner.ram+0x1300000,image+0x820,0x16FFE0);free(image);
        CPUState floor=owner;floor.ram=malloc(owner.ram_size);CHECK(floor.ram);
        memcpy(floor.ram,owner.ram,owner.ram_size);
        unsigned cases=0,cost_mismatches=0;u64 costs[64]={0};
        for (u32 n=0;n<2304;n++) {
            const u32 ch=n<1024 ? n-512u : n<2048 ? 0x8140u+(n-1024u)*11u : n-2048u;
            const u16 encoding=n<1024 ? (u16)(n%2) : 2;
            c=context(owner,ch,encoding);CPUState lle=context(floor,ch,encoding);entry=c;
            if (!gcn_ipl_font(&c)) continue;
            unsigned steps=0;while (lle.pc!=entry.lr && steps++<128) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=128 && !lle.exception && c.pc==lle.pc && c.gpr[3]==lle.gpr[3]);
            if (c.cycles!=lle.cycles) {
                if (c.cycles<64 && lle.cycles<64 && !(costs[c.cycles]&(1ull<<lle.cycles))) {
                    fprintf(stderr,"cost ch=%08x encoding=%u native=%llu floor=%llu\n",ch,encoding,(unsigned long long)c.cycles,(unsigned long long)lle.cycles);
                    costs[c.cycles]|=1ull<<lle.cycles;
                }
                ++cost_mismatches;
            }
            CHECK(c.gpr[1]==entry.gpr[1] && c.lr==entry.lr && !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)));
            CHECK(c.cr==lle.cr && c.xer==lle.xer);
            ++cases;
        }
        for (unsigned which=0;which<2;which++) {
            const u32 address=which ? 0x130B3E4u : 0x13096F4u,size=which ? 8u : 264u;
            for (u32 i=0;i<size;i++) {
                owner.ram[address+i]^=1;c=context(owner,65,1);entry=c;
                CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
                owner.ram[address+i]^=1;
            }
        }
        printf("Actual firmware glyph oracle: %u cases; exact glyph and instruction cost\n",cases);
        CHECK(!cost_mismatches);
        for(unsigned n=0;n<16;n++) {
            c=context(owner,65,(u16)(n*4369u));c.pc=0x8130B3E4;
            CPUState lle=context(floor,65,(u16)(n*4369u));lle.pc=c.pc;
            CHECK(gcn_ipl_font(&c));unsigned steps=0;
            while(lle.pc!=0x80001000u && steps++<4) CHECK(gcn_interpreter_step(&lle));
            CHECK(c.pc==lle.pc && c.gpr[3]==lle.gpr[3] && c.cycles==lle.cycles && c.cr==lle.cr && c.xer==lle.xer);
        }
        for(unsigned n=0;n<1024;n++) {
            Stream actual={0},expected={0};c=quad(owner,n,&actual);CPUState lle=quad(floor,n,&expected);
            CHECK(gcn_ipl_font(&c));
            unsigned steps=0;while(lle.pc!=0x80001000u && steps++<128) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=128 && !lle.exception && c.pc==lle.pc && !memcmp(&actual,&expected,sizeof(actual)));
            CHECK(c.gpr[1]==lle.gpr[1] && c.lr==lle.lr && !memcmp(c.gpr+21,lle.gpr+21,11*sizeof(u32)) && c.cr==lle.cr && c.xer==lle.xer);
            if(c.cycles!=lle.cycles) fprintf(stderr,"quad cost native=%llu floor=%llu\n",(unsigned long long)c.cycles,(unsigned long long)lle.cycles);
            CHECK(c.cycles==lle.cycles);
        }
        printf("Actual firmware quad oracle: 1024 cases; exact FIFO, continuation, ABI and instruction cost\n");
        for(unsigned n=0;n<2048;n++) {
            c=placement(owner,n);CPUState lle=placement(floor,n),entry=c;
            CHECK(gcn_ipl_font(&c));unsigned steps=0;
            while(lle.pc!=0x8130958Cu && steps++<128) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=128 && !lle.exception && c.pc==lle.pc);
            CHECK(c.gpr[1]==lle.gpr[1] && !memcmp(c.gpr+21,lle.gpr+21,11*sizeof(u32)) && c.lr==entry.lr);
            CHECK(!memcmp(c.ram+0xFFFA8,lle.ram+0xFFFA8,88) && !memcmp(c.ram+0x100004,lle.ram+0x100004,4));
            CHECK(c.cr==lle.cr && c.xer==lle.xer);
            if(c.cycles!=lle.cycles) fprintf(stderr,"placement cost native=%llu floor=%llu\n",(unsigned long long)c.cycles,(unsigned long long)lle.cycles);
            CHECK(c.cycles==lle.cycles);
        }
        puts("Actual firmware font placement oracle: 2048 exact geometry/stack/flag/cycle cases");
        for(unsigned n=0;n<280;n++) {
            c=placement(owner,1);entry=c;c.ram[0x1309474+n]^=1;
            CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
            c.ram[0x1309474+n]^=1;
        }
        c=placement(owner,1);put(c.ram+0x10832C,9);entry=c;
        CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
        for(unsigned n=0;n<148;n++) {
            owner.ram[0x13095A8+n]^=1;Stream s={0};c=quad(owner,1,&s);entry=c;
            CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)) && !s.size);
            owner.ram[0x13095A8+n]^=1;
        }
        u64 largest_timing_delta=0;
        for(unsigned n=0;n<512;n++) {
            c=text_layout(owner,n);CPUState lle=text_layout(floor,n);entry=c;
            CHECK(gcn_ipl_font(&c));unsigned steps=0;
            while(lle.pc!=entry.lr && steps++<32768) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=32768 && !lle.exception && c.pc==lle.pc && c.gpr[3]==lle.gpr[3]);
            CHECK(!memcmp(owner.ram+0x50000,floor.ram+0x50000,8) && !memcmp(owner.ram+0x50100,floor.ram+0x50100,8));
            CHECK(c.cr==lle.cr && c.xer==lle.xer && c.gpr[1]==entry.gpr[1] && c.lr==entry.lr &&
                !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)));
            const u64 delta=c.cycles>lle.cycles ? c.cycles-lle.cycles:lle.cycles-c.cycles;
            CHECK(delta<=256+32*(n%35));if(delta>largest_timing_delta) largest_timing_delta=delta;
        }
        printf("Actual firmware single-line layout oracle: 512 exact output/ABI cases; largest estimated-cycle difference %llu\n",(unsigned long long)largest_timing_delta);
        static const u32 layout_codes[][2]={{0x1308B6C,832},{0x1308A6C,256},{0x13012F0,8}};
        for(unsigned k=0;k<3;k++) for(unsigned n=0;n<layout_codes[k][1];n++) {
            c=text_layout(owner,1);entry=c;owner.ram[layout_codes[k][0]+n]^=1;
            CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
            owner.ram[layout_codes[k][0]+n]^=1;
        }
        u64 multiline_delta=0;
        for(unsigned n=0;n<4100;n++) {
            c=text_layout(owner,n);CPUState lle=text_layout(floor,n);entry=c;
            for(unsigned which=0;which<2;which++) {
                CPUState* t=which ? &lle:&c;
                t->gpr[7]=(n>>1)&1u;t->gpr[8]=(n>>2)&1u;t->gpr[9]=(n>>3)&1u;
                t->gpr[10]=n%7 ? 0:n%11+1;
                put(t->ram+0x100008,n%4==0 ? 0:n%4==1 ? 1:n%4==2 ? 2:64);
                put16(t->ram+0x20008,n%6==0 ? 0:n%6==1 ? 65535:16+n%200);
                put16(t->ram+0x20018,(u16)((s32)(n%9)-4));
                memset(t->ram+0x50000,0xA5,130);memset(t->ram+0x50100,0xA5,8);
                const unsigned length=n>=4096 ? 80:n%75;
                for(unsigned i=0;i<length;i++) t->ram[0x40000+i]=(i+n)%11==0 ? 10:32+(i*3+n)%224;
                t->ram[0x40000+length]=0;
                if(n>=4096) {
                    t->gpr[7]=t->gpr[8]=1;t->gpr[9]=t->gpr[10]=0;
                    put(t->ram+0x100008,n==4096 ? 0:n==4097 ? 64:n-4097);
                    put16(t->ram+0x20008,0);put16(t->ram+0x20016,0);put16(t->ram+0x20018,20);
                    memset(t->ram+0x40000,'A',length);
                }
            }
            entry=c;CHECK(gcn_ipl_font(&c));unsigned steps=0;
            while(lle.pc!=entry.lr && steps++<131072) CHECK(gcn_interpreter_step(&lle));
            if(c.gpr[3]!=lle.gpr[3] || memcmp(c.ram+0x50000,lle.ram+0x50000,130) || memcmp(c.ram+0x50100,lle.ram+0x50100,8))
                fprintf(stderr,"multiline n=%u height=%u/%u\n",n,c.gpr[3],lle.gpr[3]);
            CHECK(steps<=131072 && !lle.exception && c.pc==lle.pc && c.gpr[3]==lle.gpr[3]);
            CHECK(!memcmp(c.ram+0x50000,lle.ram+0x50000,130) && !memcmp(c.ram+0x50100,lle.ram+0x50100,8));
            CHECK(c.cr==lle.cr && c.xer==lle.xer && c.gpr[1]==entry.gpr[1] && c.lr==entry.lr &&
                !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)));
            u64 delta=c.cycles>lle.cycles ? c.cycles-lle.cycles:lle.cycles-c.cycles;
            if(delta>multiline_delta) multiline_delta=delta;
        }
        printf("Actual firmware multiline/wrapped layout oracle:4100 exact output/ABI cases; largest estimated-cycle difference %llu\n",(unsigned long long)multiline_delta);
        c=text_layout(owner,1);c.gpr[5]=c.gpr[3];entry=c;
        CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
        c=text_layout(owner,1);put16(c.ram+0x1083AC,2);entry=c;CHECK(!gcn_ipl_font(&c) && !memcmp(&c,&entry,sizeof(c)));
        free(floor.ram);
    }
    cpu_free(&owner);return 0;
}
