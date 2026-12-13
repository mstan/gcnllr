/* SPDX-License-Identifier: MIT */
#include "gcnllr/recompcore_peripherals.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
static GcnNativePeripherals p;
static CPUState cpu;
static bool reject_write(void* user,u32 address,u32 size) {
    (void)user;assert(address==128 && size==32);return false;
}
static void write_reg(u32 off,u32 value) {
    assert(gcn_native_peripherals_write(&p,&cpu,DOL_DI_BASE+off,4,value));
}
static void command(u32 op,u32 offset,u32 size,u32 target) {
    write_reg(0x00,0x7E);write_reg(0x08,op);write_reg(0x0C,offset);
    write_reg(0x10,size);write_reg(0x14,target);write_reg(0x18,size);
    write_reg(0x1C,size ? 3 : 1);
}
static u32 si_read(u32 off) {
    u64 value;
    assert(gcn_native_peripherals_read(&p,GCN_SI_BASE+off,4,&value));
    return (u32)value;
}
/* A TSTART occupies the wire for its transfer time (si.h); the machine
 * delivers that time through the SI deadline before the reply is read. */
static u64 si_now;
static void transfer(u32 channel,u8 op,u32 length) {
    assert(gcn_native_peripherals_write(&p,&cpu,GCN_SI_BASE+GCN_SI_IOBUF,4,(u32)op<<24));
    assert(gcn_native_peripherals_write(&p,&cpu,GCN_SI_BASE+GCN_SI_COMCSR,4,0x40000001u|(length<<8)|(channel<<1)));
    const u64 wait=gcn_native_peripherals_si_deadline(&p,si_now);
    if(wait!=UINT64_MAX) {
        assert(si_read(GCN_SI_COMCSR)&GCN_SI_CSR_TSTART);
        while((si_now=si_now+gcn_native_peripherals_si_deadline(&p,si_now)),gcn_native_peripherals_si_advance(&p,si_now),
              gcn_native_peripherals_si_deadline(&p,si_now)!=UINT64_MAX) {}
    }
    assert(!(si_read(GCN_SI_COMCSR)&GCN_SI_CSR_TSTART));
}
int main(int argc,char** argv) {
    assert(argc==2 && cpu_init(&cpu));
    gcn_native_peripherals_init(&p);
    command(0xA8000000,0,32,0);
    assert(p.di.status&DOL_DI_STATUS_DEINT);
    assert(p.drive_error==0x00023A00);
    command(0xE0000000,0,0,0);
    assert(p.di.immediate_data==0x01023A00 && p.drive_error==0);
    command(0xE0000000,0,0,0);
    assert(p.di.immediate_data==0x01000000); /* clear sense; retain cover state */
    command(0x12000000,0,32,32);
    assert((p.di.status&DOL_DI_STATUS_TCINT) && p.di.dma_length==0);
    assert(cpu.ram[35]==2 && cpu.ram[36]==0x20 && cpu.ram[40]==0x41);
    memset(cpu.ram+cpu.ram_size-32,0x77,32);
    command(0x12000000,0,64,cpu.ram_size);
    assert(p.di.status&DOL_DI_STATUS_DEINT);
    assert(cpu.ram[cpu.ram_size-1]==0x77);
    command(0x12000000,0,64,cpu.ram_size-32);
    assert((p.di.status&DOL_DI_STATUS_DEINT) && cpu.ram[cpu.ram_size-1]==0x77);
    /* Original disc bytes reach the same MEM1 and are visible before TCINT. */
    u8 image[512];for(u32 i=0;i<sizeof(image);i++)image[i]=(u8)i;
    image[0x1C]=0xC2;image[0x1D]=0x33;image[0x1E]=0x9F;image[0x1F]=0x3D;
    FILE* file=fopen(argv[1],"wb");assert(file);
    assert(fwrite(image,1,sizeof(image),file)==sizeof(image));assert(!fclose(file));
    assert(gcn_native_peripherals_mount(&p,argv[1]));
    command(0xA8000040,0,32,128);
    assert((p.di.status&DOL_DI_STATUS_DEINT) && p.drive_error==0x62800);
    gcn_native_peripherals_reset_drive(&p,true);
    command(0xA8000000,16,64,128);
    assert((p.di.status&DOL_DI_STATUS_DEINT) && p.drive_error==0x20401);
    command(0xA8000040,0,32,128);
    assert((p.di.status&DOL_DI_STATUS_TCINT) && !memcmp(cpu.ram+128,image,32));
    command(0xE4010000,0,0,0);
    assert((p.di.status&DOL_DI_STATUS_TCINT) && p.streaming_enabled);
    command(0xA8000000,16,64,128);
    assert((p.di.status&DOL_DI_STATUS_TCINT) && !memcmp(cpu.ram+128,image+64,64));
    assert(p.disc_reads==2 && p.disc_bytes==96);
    command(0xE4000000,0,0,0);
    assert((p.di.status&DOL_DI_STATUS_DEINT) && p.drive_error==0x52402);
    memset(cpu.ram+128,0x88,64);
    command(0xA8000000,124,64,128);
    assert((p.di.status&DOL_DI_STATUS_DEINT) && cpu.ram[128]==0x88);
    command(0xA8000040,0,32,128);
    assert((p.di.status&DOL_DI_STATUS_TCINT) && !memcmp(cpu.ram+128,image,32));
    /* A rejected write preparation must not perform the device/kernel write. */
    cpu.ram[128]=0xE7;p.writing=reject_write;
    command(0x12000000,0,32,128);
    assert((p.di.status&DOL_DI_STATUS_DEINT) && cpu.ram[128]==0xE7);
    p.writing=NULL;
    /* SI origin stays neutral even while movement is held; absent ports fail. */
    const GcnSiPadInput port_one={0x100,192,128,128,108,0,0};
    assert(gcn_si_set_port(&p.si,0,&port_one));
    transfer(0,0x41,10);
    assert(si_read(GCN_SI_IOBUF)==0x00008080 && si_read(GCN_SI_IOBUF+4)==0x80800000);
    assert(!(si_read(GCN_SI_SISR)&GCN_SI_RDST_BIT(0))); /* transfer is not a poll */
    transfer(0,0x40,8);
    assert(si_read(GCN_SI_IOBUF)==0x0180C080 && si_read(GCN_SI_IOBUF+4)==0x806C0000);
    transfer(1,0,3);
    assert((si_read(GCN_SI_SISR)&GCN_SI_NOREP_BIT(1)) && (si_read(GCN_SI_COMCSR)&GCN_SI_CSR_COMERR));
    assert(gcn_native_peripherals_si_pending(&p));
    transfer(0,0,3);
    assert(!(si_read(GCN_SI_COMCSR)&GCN_SI_CSR_COMERR));
    assert(si_read(GCN_SI_IOBUF)>>8==0x090000);
    const GcnSiPadInput port_four={0x400,64,128,128,128,41,0};
    assert(gcn_si_set_port(&p.si,3,&port_four));
    transfer(3,0x40,8);
    assert(si_read(GCN_SI_IOBUF)==0x04804080 && si_read(GCN_SI_IOBUF+4)==0x80802900);
    transfer(0,0x40,8);
    assert(si_read(GCN_SI_IOBUF)==0x0180C080);
    assert(gcn_si_set_port(&p.si,3,NULL));
    transfer(3,0,3);
    assert(si_read(GCN_SI_SISR)&GCN_SI_NOREP_BIT(3));
    /* A transfer/error cannot permanently poison live PAD polling. Input
     * reads clear RDST; register reads cannot rearm it before the beam. */
    const u32 first=p.si.next_poll_halfline;
    gcn_native_peripherals_beam_poll(&p,first-1,0);
    assert(!(si_read(GCN_SI_SISR)&GCN_SI_RDST_BIT(0)));
    gcn_native_peripherals_beam_poll(&p,first,0);
    assert(si_read(GCN_SI_SISR)&GCN_SI_RDST_BIT(0));
    assert(si_read(4)==0x0180C080);
    assert(!(si_read(GCN_SI_SISR)&GCN_SI_RDST_BIT(0)));
    const u32 next=p.si.next_poll_halfline;
    gcn_native_peripherals_beam_poll(&p,next-1,0);
    assert(!(si_read(GCN_SI_SISR)&GCN_SI_RDST_BIT(0)));
    gcn_native_peripherals_beam_poll(&p,next,0);
    assert((si_read(GCN_SI_SISR)&GCN_SI_RDST_BIT(0)) && p.pad_polls==2);
    gcn_native_peripherals_close(&p);assert(!remove(argv[1]));cpu_free(&cpu);
    puts("native DI/SI: actual DMA publication, errors, origin, input, absent ports passed");
    return 0;
}
