/* SPDX-License-Identifier: MIT
 * Matrix arithmetic adapted from Aurora's C_MTXCopy/C_MTXConcat, MIT,
 * Copyright (c) 2022 Luke Street. The pinned dependency's LICENSE is retained.
 * Guest ABI, memory validation and firmware binding are original gcnllr work.
 */
#include "cpu/ipl_math.h"
#include "cpu/aot_module.h"
#include "cpu/native_code.h"
#include "memory/memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u64 copies,concats,transforms;
/* Remember bytes only after checking the supported firmware identity. Compare
 * the live bytes on EVERY entry: native/raw stores need not issue icbi. This
 * removes the serial FNV multiply chain without weakening code validation or
 * embedding private firmware in the source tree. */
static struct { int bound; u8 bytes[204]; } code_identity[2];
static int transform_bound;
static u8 transform_identity[348],trig_identity[56];
static u64 extra_calls[5];
typedef struct {u32 pc,size;u64 hash;u8 bytes[476];int bound;} MathCode;
static MathCode extra_code[]={
    {0x81307628u,316,0x5BD16B9E2006224Bull,{0},0},
    {0x8130786Cu,204,0x6529905379881DC4ull,{0},0},
    {0x81307938u,476,0xA022448E5AA84BA1ull,{0},0},
    {0x8132D870u,432,0xF0145179C40166F7ull,{0},0},
    {0x81307B14u,272,0x6B5D8EA5C88746B9ull,{0},0}};
