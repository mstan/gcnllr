/* SPDX-License-Identifier: MIT
 * Opt-in caller/address census; diagnostic runs are not performance samples. */
#ifndef GCNLLR_MMIO_PROFILE_H
#define GCNLLR_MMIO_PROFILE_H
static bool mmio_profile_enabled;
static u64 mmio_profile_start_field;
static struct {u32 address,pc;u64 reads,writes;bool used;} mmio_profile_rows[512];
static u64 mmio_profile_overflow;
static void mmio_profile_record(u32 address,u32 pc,bool writing) {
    if(gcn_vi_get_field_count()<mmio_profile_start_field)return;
    if(address>=0x0C000000u && address<0x0D000000u)address|=0xC0000000u;
    unsigned slot=((address>>1)^(pc>>2)^(pc>>11))&511u;
    for(unsigned i=0;i<512;i++,slot=(slot+1)&511u) {
        if(!mmio_profile_rows[slot].used) {
            mmio_profile_rows[slot].address=address;mmio_profile_rows[slot].pc=pc;
            mmio_profile_rows[slot].used=true;
        }
        if(mmio_profile_rows[slot].address==address && mmio_profile_rows[slot].pc==pc) {
            if(writing)++mmio_profile_rows[slot].writes;else ++mmio_profile_rows[slot].reads;
            return;
        }
    }
    ++mmio_profile_overflow;
}
static void mmio_profile_report(void) {
    fprintf(stderr,"[native-mmio] start-field=%llu end-field=%llu\n",
        (unsigned long long)mmio_profile_start_field,(unsigned long long)gcn_vi_get_field_count());
    for(unsigned i=0;i<512;i++)if(mmio_profile_rows[i].used)
        fprintf(stderr,"[native-mmio] address=%08X pc=%08X reads=%llu writes=%llu\n",
            mmio_profile_rows[i].address,mmio_profile_rows[i].pc,
            (unsigned long long)mmio_profile_rows[i].reads,(unsigned long long)mmio_profile_rows[i].writes);
    fprintf(stderr,"[native-mmio] overflow=%llu\n",(unsigned long long)mmio_profile_overflow);
}
static void mmio_profile_init(void) {
    mmio_profile_enabled=getenv("GCNLLR_MMIO_PROFILE")!=NULL;
    const char* field=getenv("GCNLLR_MMIO_PROFILE_START_FIELD");
    if(field)mmio_profile_start_field=strtoull(field,NULL,10);
    if(mmio_profile_enabled)atexit(mmio_profile_report);
}
#endif
