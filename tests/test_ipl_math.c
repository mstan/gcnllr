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
static CPUState extra(CPUState base,unsigned operation,unsigned n) {
    static const u32 pcs[]={0x81307628,0x8130786C,0x81307938,0x8132D870,0x81307B14};
    CPUState c=context(base,0,0);c.pc=pcs[operation];c.gpr[1]=0x80180000;c.gpr[2]=c.gpr[13]=0x800F0000;
    c.gpr[5]=0x80010200;c.gpr[6]=operation==3 ? 0x80010300:0x80010200;
    c.cr=0x12345678;c.xer=0xA0000000;
    put(c.ram+0xE8110,1);put(c.ram+0xE8114,0);put(c.ram+0xE8548,1);
    const u8 bias[8]={0x43,0x30,0,0,0,0,0,0};memcpy(c.ram+0xE8538,bias,8);
    memset(c.ram+0x10000,0xA5,1024);
    for(unsigned i=0;i<12;i++) put(c.ram+0x10000+i*4,(float)((s32)((n*17+i*41)%1001)-500)/1024.f);
    if(operation==0) {c.gpr[3]=n*971u;c.gpr[4]=n*377u;c.gpr[5]=n*1357u;}
    if(operation==1) for(unsigned i=0;i<3;i++) put(c.ram+0x10100+i*4,(float)((s32)((n*7+i*19)%101)-50)/16.f);
    if(operation==2) {
        for(unsigned i=0;i<3;i++) put(c.ram+0x10000+(i*4+i)*4,3+(float)(n%17)/16.f);
        if(n%7==0) for(unsigned i=0;i<3;i++) put(c.ram+0x10000+i*4,0);
    }
    if(operation==3) {
        c.fpr[1]=n%5==0 ? 0:n%5==1 ? 1:(double)(n%1001)/1000.;
        c.fpr[2]=n%7==0 ? 0:n%7==1 ? 1:(double)((n*23)%1001)/1000.;
        for(unsigned i=0;i<4;i++) {c.ram[0x10000+i]=(n*7+i*31)&255;c.ram[0x10100+i]=(n*13+i*11)&255;c.ram[0x10200+i]=(n*17+i*3)&255;}
        if(n%5<3) c.gpr[6]=c.gpr[3+n%5];
        if(n%5==3) c.gpr[6]=c.gpr[3]+1;
    }
    if(operation==4) {
        const float constants[]={1,2,3,-2};
        for(unsigned i=0;i<4;i++) put(c.ram+0xE8128+i*4,constants[i]);
        c.gpr[7]=n%5<4 ? c.gpr[3+n%5]:0x80010400;
        c.fpr[1]=(double)(s32)(n%17)-3.;c.fpr[2]=0;c.fpr[3]=10;
        if(n>=1000) {
            c.fpr[2]=((s32)(n%19)-9)/7.;c.fpr[3]=c.fpr[2]+(n%7+1)*3.;
            c.fpr[1]=c.fpr[2]+(c.fpr[3]-c.fpr[2])*((s32)(n%33)-3)/29.;
        }
        if(n%11==0) {c.gpr[7]=c.gpr[3]+4;c.fpr[1]=(c.fpr[2]+c.fpr[3])*.5;}
        if(n%9==0) c.fpscr=4;
        for(unsigned k=0;k<4;k++) for(unsigned i=0;i<3;i++)
            put(c.ram+0x10000+k*256+i*4,(float)((s32)((n*17+k*41+i*29)%1001)-500)/16.f);
    }
    return c;
}
int main(int argc,char** argv) {
    CPUState owner;CHECK(cpu_init(&owner));
    for (unsigned i=0;i<12;i++) {put(owner.ram+0x10000+i*4,(float)i/8);put(owner.ram+0x10100+i*4,(float)(12-i)/4);}
    CPUState c=context(owner,0,0),before=c;
    CHECK(gcn_ipl_matrix_service(&c,0));CHECK(!memcmp(c.ram+0x10000,c.ram+0x10100,48));
    CHECK(c.pc==(before.lr&~3u) && c.cycles==13 && preserved(&c,&before));
    c=context(owner,0,0);c.gpr[3]=0xC0010000;c.gpr[4]=0xC0010100;before=c;
    CHECK(gcn_ipl_matrix_service(&c,0) && preserved(&c,&before));
    c=context(owner,0,0);c.ram_size=0x10020;before=c;
    CHECK(!gcn_ipl_matrix_service(&c,0) && !memcmp(&c,&before,sizeof(c)));
    c=context(owner,0,0);c.ram=NULL;before=c;
    CHECK(!gcn_ipl_matrix_service(&c,0) && !memcmp(&c,&before,sizeof(c)));
    c=context(owner,0,0);c.gpr[4]=c.gpr[3]+4;before=c;
    CHECK(!gcn_ipl_matrix_service(&c,0));CHECK(!memcmp(&c,&before,sizeof(c)));
    for(unsigned source=3;source<=4;source++) {
        c=context(owner,1,0);c.gpr[5]=c.gpr[source]+4;before=c;
        u8 bytes[768];memcpy(bytes,c.ram+0x10000,sizeof(bytes));
        CHECK(!gcn_ipl_matrix_service(&c,1) && !memcmp(&c,&before,sizeof(c)));
        CHECK(!memcmp(bytes,c.ram+0x10000,sizeof(bytes)));
    }
    c=context(owner,1,0);c.gqr[0]=4;before=c;CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    c=context(owner,1,0);c.gpr[5]=GC_RAM_BASE+GC_MAIN_RAM_SIZE-4;before=c;
    CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    c=context(owner,1,0);c.msr=0;before=c;CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    c=context(owner,1,0);c.fpscr=8;before=c;CHECK(!gcn_ipl_matrix_service(&c,1));CHECK(!memcmp(&c,&before,sizeof(c)));
    /* ROM-free rotation caller contract: table-driven zero angles give an
     * identity basis and preserve the supplied translation and caller ABI. */
    c=context(owner,1,0);c.pc=0x813074CC;c.gpr[1]=0x80180000;c.gpr[13]=0x800F0000;
    c.gpr[3]=c.gpr[4]=c.gpr[5]=0;c.gpr[6]=0x80010200;c.fpr[1]=2;c.fpr[2]=-3;c.fpr[3]=4;
    const u32 setup[]={4,0x80100000,0x80110000};
    for (unsigned i=0;i<3;i++) {u32 x=setup[i];u8* p=c.ram+0xE82FC+i*4;p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;}
    put(c.ram+0x100000,0);put(c.ram+0x110000,1);before=c;
    CHECK(gcn_ipl_transform_service(&c) && preserved(&c,&before) && c.cycles==130 && c.pc==c.lr);
    const float identity_translation[12]={1,0,0,2,0,1,0,-3,0,0,1,4};
    for (unsigned i=0;i<12;i++) CHECK(get(c.ram+0x10200+i*4)==identity_translation[i]);
    c=before;c.fpscr=8;before=c;CHECK(!gcn_ipl_transform_service(&c) && !memcmp(&c,&before,sizeof(c)));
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
        /* A real IPL routine builds rotation+translation matrices by reading
         * quantized guest trig tables. Compare the HLE operation against its
         * actual instructions with varied tables/angles/translation inputs. */
        for (unsigned i=0;i<4096;i++) {
            const float angle=(float)i*6.2831853071795864769f/4096.f;
            put(owner.ram+0x100000+i*4,sinf(angle));put(owner.ram+0x110000+i*4,cosf(angle));
        }
        memcpy(oracle.ram+0x100000,owner.ram+0x100000,16384);
        memcpy(oracle.ram+0x110000,owner.ram+0x110000,16384);
        const u32 parameters[]={4,0x80100000,0x80110000};
        for (unsigned i=0;i<3;i++) {
            u32 x=parameters[i];u8* p=owner.ram+0xE82FC+i*4;
            p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;
        }
        memcpy(oracle.ram+0xE82FC,owner.ram+0xE82FC,12);
        unsigned rotations=0;
        for (unsigned n=0;n<8000;n++) {
            c=context(owner,1,0);c.pc=0x813074CC;c.gpr[1]=0x80180000;c.gpr[13]=0x800F0000;c.gpr[6]=0x80010200;
            for (unsigned i=0;i<3;i++) {
                c.gpr[3+i]=random_word();
                c.fpr[1+i]=n<4000 ? (double)((int)(random_word()%20001)-10000)/1024.
                    : (double)((int)(random_word()%20001)-10000)/1000.;
            }
            before=c;CPUState lle=c;lle.ram=oracle.ram;
            CHECK(gcn_ipl_math(&c));
            unsigned steps=0;while(lle.pc!=before.lr && steps++<256) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=256 && !lle.exception && lle.pc==c.pc && preserved(&c,&before));
            CHECK(!memcmp(c.ram+0x10200,lle.ram+0x10200,48));
            CHECK(c.cycles==lle.cycles && c.xer==lle.xer);rotations++;
        }
        for (unsigned part=0;part<2;part++) {
            const u32 start=part ? 0x1307DE8u : 0x13074CCu,size=part ? 56u : 348u;
            for (unsigned i=0;i<size;i++) {
                c=context(owner,1,0);c.pc=0x813074CC;before=c;c.ram[start+i]^=1;
                CHECK(!gcn_ipl_math(&c));CHECK(!memcmp(&c,&before,sizeof(c)));c.ram[start+i]^=1;
            }
        }
        printf("Actual firmware rotation/translation oracle: %u cases, exact matrix bytes and cycle cost\n",rotations);
        unsigned extra_cost_errors=0;int reported[5][3]={{0}};double inverse_error=0;
        for(unsigned operation=0;operation<5;operation++) for(unsigned n=0;n<2000;n++) {
            c=extra(owner,operation,n);CPUState lle=extra(oracle,operation,n),entry=c;
            if(!gcn_ipl_math(&c)) {fprintf(stderr,"extra reject op=%u n=%u\n",operation,n);return 1;}unsigned steps=0;
            while(lle.pc!=entry.lr && steps++<512) CHECK(gcn_interpreter_step(&lle));
            CHECK(steps<=512 && !lle.exception && c.pc==lle.pc && c.lr==entry.lr && c.gpr[1]==entry.gpr[1] &&
                c.gpr[2]==entry.gpr[2] && c.gpr[13]==entry.gpr[13] &&
                !memcmp(c.gpr+14,entry.gpr+14,18*sizeof(u32)) && !memcmp(c.fpr+14,entry.fpr+14,18*sizeof(f64)));
            CHECK(c.cr==lle.cr && c.xer==lle.xer);
            if(operation==2) {
                CHECK(c.gpr[3]==lle.gpr[3]);
                if(c.gpr[3]) for(unsigned i=0;i<12;i++) {
                    double error=fabs((double)get(c.ram+0x10100+i*4)-get(lle.ram+0x10100+i*4));
                    if(error>inverse_error) inverse_error=error;CHECK(error<0.00001);
                }
                else CHECK(!memcmp(c.ram+0x10100,lle.ram+0x10100,48));
            } else {
                const unsigned size=operation==4 ? 1280:1024;
                if(memcmp(c.ram+0x10000,lle.ram+0x10000,size)) fprintf(stderr,"extra output op=%u n=%u\n",operation,n);
                CHECK(!memcmp(c.ram+0x10000,lle.ram+0x10000,size));
            }
            if(c.cycles!=lle.cycles) {
                unsigned branch=operation==4 ? (entry.fpr[1]<entry.fpr[2] ? 0:entry.fpr[1]>entry.fpr[3] ? 1:2):operation==2 && !c.gpr[3];
                if(!reported[operation][branch]++) fprintf(stderr,"extra cost op=%u branch=%u native=%llu floor=%llu\n",operation,branch,(unsigned long long)c.cycles,(unsigned long long)lle.cycles);
                ++extra_cost_errors;
            }
        }
        CHECK(!extra_cost_errors);
        printf("Actual firmware extra math oracle:2000 each rotation/scale/inverse-transpose/color/interpolation cases; inverse max error %.9g\n",inverse_error);
        static const u32 extra_codes[][2]={{0x1307628,316},{0x130786C,204},{0x1307938,476},{0x132D870,432},{0x1307B14,272}};
        for(unsigned op=0;op<5;op++) for(unsigned i=0;i<extra_codes[op][1];i++) {
            c=extra(owner,op,1);before=c;c.ram[extra_codes[op][0]+i]^=1;
            CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
            c.ram[extra_codes[op][0]+i]^=1;
        }
        for(unsigned n=0;n<56;n++) {
            c=extra(owner,0,1);before=c;c.ram[0x1307DE8+n]^=1;
            CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));c.ram[0x1307DE8+n]^=1;
        }
        for(unsigned n=0;n<136;n++) {
            c=extra(owner,4,7);before=c;c.ram[0x1307E20+n]^=1;
            CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));c.ram[0x1307E20+n]^=1;
        }
        for(unsigned op=0;op<5;op++) {
            c=extra(owner,op,1);c.fpscr=8;before=c;CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        }
        c=extra(owner,1,1);c.gpr[4]=c.gpr[3];before=c;CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,2,1);c.gpr[4]=c.gpr[3];before=c;CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,2,1);for(unsigned n=0;n<12;n++) put(c.ram+0x10000+n*4,n%5==0 ? 0.001f:0);
        before=c;CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,3,1);c.fpr[1]=1.01;before=c;CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,3,1);c.gpr[3]=c.gpr[1]-64;before=c;CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,4,1);c.fpr[1]=c.fpr[2]=c.fpr[3]=0;before=c;
        CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,4,1);c.gpr[7]=c.gpr[3]+4;before=c;
        CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,4,7);c.gpr[3]=c.gpr[1]-64;before=c;
        CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        c=extra(owner,4,7);c.fpr[1]=NAN;before=c;
        CHECK(!gcn_ipl_math(&c) && !memcmp(&c,&before,sizeof(c)));
        /* Raw writes bypass code-invalidation callbacks. Every instruction
         * byte must still be checked after a prior successful binding, and
         * restoring the original bytes must permit the service again. */
        for (unsigned op=0;op<2;op++) {
            const u32 start=op ? 0x1339F48u : 0x1339F14u,size=op ? 204u : 52u;
            for (unsigned byte=0;byte<size;byte++) {
                c=context(owner,op,0);before=c;c.ram[start+byte]^=1;
                CHECK(!gcn_ipl_math(&c));CHECK(!memcmp(&c,&before,sizeof(c)));
                c.ram[start+byte]^=1;
                CHECK(gcn_ipl_math(&c));
            }
        }
        printf("Actual firmware matrix oracle: %u cases, max absolute difference %.9g\n",cases,max_error);
        free(oracle.ram);
    }
    cpu_free(&owner);return 0;
}
