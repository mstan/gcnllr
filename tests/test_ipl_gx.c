/* SPDX-License-Identifier: MIT */
#include "cpu/ipl_gx.h"
#include "cpu/interpreter.h"
#include "memory/memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while (0)
typedef struct {u32 address[128],value[128];u8 size[128];unsigned count;} Writes;
static void output(CPUState* c,u32 a,u64 v,u8 size) {
    Writes* w=c->external_user_data;
    if(w->count<128) {unsigned n=w->count;w->address[n]=a;w->value[n]=(u32)v;w->size[n]=size;}
    w->count++;
}
static void put(u8* p,u32 x) {p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;}
static u32 get(const u8* p) {return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static CPUState context(CPUState c,Writes* w,u32 stage,u32 coord,u32 map,u32 channel) {
    c.pc=0x8134D934;c.lr=0x80001000;c.cycles=0;c.gpr[13]=0x80110000;
    c.gpr[3]=stage;c.gpr[4]=coord;c.gpr[5]=map;c.gpr[6]=channel;
    c.cr=0x12345678;c.xer=0xA0000000;c.external_write=output;c.external_user_data=w;
    put(c.ram+0x108168,0x80020000);
    static const u32 channels[9]={0,1,0,1,0,1,7,5,6};
    for (unsigned i=0;i<9;i++) put(c.ram+0x13A7808+i*4,channels[i]);
    return c;
}
static CPUState batch(CPUState base,Writes* writes,unsigned n,int texture) {
    CPUState c=context(base,writes,0,0,0,0);c.pc=texture ? 0x8134C924u:0x8134CCF8u;
    c.gpr[1]=0x80100000;
    memset(c.ram+0x20000,n*37u,0x4F0);memset(c.ram+0x30000,n*19u,32);
    put(c.ram+0x2040C,0x81348034u);put(c.ram+0x204EC,n*0x197u);put(c.ram+0x202C4,n);
    c.ram[0x3001F]|=2;put(c.ram+0x30014,n%8);
    for(unsigned i=0;i<48;i++) c.ram[0x108170+i]=(u8)(0x80+i);
    if(texture) {c.gpr[3]=0x80030000;c.gpr[4]=n%8;}
    else {
        const unsigned indirect=n%5,tev=(n/5)%16;
        put(c.ram+0x20200,(indirect<<16)|(tev<<10));
        put(c.ram+0x204D8,n%11==0 ? 255u : n%4==0 ? 0 : (n*71u)&255u);
        for(unsigned i=0;i<16;i++) put(c.ram+0x20498+i*4,(n+i)%7==0 ? 255 : ((n+i)%8)|((n&1u)<<8));
    }
    return c;
}
int main(int argc,char** argv) {
    CPUState owner;CHECK(cpu_init(&owner));Writes writes={0};
    for (unsigned stage=0;stage<2;stage++) {
        CPUState c=context(owner,&writes,stage,5,3,4);writes=(Writes){0};
        put(c.ram+0x200FC,0x28ABCDEF);put(c.ram+0x204EC,0xA0);
        CHECK(gcn_ipl_gx_tev_order(&c));
        CHECK(get(c.ram+0x200FC)==(stage ? 0x2886BDEFu : 0x28ABCC6Bu));
        CHECK(get(c.ram+0x20498+stage*4)==3 && get(c.ram+0x204EC)==0xA1);
        CHECK(writes.count==2 && writes.size[0]==1 && writes.value[0]==0x61 && writes.size[1]==4);
        CHECK(writes.address[0]==0xCC008000 && writes.address[1]==0xCC008000);
        CHECK(writes.value[1]==get(c.ram+0x200FC) && c.pc==c.lr);
    }
    CPUState c=context(owner,&writes,16,0,0,0),before=c;writes=(Writes){0};
    CHECK(!gcn_ipl_gx_tev_order(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
    c=context(owner,&writes,0,0,0,9);before=c;
    CHECK(!gcn_ipl_gx_tev_order(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
    c=context(owner,&writes,0,0,0,0);put(c.ram+0x108168,0x817FFFFC);before=c;
    CHECK(!gcn_ipl_gx_tev_order(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
    c=context(owner,&writes,0,0,0,0);before=c;
    CHECK(!gcn_ipl_gx(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
    if (argc==2) {
        u8* image=malloc(2097152);CHECK(image);FILE* f=fopen(argv[1],"rb");CHECK(f);
        CHECK(fread(image,1,2097152,f)==2097152);fclose(f);
        memcpy(owner.ram+0x1300000,image+0x820,0x16FFE0);free(image);
        CPUState floor=owner;floor.ram=malloc(owner.ram_size);CHECK(floor.ram);
        memcpy(floor.ram,owner.ram,owner.ram_size);
        const unsigned maps[]={0,1,2,3,4,5,6,7,8,9,255,256,257,258,259,260,261,262,263};
        unsigned cases=0;
        for (unsigned n=0;n<4096;n++) {
            const unsigned stage=n%16,coord=(n/16)%10,map=maps[(n/7)%19],channel=(n/11)%10;
            Writes native={0},interpreted={0};
            memset(owner.ram+0x20000,(n*37)&255,0x500);
            memcpy(floor.ram+0x20000,owner.ram+0x20000,0x500);
            c=context(owner,&native,stage,coord,map,channel==9 ? 255 : channel);
            CPUState lle=context(floor,&interpreted,stage,coord,map,channel==9 ? 255 : channel),entry=c;
            CHECK(gcn_ipl_gx(&c));
            unsigned steps=0;while(lle.pc!=lle.lr && steps++<128) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=128 && !lle.exception && c.pc==lle.pc);
            CHECK(!memcmp(&native,&interpreted,sizeof(native)));
            CHECK(!memcmp(owner.ram+0x20000,floor.ram+0x20000,0x500));
            if(c.cycles!=lle.cycles) fprintf(stderr,"cost stage=%u coord=%u map=%u channel=%u native=%llu floor=%llu\n",stage,coord,map,channel,(unsigned long long)c.cycles,(unsigned long long)lle.cycles);
            CHECK(c.cycles==lle.cycles && c.cr==lle.cr && c.xer==lle.xer);
            CHECK(!memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)) && c.gpr[1]==entry.gpr[1] &&
                c.gpr[2]==entry.gpr[2] && c.gpr[13]==entry.gpr[13] && c.lr==entry.lr);
            cases++;
        }
        for (unsigned i=0;i<404;i++) {
            writes=(Writes){0};c=context(owner,&writes,0,0,0,0);before=c;
            c.ram[0x134D934+i]^=1;CHECK(!gcn_ipl_gx(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
            c.ram[0x134D934+i]^=1;
        }
        printf("Actual firmware TEV order oracle: %u cases; exact memory, FIFO, cycles, CR and XER\n",cases);
        for(unsigned texture=0;texture<2;texture++) {
            unsigned cost_mismatches=0;long long seen[16]={0};unsigned seen_count=0;
            for(unsigned n=0;n<2048;n++) {
                Writes actual={0},expected={0};c=batch(owner,&actual,n,texture);
                CPUState lle=batch(floor,&expected,n,texture),entry=c;
                CHECK(gcn_ipl_gx(&c));unsigned steps=0;
                while(lle.pc!=entry.lr && steps++<4096) CHECK(gcn_interpreter_step(&lle));
                CHECK(steps<=4096 && !lle.exception && c.pc==lle.pc);
                CHECK(!memcmp(&actual,&expected,sizeof(actual)));
                CHECK(!memcmp(owner.ram+0x20000,floor.ram+0x20000,0x4F0));
                CHECK(!memcmp(owner.ram+0x30000,floor.ram+0x30000,32));
                CHECK(c.cr==lle.cr && c.xer==lle.xer && c.lr==entry.lr && c.gpr[1]==entry.gpr[1] &&
                    !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)));
                if(c.cycles!=lle.cycles) {
                    const long long delta=(long long)lle.cycles-(long long)c.cycles;
                    unsigned i=0;while(i<seen_count && seen[i]!=delta)i++;
                    if(i==seen_count && seen_count<16) {
                        seen[seen_count++]=delta;
                        fprintf(stderr,"cost texture=%u n=%u native=%llu floor=%llu delta=%lld\n",texture,n,(unsigned long long)c.cycles,(unsigned long long)lle.cycles,delta);
                    }
                    cost_mismatches++;
                }
            }
            CHECK(!cost_mismatches);
            printf("Actual firmware %s oracle: 2048 cases; exact GXData, FIFO, ABI, cycles and flags\n",texture ? "texture load":"SU batch");
        }
        static const u32 code[][3]={
            {0x134C924,84,1},{0x134C788,412,1},{0x1348034,124,1},{0x134C780,8,1},
            {0x134CCF8,364,0},{0x134CC34,196,0}};
        unsigned begin_cost_mismatches=0;
        for(unsigned n=0;n<2048;n++) {
            Writes actual={0},expected={0};c=batch(owner,&actual,n,0);
            CPUState lle=batch(floor,&expected,n,0);
            c.pc=lle.pc=0x8134B1B8;c.gpr[3]=lle.gpr[3]=0x80+(n%8)*8;
            c.gpr[4]=lle.gpr[4]=n%8;c.gpr[5]=lle.gpr[5]=(n*17)%65536;
            put(c.ram+0x204EC,n&1u);put(lle.ram+0x204EC,n&1u);CPUState entry=c;
            CHECK(gcn_ipl_gx(&c));unsigned steps=0;
            while(lle.pc!=entry.lr && steps++<4096) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=4096 && !lle.exception && c.pc==lle.pc);
            CHECK(!memcmp(&actual,&expected,sizeof(actual)) && !memcmp(c.ram+0x20000,lle.ram+0x20000,0x4F0));
            CHECK(c.cr==lle.cr && c.xer==lle.xer && c.lr==entry.lr && c.gpr[1]==entry.gpr[1] &&
                  !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)));
            if(c.cycles!=lle.cycles) {
                if(begin_cost_mismatches++<4) fprintf(stderr,"begin cost dirty=%u native=%llu floor=%llu\n",n&1u,(unsigned long long)c.cycles,(unsigned long long)lle.cycles);
            }
        }
        CHECK(!begin_cost_mismatches);
        puts("Actual firmware GXBegin oracle: 2048 exact GXData/FIFO/ABI/cycle/flag cases");
        for(unsigned n=0;n<3;n++) {
            writes=(Writes){0};c=batch(owner,&writes,1,0);c.pc=0x8134B1B8;
            c.gpr[3]=0x80;c.gpr[4]=1;c.gpr[5]=4;put(c.ram+0x204EC,1);
            if(n==0) put(c.ram+0x204EC,2);
            if(n==1) c.gpr[1]=0x80020100;
            if(n==2) put(c.ram+0x20498,8);
            before=c;CHECK(!gcn_ipl_gx(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
        }
        for(unsigned n=0;n<200;n++) {
            writes=(Writes){0};c=batch(owner,&writes,1,0);c.pc=0x8134B1B8;
            c.gpr[3]=0x80;c.gpr[4]=1;c.gpr[5]=4;before=c;
            c.ram[0x134B1B8+n]^=1;
            CHECK(!gcn_ipl_gx(&c) && !memcmp(&c,&before,sizeof(c)) && !writes.count);
            c.ram[0x134B1B8+n]^=1;
        }
        for(unsigned k=0;k<sizeof(code)/sizeof(*code);k++) for(u32 n=0;n<code[k][1];n++) {
            Writes writes={0};c=batch(owner,&writes,1,code[k][2]);CPUState entry=c;
            owner.ram[code[k][0]+n]^=1;
            CHECK(!gcn_ipl_gx(&c) && !memcmp(&c,&entry,sizeof(c)) && !writes.count);
            owner.ram[code[k][0]+n]^=1;
        }
        Writes writes={0};c=batch(owner,&writes,1,1);c.gpr[4]=8;CPUState entry=c;
        CHECK(!gcn_ipl_gx_tex_load(&c) && !memcmp(&c,&entry,sizeof(c)) && !writes.count);
        c=batch(owner,&writes,1,1);put(c.ram+0x2040C,0x81348038);entry=c;
        CHECK(!gcn_ipl_gx_tex_load(&c) && !memcmp(&c,&entry,sizeof(c)) && !writes.count);
        c=batch(owner,&writes,1,1);c.ram[0x3001F]&=~2u;entry=c;
        CHECK(!gcn_ipl_gx_tex_load(&c) && !memcmp(&c,&entry,sizeof(c)) && !writes.count);
        for(unsigned texture=0;texture<2;texture++) {
            c=batch(owner,&writes,1,texture);c.gpr[1]=0x80020100;entry=c;
            CHECK(!(texture ? gcn_ipl_gx_tex_load(&c):gcn_ipl_gx_su(&c)) && !memcmp(&c,&entry,sizeof(c)) && !writes.count);
        }
        free(floor.ram);
    }
    cpu_free(&owner);return 0;
}
