/* SPDX-License-Identifier: MIT
 * Disc-only boot. The SDK apploader owns the read list, FST placement and
 * executable handoff. Calls run on the ordinary CPU and device scheduler.
 * See YAGCD ch. 4 and Dolphin Boot_BS2Emu for the GameCube startup ABI. */
#define DISC_BOOT_RETURN 0x81400010u
#define DISC_BOOT_REPORT 0x81400000u
#define DISC_BOOT_ARGS   0x81400020u
#define DISC_BOOT_IMAGE  0x81200000u

typedef struct DiscBoot {
    enum { APP_ENTRY, APP_INIT, APP_READ, APP_CLOSE } stage;
    u32 main, close, text_size;
    bool done;
} DiscBoot;

static bool disc_boot_call(CPUState* cpu,const DiscBoot* loader,u32 pc) {
    if((pc&3u) || pc-DISC_BOOT_IMAGE>=loader->text_size)return false;
    cpu->pc=pc;
    cpu->lr=DISC_BOOT_RETURN;
    return true;
}

static bool disc_boot_start(GcnNativeMachine* m,DiscBoot* loader) {
    CPUState* cpu=m->cpu;
    u8* ram=cpu->ram;
    GcnFirmwareMedia media;
    if(cpu->ram_size<0x1800000u || !gcn_recompcore_firmware_media(m->firmware,&media))return false;
    gcn_native_peripherals_reset_drive(&m->peripherals,true);
    if(!gcn_native_boot_read(&m->peripherals,cpu,0x80000000u,0,32,true) ||
       !gcn_native_boot_read(&m->peripherals,cpu,DISC_BOOT_ARGS,0x2440,32,false))return false;
    const u8* header=ram+(DISC_BOOT_ARGS-0x80000000u);
    const u32 entry=read_be32(header+16),size=read_be32(header+20),trailer=read_be32(header+24);
    if(!size || size>0x200000u || trailer>0x200000u-size ||
       !gcn_native_boot_read(&m->peripherals,cpu,DISC_BOOT_IMAGE,0x2460,size+trailer,false))return false;
    loader->text_size=size;

    const bool pal=strchr("PDFISHXYULM",ram[3])!=NULL;
    cpu->msr=0x2032u; /* Floating point, address translation and recoverability. */
    cpu->hid2=0xe0000000u;
    m->spr[920]=cpu->hid2;
    m->spr[1008]=0x0011c464u;
    m->spr[1009]=0x80000000u;
    m->spr[528]=m->spr[536]=0x80001fffu;
    m->spr[529]=m->spr[537]=2;
    m->spr[538]=0xc0001fffu;
    m->spr[539]=0x2au;
    cpu->gpr[1]=pal ? 0x815edca8u : 0x81566550u;
    cpu->gpr[2]=pal ? 0x814b5b20u : 0x81465cc0u;
    cpu->gpr[13]=pal ? 0x814b4fc0u : 0x81465320u;
    write_be32(ram+0x20,0x0d15ea5eu);
    write_be32(ram+0x28,cpu->ram_size);
    write_be32(ram+0x2c,3);
    write_be32(ram+0xcc,pal ? 1:0);
    write_be32(ram+0xd0,0x01000000u);
    write_be32(ram+0xf8,162000000u);
    write_be32(ram+0xfc,486000000u);
    /* Temporary return handlers until the game installs its own vectors. */
    write_be32(ram+0x300,0x4c000064u);
    write_be32(ram+0x800,0x4c000064u);
    write_be32(ram+0xc00,0x4c000064u);
    /* OSGetTime reads the hardware time base directly. The SDK adds
     * 0x30d8 only for system time. Put the epoch in TB once so both
     * callers see calendar time without doubling the adjustment. */
    cpu->timebase=(u64)media.rtc_counter*40500000ull;
    write_be64(ram+0x30d8,0);
    write_be32(ram+(DISC_BOOT_REPORT-0x80000000u),0x4e800020u); /* report returns */
    cpu->gpr[3]=0x80003100u;
    cpu->gpr[4]=0x80003104u;
    cpu->gpr[5]=0x80003108u;
    fprintf(stderr,"[system-boot] HLE disc %.6s apploader=%08X clock=%u running=%u\n",
            (const char*)ram,entry,media.rtc_counter,media.rtc_running);
    return disc_boot_call(cpu,loader,entry);
}

/* Execute the one-instruction stubs disc_boot_start wrote while their live
 * words are unchanged: the apploader's report callback and the temporary
 * exception returns (the apploader's cache sync raises `sc`). They are the
 * boot provider's own code, not disc code, so they have no compiled body.
 * Once the game installs its handlers the guard declines. */
static bool disc_boot_stub(CPUState* cpu) {
    const u32 pc=cpu->pc,offset=pc&0x1FFFFFFFu;
    const bool report=pc==DISC_BOOT_REPORT;
    if(!report && offset!=0x300u && offset!=0x800u && offset!=0xc00u)return false;
    if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,cpu->ram+offset,4,false))return false;
    const u32 word=read_be32(cpu->ram+offset);
    if(report && word==0x4e800020u) {
        cpu->pc=cpu->lr&~3u;
    } else if(!report && word==0x4c000064u && !(cpu->msr&PPC_MSR_PR)) {
        ppc_rfi(cpu,pc);
    } else {
        return false;
    }
    cpu->downcount-=1;
    return true;
}

static bool disc_boot_next(GcnNativeMachine* m,DiscBoot* loader) {
    CPUState* cpu=m->cpu;
    const u8* args=cpu->ram+(DISC_BOOT_ARGS-0x80000000u);
    switch(loader->stage) {
    case APP_ENTRY:
        loader->main=read_be32(cpu->ram+0x3104);
        loader->close=read_be32(cpu->ram+0x3108);
        loader->stage=APP_INIT;
        cpu->gpr[3]=DISC_BOOT_REPORT;
        return disc_boot_call(cpu,loader,read_be32(cpu->ram+0x3100));
    case APP_READ:
        if(!cpu->gpr[3]) {
            loader->stage=APP_CLOSE;
            return disc_boot_call(cpu,loader,loader->close);
        }
        if(!gcn_native_boot_read(&m->peripherals,cpu,read_be32(args),read_be32(args+8),
                                 read_be32(args+4),false))return false;
        break;
    case APP_INIT:
        loader->stage=APP_READ;
        break;
    case APP_CLOSE:
        if((cpu->gpr[3]&3u) || cpu->gpr[3]-0x80000000u>=cpu->ram_size)return false;
        cpu->pc=cpu->gpr[3];
        cpu->lr=0;
        loader->done=true;
        fprintf(stderr,"[system-boot] apploader handoff %08X\n",cpu->pc);
        return true;
    }
    cpu->gpr[3]=DISC_BOOT_ARGS;
    cpu->gpr[4]=DISC_BOOT_ARGS+4;
    cpu->gpr[5]=DISC_BOOT_ARGS+8;
    return disc_boot_call(cpu,loader,loader->main);
}
