/* SPDX-License-Identifier: MIT */
#include "cpu/ipl_math.h"
#include "cpu/interpreter.h"
#include "memory/memory.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while (0)
static u32 random_state=0x31415926;
static u32 random_word(void) {random_state^=random_state<<13;random_state^=random_state>>17;random_state^=random_state<<5;return random_state;}
static void put(u8* p,float v) {u32 b;memcpy(&b,&v,4);p[0]=b>>24;p[1]=b>>16;p[2]=b>>8;p[3]=b;}
static float get(const u8* p) {u32 b=(u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];float f;memcpy(&f,&b,4);return f;}
static CPUState context(CPUState base,int concat,unsigned alias) {
    base.pc=concat ? 0x81339F48u : 0x81339F14u;base.lr=0x80001000;base.cycles=0;
    base.gpr[1]=0x80100000;base.gpr[3]=0x80010000;base.gpr[4]=0x80010100;
    base.gpr[5]=alias==1 ? base.gpr[3] : alias==2 ? base.gpr[4] : 0x80010200;
    base.msr=0x2000u;base.hid2=PPC_HID2_PSE|PPC_HID2_LSQE;
    for (unsigned i=14;i<32;i++) {base.gpr[i]=0xA000+i;base.fpr[i]=i+.25;}
    return base;
}
static int preserved(const CPUState* a,const CPUState* b) {
    return !memcmp(a->gpr+14,b->gpr+14,18*sizeof(u32)) &&
        !memcmp(a->fpr+14,b->fpr+14,18*sizeof(f64)) &&
        a->gpr[1]==b->gpr[1] && a->gpr[2]==b->gpr[2] && a->gpr[13]==b->gpr[13] &&
        a->lr==b->lr && a->cr==b->cr && a->xer==b->xer;
}
int main(int argc,char** argv) {
    CPUState owner;CHECK(cpu_init(&owner));
    for (unsigned i=0;i<12;i++) {put(owner.ram+0x10000+i*4,(float)i/8);put(owner.ram+0x10100+i*4,(float)(12-i)/4);}
    CPUState c=context(owner,0,0),before=c;
    CHECK(gcn_ipl_matrix_service(&c,0));CHECK(!memcmp(c.ram+0x10000,c.ram+0x10100,48));
    CHECK(c.pc==(before.lr&~3u) && c.cycles==13 && preserved(&c,&before));
    c=context(owner,0,0);c.gpr[4]=c.gpr[3]+4;before=c;
    CHECK(!gcn_ipl_matrix_service(&c,0));CHECK(!memcmp(&c,&before,sizeof(c)));
    c=context(owner,1,0);c.gqr[0]=4;before=c;CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    c=context(owner,1,0);c.gpr[5]=GC_RAM_BASE+GC_MAIN_RAM_SIZE-4;before=c;
    CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    c=context(owner,1,0);c.msr=0;before=c;CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    /* A conventional double-precision product checks the numerical caller
     * contract independently of our float implementation, including aliases. */
    for (unsigned n=0;n<1000;n++) for (unsigned alias=0;alias<3;alias++) {
        float a[12],b[12];double expected[12];
        for (unsigned i=0;i<12;i++) {a[i]=(int)(random_word()%20001)/1024.f-10;b[i]=(int)(random_word()%20001)/1024.f-10;put(owner.ram+0x10000+i*4,a[i]);put(owner.ram+0x10100+i*4,b[i]);}
        for (unsigned r=0;r<3;r++) for (unsigned k=0;k<4;k++)
            expected[r*4+k]=(double)a[r*4]*b[k]+(double)a[r*4+1]*b[4+k]+(double)a[r*4+2]*b[8+k]+(k==3 ? a[r*4+3] : 0);
        c=context(owner,1,alias);before=c;CHECK(gcn_ipl_matrix_service(&c,1));CHECK(preserved(&c,&before));
        const u8* out=c.ram+(c.gpr[5]&0x1FFFFFFFu);
        for (unsigned i=0;i<12;i++) CHECK(fabs((double)get(out+i*4)-expected[i])<=0.00005);
    }
    if (argc==2) {
        /* Optional private-fixture differential: execute the supplied real
         * firmware instructions only in this oracle test, never the product. */
        u8* image=malloc(2097152);CHECK(image);FILE* f=fopen(argv[1],"rb");CHECK(f);
        CHECK(fread(image,1,2097152,f)==2097152);fclose(f);
        memcpy(owner.ram+0x1300000,image+0x820,0x16FFE0);free(image);
        CPUState oracle=owner;oracle.ram=malloc(owner.ram_size);CHECK(oracle.ram);
        memcpy(oracle.ram,owner.ram,owner.ram_size);
        double max_error=0;unsigned cases=0;
        for (unsigned op=0;op<2;op++) for (unsigned n=0;n<1000;n++) for (unsigned alias=0;alias<(op ? 3u : 1u);alias++) {
            for (unsigned i=0;i<12;i++) {
                float a=(int)(random_word()%20001)/1024.f-10,b=(int)(random_word()%20001)/1024.f-10;
                put(owner.ram+0x10000+i*4,a);put(owner.ram+0x10100+i*4,b);
            }
            memcpy(oracle.ram+0x10000,owner.ram+0x10000,0x300);
            c=context(owner,op,alias);CPUState lle=context(oracle,op,alias),entry=c;
            CHECK(gcn_ipl_math(&c));
            unsigned steps=0;while (lle.pc!=lle.lr && steps++<128) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=128 && !lle.exception && lle.pc==c.pc && preserved(&c,&entry));
            const u32 dst=c.gpr[op ? 5 : 4]&0x1FFFFFFFu;
            if (!op) CHECK(!memcmp(c.ram+dst,lle.ram+dst,48));
            else for (unsigned i=0;i<12;i++) {
                double error=fabs((double)get(c.ram+dst+i*4)-get(lle.ram+dst+i*4));
                if (error>max_error) max_error=error;CHECK(error<=0.00005);
            }
            cases++;
        }
        c=context(owner,0,0);before=c;c.ram[0x1339F14]^=1;
        CHECK(!gcn_ipl_math(&c));CHECK(!memcmp(&c,&before,sizeof(c)));
        printf("Actual firmware matrix oracle: %u cases, max absolute difference %.9g\n",cases,max_error);
        free(oracle.ram);
    }
    cpu_free(&owner);return 0;
}