static MathCode rotation_trig={0x81307DE8u,56,0xF06893A06FA0CCC5ull,{0},0};
static MathCode hermite_code={0x81307E20u,136,0x39192B336CD9A747ull,{0},0};
static u32 be32(const u8* p) {return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static void put32(u8* p,u32 x) {p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;}
static u8* matrix(CPUState* cpu,u32 address) {
    if ((address&3u) || !cpu->ram || !gcn_mem_in_mem1(address,48)) return NULL;
    const u32 offset=address&0x1FFFFFFFu;
    if(offset>cpu->ram_size || cpu->ram_size-offset<48u) return NULL;
    return cpu->ram+offset;
}
static u8* bytes_at(CPUState* c,u32 a,u32 n) {
    if(!c->ram || !gcn_mem_in_mem1(a,n)) return NULL;
    const u32 offset=a&0x1FFFFFFFu;
    if(offset>c->ram_size || n>c->ram_size-offset) return NULL;
    return c->ram+offset;
}
static int separated(const u8* a,u32 n,const u8* b,u32 m) {return a+n<=b || b+m<=a;}
static int bind_math(CPUState* c,MathCode* b) {
    const u8* code=bytes_at(c,b->pc,b->size);if(!code) return 0;
    if(b->bound) return !memcmp(code,b->bytes,b->size);
    if(gcn_aot_fnv1a64(code,b->size)!=b->hash) return 0;
    memcpy(b->bytes,code,b->size);b->bound=1;return 1;
}
static void publish(CPUState* c,u32 a,u8* destination,const u8* bytes,u32 n) {
    if(c->reserve_valid) for(u32 i=0;i<n;i+=4)
        if(gcn_reservation_hit(c->reserve_addr,a+i)) c->reserve_valid=false;
    gcn_native_code_invalidate(a,n);memcpy(destination,bytes,n);
}
static int read_component(const u8* p,float* out,u32 bound) {
    const u32 bits=be32(p),exponent=bits&0x7F800000u;
    /* Keep special values/denormal handling with the compiled floor. */
    if (exponent==0x7F800000u || (!exponent && (bits&0x7FFFFFu))) return 0;
    if ((bits&0x7FFFFFFFu)>bound) return 0;
    memcpy(out,&bits,4);
    return 1;
}
static int ordinary(float value) {
    u32 bits;memcpy(&bits,&value,4);bits&=0x7FFFFFFFu;
    return !bits || (bits>=0x00800000u && bits<=0x5F000000u);
}
static int interpolate(CPUState* c) {
    const double time=c->fpr[1],start=c->fpr[2],end=c->fpr[3];
    const u32 sp=c->gpr[1];
    const u8* stack=bytes_at(c,sp-160u,168);
    const u8* inputs[4];u8* output=bytes_at(c,c->gpr[7],12);
    if(!stack || !output || (sp&7u) || (c->gpr[7]&3u) ||
       !separated(stack,168,output,12) ||
       !(time>=-65536 && time<=65536 && start>=-65536 && start<=65536 && end>=-65536 && end<=65536)) return 0;
    for(unsigned n=0;n<4;n++) {
        inputs[n]=bytes_at(c,c->gpr[3+n],12);
        if(!inputs[n] || (c->gpr[3+n]&3u) || !separated(stack,168,inputs[n],12)) return 0;
    }
    u8 result[12];u32 condition,cost;
    if(time<start || time>end) {
        const u8* selected=inputs[time<start ? 0:2];
        if(selected!=output && !separated(selected,12,output,12)) return 0;
        memcpy(result,selected,12);condition=time<start ? 8u:4u;
        cost=time<start ? 50u:52u;
    } else {
        const u8* constants=bytes_at(c,c->gpr[2]-32472u,16);
        if(!constants || !separated(stack,168,constants,16) ||
           be32(constants)!=0x3F800000u || be32(constants+4)!=0x40000000u ||
           be32(constants+8)!=0x40400000u || be32(constants+12)!=0xC0000000u) return 0;
        const float span=(float)(end-start),dt=(float)(time-start);
        if(!ordinary(span) || !(span>0) || !ordinary(dt)) return 0;
        // Same single-precision dependency order as the scalar helper, but
        // shared by the three channels instead of recomputed for each one.
        const float dt2=dt*dt,inv=(float)(1.0/(double)span),a=inv*dt2,b=a*inv;
        const float twice_a=2.f*a,cube=dt*b,three_b=3.f*b,u3=cube*inv;
        const float d0=cube-twice_a,d1=cube-a,h0=2.f*u3,h1=-2.f*u3;
        const float t0=dt+d0,v0=h0-three_b,v1=h1+three_b,v2=1.f+v0;
        const float intermediates[]={dt2,inv,a,b,twice_a,cube,three_b,u3,d0,d1,h0,h1,t0,v0,v1,v2};
        for(unsigned n=0;n<sizeof(intermediates)/sizeof(*intermediates);n++)
            if(!ordinary(intermediates[n])) return 0;
        for(unsigned n=0;n<3;n++) {
            float values[4];
            for(unsigned k=0;k<4;k++) if(!read_component(inputs[k]+n*4,values+k,0x47800000u)) return 0;
            const float p0=values[1]*t0,p1=values[2]*v1,p2=values[3]*d1,p3=values[0]*v2;
            const float sum0=p3+p1,sum1=p0+sum0,value=p2+sum1;
            if(!ordinary(p0) || !ordinary(p1) || !ordinary(p2) || !ordinary(p3) ||
               !ordinary(sum0) || !ordinary(sum1) || !ordinary(value)) return 0;
            u32 bits;memcpy(&bits,&value,4);put32(result+n*4,bits);
        }
        condition=2u|(c->xer>>31);cost=259u;
    }
    publish(c,c->gpr[7],output,result,12);
    c->cr=(c->cr&0x0FFFFFFFu)|(condition<<28);c->cycles+=cost;c->pc=c->lr&~3u;return 1;
}
static int read_matrix(const u8* p,float* out) {
    // Validate the complete ordinary float domain without twelve calls or
    // data-dependent exits. The copy path need not materialize unused floats.
    u32 rejected=0;
    for (unsigned i=0;i<12;i++) {
        const u32 bits=be32(p+i*4),magnitude=bits&0x7FFFFFFFu;
        rejected|=(magnitude>0x47800000u)|((magnitude!=0u)&(magnitude<0x00800000u));
        memcpy(out+i,&bits,4);
    }
    return !rejected;
}
int gcn_ipl_matrix_service(CPUState* cpu,int concatenate) {
    if (cpu->exception || cpu->halted || !(cpu->msr&0x2000u) ||
        (cpu->hid2&(PPC_HID2_PSE|PPC_HID2_LSQE))!=(PPC_HID2_PSE|PPC_HID2_LSQE) ||
        (cpu->gqr[0]&0x00070007u) || (cpu->fpscr&0xFBu)) return 0;
    const u8* a=matrix(cpu,cpu->gpr[3]);
    const u8* b=concatenate ? matrix(cpu,cpu->gpr[4]) : NULL;
    u8* destination=matrix(cpu,cpu->gpr[concatenate ? 5 : 4]);
    if (!a || !destination || (concatenate && !b)) return 0;
    // The SDK's in-place contract covers identical matrices. Leave partial
    // overlaps to its original instruction order, rather than snapshotting
    // inputs which that order may overwrite before a later row reads them.
    if(destination!=a && !separated(destination,48,a,48)) return 0;
    if(concatenate && destination!=b && !separated(destination,48,b,48)) return 0;
    float av[12],bv[12],out[12];u8 bytes[48];
    if (!read_matrix(a,av) || (concatenate && !read_matrix(b,bv))) return 0;
    if (!concatenate) {
        memcpy(bytes,a,48);
    } else {
        for (unsigned row=0;row<3;row++) for (unsigned col=0;col<4;col++) {
            float value=av[row*4]*bv[col];
            value=av[row*4+1]*bv[4+col]+value;
            value=av[row*4+2]*bv[8+col]+value;
            if (col>=2) value=(col==3 ? 1.f : 0.f)*av[row*4+3]+value;
            out[row*4+col]=value;
        }
        for (unsigned i=0;i<12;i++) {
            u32 bits;memcpy(&bits,out+i,4);
            if (!(bits&0x7F800000u) && (bits&0x7FFFFFu)) bits=0;
            put32(bytes+i*4,bits);
        }
    }
    const u32 address=cpu->gpr[concatenate ? 5 : 4];
    if (cpu->reserve_valid) for (unsigned i=0;i<48;i+=4)
        if (gcn_reservation_hit(cpu->reserve_addr,address+i)) cpu->reserve_valid=false;
    gcn_native_code_invalidate(address,48);memcpy(destination,bytes,48);
    cpu->cycles+=concatenate ? 51u : 13u;cpu->pc=cpu->lr&~3u;
    return 1;
}
int gcn_ipl_transform_service(CPUState* c) {
    if (c->exception || c->halted || !(c->msr&0x2000u) || (c->fpscr&0xFBu)) return 0;
    if ((c->gpr[1]&7u) || !gcn_mem_in_mem1(c->gpr[1]-112u,120)) return 0;
    u8* destination=matrix(c,c->gpr[6]);u32 available;
    const u32 parameters_address=c->gpr[13]-32004u;
    if (!destination || (parameters_address&3u) || !gcn_mem_in_mem1(parameters_address,12)) return 0;
    const u8* parameters=gcn_mem_resolve(c,parameters_address,&available);
    if (!parameters || available<12) return 0;
    const u32 shift=be32(parameters),sine=be32(parameters+4),cosine=be32(parameters+8);
    if (shift>16 || (sine&3u) || (cosine&3u)) return 0;
    float s[3],co[3],translation[3];
    for (unsigned i=0;i<3;i++) {
        const u32 index=(c->gpr[3+i]&0xFFFFu)>>shift;
        const u64 a=(u64)sine+index*4u,b=(u64)cosine+index*4u;
        if (a>0xFFFFFFFFu || b>0xFFFFFFFFu || !gcn_mem_in_mem1((u32)a,4) || !gcn_mem_in_mem1((u32)b,4)) return 0;
        const u8* sp=gcn_mem_resolve(c,(u32)a,&available);
        if (!sp || available<4 || !read_component(sp,s+i,0x3F800000u)) return 0;
        const u8* cp=gcn_mem_resolve(c,(u32)b,&available);
        if (!cp || available<4 || !read_component(cp,co+i,0x3F800000u)) return 0;
        // Keep underflow-sensitive inputs with the original instructions.
        // Three products and a cancellation then remain normal float/zero.
        u32 sb,cb;memcpy(&sb,s+i,4);memcpy(&cb,co+i,4);sb&=0x7FFFFFFFu;cb&=0x7FFFFFFFu;
        if ((sb && sb<0x2F800000u) || (cb && cb<0x2F800000u)) return 0;
        translation[i]=(float)c->fpr[i+1];u32 bits;u8 bytes[4];
        // The firmware only stores these arguments with stfs. They need not
        // already be representable as float; use that same rounding boundary.
        memcpy(&bits,translation+i,4);put32(bytes,bits);
        if (!read_component(bytes,translation+i,0x47800000u)) return 0;
    }
    // Scalar single-precision multiplies/adds, in their original dependency
    // order. No host trigonometry, approximation, or fused operation replaces
    // the guest's quantized lookup tables or its float rounding boundaries.
    const float zy=co[2]*s[1],sz_y=s[2]*s[1];
    const float a=s[0]*zy,b=-s[2]*co[0],d=s[2]*s[0],e=co[0]*zy;
    const float f=co[2]*co[0],g=s[0]*sz_y,h=-co[2]*s[0],j=co[0]*sz_y;
    const float out[12]={co[2]*co[1],b+a,d+e,translation[0],
        s[2]*co[1],f+g,h+j,translation[1],-s[1],co[1]*s[0],co[1]*co[0],translation[2]};
    u8 bytes[48];
    for (unsigned i=0;i<12;i++) {u32 bits;memcpy(&bits,out+i,4);put32(bytes+i*4,bits);}
    const u32 address=c->gpr[6];
    if (c->reserve_valid) for (unsigned i=0;i<48;i+=4)
        if (gcn_reservation_hit(c->reserve_addr,address+i)) c->reserve_valid=false;
    gcn_native_code_invalidate(address,48);memcpy(destination,bytes,48);
    c->xer&=~0x20000000u;c->cycles+=130;c->pc=c->lr&~3u;return 1;
}
static int extra_math(CPUState* c,unsigned operation) {
    if(c->exception || c->halted || !(c->msr&0x2000u) || (c->fpscr&0xFBu)) return 0;
    if(operation==4) return interpolate(c);
    if(operation==0) {
        const double saved[3]={c->fpr[1],c->fpr[2],c->fpr[3]};
        c->fpr[1]=c->fpr[2]=c->fpr[3]=0;
        const int ok=gcn_ipl_transform_service(c);
        for(unsigned n=0;n<3;n++) c->fpr[n+1]=saved[n];
        if(ok) c->cycles-=8u; // Checked rotation-only prologue/cycle cost.
        return ok;
    }
    if(operation==1) {
        u8* data=matrix(c,c->gpr[3]);const u8* scales=bytes_at(c,c->gpr[4],12);
        if(!data || !scales || (c->gpr[4]&3u) || !separated(data,48,scales,12)) return 0;
        float scale[3];u8 result[48];memcpy(result,data,48);
        for(unsigned n=0;n<3;n++) if(!read_component(scales+n*4,scale+n,0x47800000u)) return 0;
        for(unsigned row=0;row<3;row++) for(unsigned col=0;col<3;col++) {
            const unsigned n=row*4+col;float value;
            if(!read_component(data+n*4,&value,0x47800000u)) return 0;
            value*=scale[col];u32 bits;memcpy(&bits,&value,4);put32(result+n*4,bits);
            if(!read_component(result+n*4,&value,0x5F000000u)) return 0;
        }
        for(unsigned row=0;row<3;row++) for(unsigned col=0;col<3;col++) {
            const unsigned n=row*4+col;mem_write32(c,c->gpr[3]+n*4,be32(result+n*4));
        }
        c->cycles+=51u;c->pc=c->lr&~3u;return 1;
    }
    if(operation==2) {
        const u8* input=matrix(c,c->gpr[3]);u8* output=matrix(c,c->gpr[4]);
        const u8* zero=bytes_at(c,c->gpr[2]-32492u,4),*one=bytes_at(c,c->gpr[2]-32496u,4);
        if(!input || !output || !zero || !one || be32(zero) || be32(one)!=0x3F800000u ||
           !separated(input,48,output,48)) return 0;
        float m[12]={0};
        for(unsigned r=0;r<3;r++) for(unsigned k=0;k<3;k++) {
            const unsigned n=r*4+k;
            if(!read_component(input+n*4,m+n,0x47800000u) || (m[n] && m[n]>-0x1p-24f && m[n]<0x1p-24f)) return 0;
        }
        const float a=m[0]*m[5],b=m[1]*m[6],d=m[10]*a,e=m[8]*b,f=m[2]*m[4];
        const float g=m[8]*m[5],h=m[4]*m[1],i=m[9]*f,j=d+e,k=m[0]*m[9];
        const float l=m[2]*g,p=i+j,q=m[10]*h,t=m[6]*k,u=p-l,v=u-q,det=v-t;
        if(det && det>-0x1p-20f && det<0x1p-20f) return 0;
        if(!det) {c->cr=(c->cr&0x0FFFFFFFu)|0x20000000u;c->gpr[3]=0;c->cycles+=31u;c->pc=c->lr&~3u;return 1;}
        const float inv=1.f/det;
        const float result[12]={
            inv*(m[5]*m[10]-m[9]*m[6]),-inv*(m[4]*m[10]-m[8]*m[6]),inv*(m[4]*m[9]-m[8]*m[5]),0,
            -inv*(m[1]*m[10]-m[9]*m[2]),inv*(m[0]*m[10]-m[8]*m[2]),-inv*(m[0]*m[9]-m[8]*m[1]),0,
            inv*(m[1]*m[6]-m[5]*m[2]),-inv*(m[0]*m[6]-m[4]*m[2]),inv*(m[0]*m[5]-m[4]*m[1]),0};
        u8 bytes[48];
        for(unsigned n=0;n<12;n++) {
            u32 bits;float checked;memcpy(&bits,result+n,4);put32(bytes+n*4,bits);
            if(!read_component(bytes+n*4,&checked,0x5F000000u)) return 0;
        }
        publish(c,c->gpr[4],output,bytes,48);
        c->cr=(c->cr&0x0FFFFFFFu)|((det>0 ? 8u:4u)<<28);
        c->gpr[3]=1;c->cycles+=133u;c->pc=c->lr&~3u;return 1;
    }
    const u32 sp=c->gpr[1];
    const u8* a=bytes_at(c,c->gpr[3],4),*b=bytes_at(c,c->gpr[4],4),*d=bytes_at(c,c->gpr[5],4);
    u8* output=bytes_at(c,c->gpr[6],4);const u8* stack=bytes_at(c,sp-160u,160);
    const u8* one=bytes_at(c,c->gpr[2]-31416u,4),*bias=bytes_at(c,c->gpr[2]-31432u,8);
    const double w=c->fpr[1],z=c->fpr[2];
    if(!a || !b || !d || !output || !stack || (sp&7u) || !one || !bias ||
       be32(one)!=0x3F800000u || be32(bias)!=0x43300000u || be32(bias+4) ||
       !(w>=0 && w<=1 && z>=0 && z<=1) || (w && w<0x1p-32) || (z && z<0x1p-32) ||
       !separated(stack,160,a,4) || !separated(stack,160,b,4) ||
       !separated(stack,160,d,4) || !separated(stack,160,output,4)) return 0;
    const float iw=(float)(1.0-w),iz=(float)(1.0-z);
    for(unsigned n=0;n<4;n++) {
        const float av=(float)(w*a[n]),bv=iw*b[n],dv=(float)(z*d[n]);
        const float mix=av+bv,rest=iz*mix,value=dv+rest;
        mem_write8(c,c->gpr[6]+n,(u8)(u32)value);
    }
    c->cycles+=108u;c->pc=c->lr&~3u;return 1;
}
static void report(void) {
    fprintf(stderr,"[native-ipl-math] copies=%llu concats=%llu transforms=%llu rotations=%llu scales=%llu inverse_transposes=%llu color_blends=%llu curve_vectors=%llu\n",
        (unsigned long long)copies,(unsigned long long)concats,(unsigned long long)transforms,
        (unsigned long long)extra_calls[0],(unsigned long long)extra_calls[1],(unsigned long long)extra_calls[2],(unsigned long long)extra_calls[3],(unsigned long long)extra_calls[4]);
}
static void register_report(void) {static int registered;if(!registered) {atexit(report);registered=1;}}
int gcn_ipl_math(CPUState* cpu) {
    if (cpu->pc==0x813074CCu) {
        u32 available;const u8* code=gcn_mem_resolve(cpu,cpu->pc,&available);
        if (!code || available<348) return 0;
        const u8* trig=gcn_mem_resolve(cpu,0x81307DE8u,&available);
        if (!trig || available<56) return 0;
        if (transform_bound) {
            if (memcmp(code,transform_identity,348) || memcmp(trig,trig_identity,56)) return 0;
        } else {
            if (gcn_aot_fnv1a64(code,348)!=0xBDA6E1C873B59C43ull ||
                gcn_aot_fnv1a64(trig,56)!=0xF06893A06FA0CCC5ull) return 0;
            memcpy(transform_identity,code,348);memcpy(trig_identity,trig,56);transform_bound=1;
        }
        if (!gcn_ipl_transform_service(cpu)) return 0;
        register_report();
        transforms++;return 1;
    }
    const int concatenate=cpu->pc==0x81339F48u;
    if (!concatenate && cpu->pc!=0x81339F14u) {
        unsigned operation;
        switch(cpu->pc) {
        case 0x81307628u:operation=0;break;
        case 0x8130786Cu:operation=1;break;
        case 0x81307938u:operation=2;break;
        case 0x8132D870u:operation=3;break;
        case 0x81307B14u:operation=4;break;
        default:return 0;
        }
        if(!bind_math(cpu,extra_code+operation) || (operation==0 && !bind_math(cpu,&rotation_trig)) ||
           (operation==4 && !bind_math(cpu,&hermite_code))) return 0;
        if(!extra_math(cpu,operation)) return 0;
        register_report();++extra_calls[operation];return 1;
    }
    u32 available;const u8* code=gcn_mem_resolve(cpu,cpu->pc,&available);
    const u32 size=concatenate ? 204u : 52u;
    const u64 identity=concatenate ? 0xE2F36005CF6497CDull : 0x077D9E23E845819Bull;
    if (!code || available<size) return 0;
    if (code_identity[concatenate].bound) {
        if (memcmp(code,code_identity[concatenate].bytes,size)) return 0;
    } else {
        if (gcn_aot_fnv1a64(code,size)!=identity) return 0;
        memcpy(code_identity[concatenate].bytes,code,size);
        code_identity[concatenate].bound=1;
    }
    if (concatenate) {
        const u8* constants=gcn_mem_resolve(cpu,0x8145D448u,&available);
        if (!constants || available<8 || be32(constants) || be32(constants+4)!=0x3F800000u) return 0;
    }
    if (!gcn_ipl_matrix_service(cpu,concatenate)) return 0;
    register_report();
    if (concatenate) concats++;else copies++;
    return 1;
}
