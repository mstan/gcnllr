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

static u64 copies,concats;
static u32 be32(const u8* p) {return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static void put32(u8* p,u32 x) {p[0]=x>>24;p[1]=x>>16;p[2]=x>>8;p[3]=x;}
static u8* matrix(CPUState* cpu,u32 address) {
    u32 available;
    if ((address&3u) || !gcn_mem_in_mem1(address,48)) return NULL;
    u8* p=gcn_mem_resolve(cpu,address,&available);
    return p && available>=48 ? p : NULL;
}
static int read_matrix(const u8* p,float* out) {
    for (unsigned i=0;i<12;i++) {
        const u32 bits=be32(p+i*4),exponent=bits&0x7F800000u;
        /* Keep special values/denormal handling with the compiled floor. */
        if (exponent==0x7F800000u || (!exponent && (bits&0x7FFFFFu))) return 0;
        if ((bits&0x7FFFFFFFu)>0x47800000u) return 0; /* |x| <= 65536 */
        memcpy(out+i,&bits,4);
    }
    return 1;
}
int gcn_ipl_matrix_service(CPUState* cpu,int concatenate) {
    if (cpu->exception || cpu->halted || !(cpu->msr&0x2000u) ||
        (cpu->hid2&(PPC_HID2_PSE|PPC_HID2_LSQE))!=(PPC_HID2_PSE|PPC_HID2_LSQE) ||
        (cpu->gqr[0]&0x00070007u) || (cpu->fpscr&3u)) return 0;
    const u8* a=matrix(cpu,cpu->gpr[3]);
    const u8* b=concatenate ? matrix(cpu,cpu->gpr[4]) : NULL;
    u8* destination=matrix(cpu,cpu->gpr[concatenate ? 5 : 4]);
    if (!a || !destination || (concatenate && !b)) return 0;
    float av[12],bv[12],out[12];u8 bytes[48];
    if (!read_matrix(a,av) || (concatenate && !read_matrix(b,bv))) return 0;
    if (!concatenate) {
        /* SDK copy permits identical matrices, not partial overlap. */
        if (a!=destination && a<destination+48 && destination<a+48) return 0;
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
static void report(void) {
    fprintf(stderr,"[native-ipl-math] copies=%llu concats=%llu\n",
        (unsigned long long)copies,(unsigned long long)concats);
}
int gcn_ipl_math(CPUState* cpu) {
    const int concatenate=cpu->pc==0x81339F48u;
    if (!concatenate && cpu->pc!=0x81339F14u) return 0;
    u32 available;const u8* code=gcn_mem_resolve(cpu,cpu->pc,&available);
    const u32 size=concatenate ? 204u : 52u;
    const u64 identity=concatenate ? 0xE2F36005CF6497CDull : 0x077D9E23E845819Bull;
    if (!code || available<size || gcn_aot_fnv1a64(code,size)!=identity) return 0;
    if (concatenate) {
        const u8* constants=gcn_mem_resolve(cpu,0x8145D448u,&available);
        if (!constants || available<8 || be32(constants) || be32(constants+4)!=0x3F800000u) return 0;
    }
    if (!gcn_ipl_matrix_service(cpu,concatenate)) return 0;
    if (!copies && !concats) atexit(report);
    if (concatenate) concats++;else copies++;
    return 1;
}
