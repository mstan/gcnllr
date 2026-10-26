/* SPDX-License-Identifier: GPL-3.0-or-later
 * RecompCore DI and the maintained LLE SI register device on the same native
 * machine. No title SDK interception or boot RAM initialization: original
 * firmware/apploader drive the real disc commands and controller protocol.
 */
#include "gcnllr/recompcore_peripherals.h"
#include "gxruntime/guest_memory_dirty.h"
#include <string.h>

/* Same DVD drive lifecycle and RequestError encoding as the maintained
 * DVDInterface floor. State occupies the high byte; sense data the low 24. */
enum { DRIVE_READY=0,DRIVE_READY_NO_READS=1,DRIVE_COVER_OPEN=2,
       DRIVE_CHANGED=3,DRIVE_MOTOR_STOPPED=5,DRIVE_ID_NOT_READ=6 };
static bool can_read(GcnNativePeripherals* p) {
    if(!p->disc)p->drive_error=0x23A00;
    else if(p->drive_state==DRIVE_CHANGED)p->drive_error=0x62800;
    else if(p->drive_state==DRIVE_MOTOR_STOPPED)p->drive_error=0x20400;
    else if(p->drive_state==DRIVE_ID_NOT_READ)p->drive_error=0x20401;
    else return true;
    return false;
}

