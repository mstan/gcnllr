/* SPDX-License-Identifier: MIT */
/* Compile the production bus under both clock policies, independently of GX. */
#include "../third_party/lle/runtime/src/mmio.c"
static unsigned flushes,observed,writes;
static int failed;
void gcn_dispatch_flush_devices(CPUState* cpu) {(void)cpu;flushes++;}
static u32 read_register(void* user,CPUState* cpu,u32 address,u8 size) {
    (void)user;(void)cpu;(void)address;(void)size;
    observed=flushes;return 0x12345678;
}
static void write_register(void* user,CPUState* cpu,u32 address,u32 value,u8 size) {
    (void)user;(void)cpu;(void)address;(void)size;
    observed=flushes;writes++;if(value!=0x87654321)failed=1;
}
int main(void) {
    GcnMmioBus bus;CPUState cpu={0};gcn_mmio_bus_init(&bus);
    if(!gcn_mmio_register(&bus,"register",0xCC006800,0x100,read_register,write_register,NULL) ||
       !gcn_mmio_register(&bus,"fifo",0xCC008000,0x100,read_register,write_register,NULL))return 1;
    gcn_mmio_install(&bus,&cpu);
    cpu.external_write(&cpu,0x0C006800,0x87654321,4);
#ifdef GCNLLR_BATCH_DEVICES
    if(observed!=1 || flushes!=1)return 2;
#else
    if(observed || flushes)return 2;
#endif
    unsigned before=flushes;
    cpu.external_write(&cpu,0xCC008000,0x87654321,4);
    if(flushes!=before || observed!=before)return 3;
    if(cpu.external_read(&cpu,0xCC008000,4)!=0x12345678)return 4;
#ifdef GCNLLR_BATCH_DEVICES
    if(observed!=before+1 || flushes!=before+1)return 5;
#else
    if(observed || flushes)return 5;
#endif
    /* The cached device must not redirect another device, an adjacent range
     * or a physical alias; registration rejects overlapping ranges. */
    if(gcn_mmio_register(&bus,"overlap",0xCC006810,0x10,read_register,write_register,NULL))return 6;
    for(unsigned i=0;i<100;i++) {
        if(cpu.external_read(&cpu,i&1 ? 0x0C0068FC : 0xCC0080FC,4)!=0x12345678)return 7;
        if(cpu.external_read(&cpu,0xCC006900,4)!=0)return 8;
    }
    gcn_mmio_bus_init(&bus);
    if(bus.last_device || bus.count)return 9;
    return failed || writes!=2;
}