static void store32(u8* bytes, u32 value) {
    bytes[0]=(u8)(value>>24); bytes[1]=(u8)(value>>16);
    bytes[2]=(u8)(value>>8); bytes[3]=(u8)value;
}
static u32 load32(const u8* p) {
    return (u32)p[0]<<24 | (u32)p[1]<<16 | (u32)p[2]<<8 | p[3];
}
static bool seek_disc(FILE* file, u64 offset) {
#ifdef _WIN32
    return offset <= INT64_MAX && _fseeki64(file, (s64)offset, SEEK_SET)==0;
#else
    return offset <= INT64_MAX && fseeko(file, (off_t)offset, SEEK_SET)==0;
#endif
}
static u8* dma_pointer(DolDiCommand* command, u32 size) {
    CPUState* cpu=command->cpu;
    const u32 offset=command->dma_address;
    if (!cpu || !command->dma || command->write || offset>cpu->ram_size ||
        size>cpu->ram_size-offset) return NULL;
    return cpu->ram+offset;
}
static bool dma_before(GcnNativePeripherals* p,DolDiCommand* command, u32 size) {
    if(p->writing && !p->writing(p->written_user,command->dma_address,size))return false;
    if (g_mem_write_journal)
        g_mem_write_journal(command->dma_address,size,g_mem_write_journal_user);
    return true;
}
static void dma_after(GcnNativePeripherals* p,DolDiCommand* command, u32 size) {
    dol_guest_memory_dirty_mark(command->dma_address,size);
    if(p->written)p->written(p->written_user,command->dma_address,size);
}
static DolDiCommandResult di_command(void* user, DolDiCommand* command) {
    GcnNativePeripherals* p=user;
    static u32 reported;
    if(reported++<16)fprintf(stderr,"[native-di] command=%08X,%08X,%08X dma=%u address=%08X length=%u\n",
        command->command[0],command->command[1],command->command[2],command->dma,command->dma_address,command->dma_length);
    const u32 opcode=command->command[0]>>24;
    if (opcode==0xE0) { /* RequestError is an immediate response. */
        if (command->dma || command->write) return DOL_DI_COMMAND_ERROR;
        const u32 state=p->drive_state ? p->drive_state-1u:0;
        *command->immediate_data=(state<<24)|p->drive_error;
        p->drive_error=0;
        return DOL_DI_COMMAND_COMPLETE;
    }
    p->drive_error=0;
    if (opcode==0x12) {
        u8* target=dma_pointer(command,32);
        if (!target || command->dma_length!=32) return DOL_DI_COMMAND_ERROR;
        if(!dma_before(p,command,32))return DOL_DI_COMMAND_ERROR;
        memset(target,0,32);
        /* Same retail inquiry identity as the maintained drive floor and
         * donor. It describes the drive, independent of inserted media. */
        store32(target,2);store32(target+4,0x20060526);store32(target+8,0x41000000);
        dma_after(p,command,32);
        return DOL_DI_COMMAND_COMPLETE;
    }
    if (!p->disc) {
        p->drive_error=0x00023A00u; /* medium not present; state is separate */
        return DOL_DI_COMMAND_ERROR;
    }
    if(opcode==0xE4) { /* AudioBufferConfig: valid between spinup/ID and data reads. */
        if(command->dma || command->write || !can_read(p))return DOL_DI_COMMAND_ERROR;
        if(p->drive_state==DRIVE_READY){p->drive_error=0x52402;return DOL_DI_COMMAND_ERROR;}
        p->streaming_enabled=((command->command[0]>>16)&1u)!=0;
        return DOL_DI_COMMAND_COMPLETE;
    }
    if (opcode==0xAB) { /* Seek: validate the requested medium position. */
        if ((u64)command->command[1]*4u>=p->disc_size) {
            p->drive_error=0x00052100u;
            return DOL_DI_COMMAND_ERROR;
        }
        return DOL_DI_COMMAND_COMPLETE;
    }
    if (opcode==0xA8) {
        const u32 subcommand=command->command[0]&0xFFu;
        if(subcommand==0x40 && p->drive_state==DRIVE_ID_NOT_READ)p->drive_state=DRIVE_READY_NO_READS;
        else if(p->drive_state==DRIVE_READY_NO_READS)p->drive_state=DRIVE_READY;
        if(!can_read(p))return DOL_DI_COMMAND_ERROR;
        const u64 offset=subcommand==0x40 ? 0 : (u64)command->command[1]*4u;
        const u32 size=subcommand==0x40 ? 32 : command->command[2];
        u8* target=dma_pointer(command,size);
        if ((subcommand!=0 && subcommand!=0x40) || !size || !target ||
            size!=command->dma_length || offset>p->disc_size || size>p->disc_size-offset ||
            !seek_disc(p->disc,offset)) {
            p->drive_error=0x00052100u;
            return DOL_DI_COMMAND_ERROR;
        }
        if(!dma_before(p,command,size))return DOL_DI_COMMAND_ERROR;
        const size_t actual=fread(target,1,size,p->disc);
        /* Publish every actual write before the register device signals
         * completion, including a short read that returns a drive error. */
        if (actual) dma_after(p,command,(u32)actual);
        if (actual!=size) {p->drive_error=0x00031100u;return DOL_DI_COMMAND_ERROR;}
        p->disc_reads++;p->disc_bytes+=size;
        return DOL_DI_COMMAND_COMPLETE;
    }
    p->drive_error=0x00052000u; /* invalid command; never fabricate success */
    return DOL_DI_COMMAND_ERROR;
}
void gcn_native_peripherals_init(GcnNativePeripherals* p) {
    memset(p,0,sizeof(*p));
    dol_di_init(&p->di);gcn_si_init(&p->si);
    dol_di_set_command_callback(&p->di,di_command,p);
    p->pad_connected[0]=true;
    gcn_native_peripherals_reset_drive(p,false);
}
void gcn_native_peripherals_reset_drive(GcnNativePeripherals* p,bool spinup) {
    p->drive_state=!p->disc ? DRIVE_COVER_OPEN:spinup ? DRIVE_ID_NOT_READ:DRIVE_CHANGED;
    p->drive_error=0;
    p->streaming_enabled=false;
}
bool gcn_native_peripherals_mount(GcnNativePeripherals* p, const char* path) {
    FILE* file=fopen(path,"rb");
    if (!file) return false;
    u8 header[32];
    bool valid=fread(header,1,sizeof(header),file)==sizeof(header) &&
        load32(header+0x1C)==0xC2339F3Du;
#ifdef _WIN32
    valid=valid && _fseeki64(file,0,SEEK_END)==0;
    const s64 length=valid ? _ftelli64(file) : -1;
#else
    valid=valid && fseeko(file,0,SEEK_END)==0;
    const s64 length=valid ? (s64)ftello(file) : -1;
#endif
    if (!valid || length<32) {fclose(file);return false;}
    if (p->disc) fclose(p->disc);
    p->disc=file;p->disc_size=(u64)length;p->drive_error=0;
    dol_di_set_disc_present(&p->di,true);
    gcn_native_peripherals_reset_drive(p,false);
    return true;
}
void gcn_native_peripherals_close(GcnNativePeripherals* p) {
    if (p->disc) fclose(p->disc);
    p->disc=NULL;p->disc_size=0;
    dol_di_set_disc_present(&p->di,false);
    gcn_native_peripherals_reset_drive(p,false);
}
static void pad_input(GcnNativePeripherals* p) {
    /* The maintained SI floor currently models one controller input. The
     * native machine exposes port zero; the other three ports are absent. */
    for(u32 n=0;n<4;n++)p->si.ch[n].connected=p->pad_connected[n];
    const DolPadState* pad=&p->pads[0];
    const GcnSiPadInput input={pad->button,
        (u8)((int)pad->stick_x+128),(u8)((int)pad->stick_y+128),
        (u8)((int)pad->substick_x+128),(u8)((int)pad->substick_y+128),
        (pad->button&GCN_SI_PAD_L) ? 255:pad->trigger_left,
        (pad->button&GCN_SI_PAD_R) ? 255:pad->trigger_right};
    gcn_si_set_input(&p->si,&input);
}
void gcn_native_peripherals_beam_poll(GcnNativePeripherals* p,u32 halfline,int field) {
    pad_input(p);
    if(halfline==p->si.next_poll_halfline)p->pad_polls++;
    gcn_si_beam_poll(&p->si,halfline,field);
}
bool gcn_native_peripherals_si_pending(const GcnNativePeripherals* p) {
    return p->si.irq_level!=0;
}
bool gcn_native_peripherals_read(GcnNativePeripherals* p, u32 address, u8 size, u64* value) {
    if (dol_di_mmio_contains(address)) {*value=dol_di_mmio_read(&p->di,address,size);return true;}
    if (address>=GCN_SI_BASE && address<GCN_SI_BASE+GCN_SI_SIZE) {
        *value=gcn_si_read(&p->si,NULL,address,size);return true;
    }
    return false;
}
bool gcn_native_peripherals_write(GcnNativePeripherals* p, CPUState* cpu, u32 address, u8 size, u64 value) {
    if (dol_di_mmio_contains(address)) {dol_di_mmio_write(&p->di,cpu,address,size,value);return true;}
    if (address<GCN_SI_BASE || address>=GCN_SI_BASE+GCN_SI_SIZE) return false;
    pad_input(p);
    gcn_si_write(&p->si,cpu,address,(u32)value,size);
    if(size==4 && address==GCN_SI_BASE+GCN_SI_COMCSR && (value&GCN_SI_CSR_TSTART))
        p->pad_transfers++;
    return true;
}
