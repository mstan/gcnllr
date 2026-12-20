/* SPDX-License-Identifier: GPL-3.0-or-later
 * RecompCore DI and the maintained LLE SI register device on the same native
 * machine. No title SDK interception or boot RAM initialization: original
 * firmware/apploader drive the real disc commands and controller protocol.
 */
#include "gcnllr/recompcore_peripherals.h"
#include <gc_wii/exclusive_file.h>
#include "gxruntime/guest_memory_dirty.h"
#include "frame_cost.h"
#include <stdlib.h>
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
enum { DISC_RANGE_CAPACITY=4096, DISC_TRACE_CAPACITY=16384 };
typedef struct {u64 offset,size;u8* bytes;} GcnDiscRange;
typedef struct {u64 offset,time_ticks,io_ticks;u32 size;} GcnDiscRead;
typedef struct GcnDiscPreparation {
    GcnDiscRange ranges[DISC_RANGE_CAPACITY];
    GcnDiscRead* reads;
    const char* trace_output;
    size_t count,read_count;
    u64 cached_bytes,hit_reads,miss_reads,resident_reads;
    bool (*eligible)(void*);
    void* user;
} GcnDiscPreparation;

static void free_disc_preparation(GcnDiscPreparation* prep) {
    if(!prep)return;
    for(size_t i=0;i<prep->count;i++)free(prep->ranges[i].bytes);
    free(prep->reads);
    free(prep);
}

static bool load_disc_ranges(GcnDiscPreparation* prep,FILE* disc,u64 disc_size,const char* path) {
    FILE* plan=fopen(path,"r");
    if(!plan)return false;
    const u64 start=gcn_frame_now();
    u64 previous_end=0;
    bool valid=true;
    for(;;) {
        unsigned long long offset,size;
        const int parsed=fscanf(plan,"%llu%llu",&offset,&size);
        if(parsed==EOF)break;
        if(parsed!=2 || !size || offset<previous_end || offset>disc_size ||
           size>disc_size-offset || size>SIZE_MAX || prep->count==DISC_RANGE_CAPACITY) {
            valid=false;
            break;
        }
        GcnDiscRange* range=&prep->ranges[prep->count++];
        *range=(GcnDiscRange){offset,size,malloc((size_t)size)};
        if(!range->bytes || !seek_disc(disc,offset) ||
           fread(range->bytes,1,(size_t)size,disc)!=(size_t)size) {
            valid=false;
            break;
        }
        previous_end=offset+size;
        prep->cached_bytes+=size;
    }
    valid=valid && !ferror(plan) && prep->count>0;
    fclose(plan);
    if(valid)
        fprintf(stderr,"[native-di] prefetched ranges=%zu bytes=%llu mount_ticks=%llu\n",prep->count,
            (unsigned long long)prep->cached_bytes,(unsigned long long)(gcn_frame_now()-start));
    return valid;
}

/* Warm only the files declared by the verified title. Keep the mounted
 * image as authority, including any effective content overlays. On a
 * partial read or allocation failure leave the whole original path intact. */
bool gcn_native_peripherals_resident(GcnNativePeripherals* p,const GcnDiscSpan* spans,size_t count,
                                     bool (*eligible)(void*),void* user) {
    if(!p->disc || !count || count>DISC_RANGE_CAPACITY || !eligible)return false;
    GcnDiscPreparation* prep=p->disc_preparation;
    if(prep && prep->count)return false; /* explicit developer prefetch plan */
    if(!prep)prep=calloc(1,sizeof(*prep));
    if(!prep)return false;
    const u64 start=gcn_frame_now();
    u64 end=0;
    for(size_t i=0;i<count;i++) {
        const u64 offset=spans[i].offset;
        const u32 size=spans[i].size;
        if(!size || offset<end || offset+size>p->disc_size ||
           prep->cached_bytes+size>(512ull<<20))goto fail;
        GcnDiscRange* r=&prep->ranges[prep->count++];
        *r=(GcnDiscRange){offset,size,malloc(size)};
        if(!r->bytes || !seek_disc(p->disc,offset) ||
           fread(r->bytes,1,size,p->disc)!=size)goto fail;
        prep->cached_bytes+=size;
        end=offset+size;
    }
    prep->eligible=eligible;
    prep->user=user;
    p->disc_preparation=prep;
    fprintf(stderr,"[native-di] resident spans=%zu bytes=%llu mount_ticks=%llu\n",count,
            (unsigned long long)prep->cached_bytes,(unsigned long long)(gcn_frame_now()-start));
    return true;
fail:
    while(prep->count)free(prep->ranges[--prep->count].bytes);
    prep->cached_bytes=0;
    if(!p->disc_preparation)free(prep);
    return false;
}

static const u8* find_disc_range(const GcnDiscPreparation* prep,u64 offset,u32 size) {
    if(!prep || !prep->count)return NULL;
    size_t lo=0,hi=prep->count;
    while(lo<hi) {
        const size_t mid=lo+(hi-lo)/2;
        if(prep->ranges[mid].offset<=offset)lo=mid+1;
        else hi=mid;
    }
    if(lo) {
        const GcnDiscRange* range=&prep->ranges[lo-1];
        const u64 start=offset-range->offset;
        if(start<range->size && size<=range->size-start) {
            return range->bytes+(size_t)start;
        }
    }
    return NULL;
}

static void finish_disc_preparation(GcnDiscPreparation* prep) {
    if(!prep)return;
    if(prep->count)
        fprintf(stderr,"[native-di] range-provider hits=%llu demand_reads=%llu\n",
            (unsigned long long)prep->hit_reads,(unsigned long long)prep->miss_reads);
    if(prep->eligible)
        fprintf(stderr,"[native-di] resident completions=%llu\n",(unsigned long long)prep->resident_reads);
    if(prep->reads) {
        FILE* trace=gc_wii_fopen_new(prep->trace_output,0);
        if(trace) {
            fputs("offset,size,time_ticks,io_ticks\n",trace);
            const size_t count=prep->read_count<DISC_TRACE_CAPACITY ? prep->read_count:DISC_TRACE_CAPACITY;
            for(size_t i=0;i<count;i++) {
                const GcnDiscRead* read=&prep->reads[i];
                fprintf(trace,"%llu,%u,%llu,%llu\n",(unsigned long long)read->offset,read->size,
                    (unsigned long long)read->time_ticks,(unsigned long long)read->io_ticks);
            }
            fclose(trace);
            if(prep->read_count>count)
                fprintf(stderr,"[native-di] discarded %zu trace entries\n",prep->read_count-count);
        }
    }
    free_disc_preparation(prep);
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
#include "disc_audio.inc"

static DolDiCommandResult di_execute(void* user, DolDiCommand* command) {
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
    if(opcode==0xE1 || opcode==0xE2)return disc_stream_command(p,command);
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
            size!=command->dma_length || offset>p->disc_size || size>p->disc_size-offset) {
            p->drive_error=0x00052100u;
            return DOL_DI_COMMAND_ERROR;
        }
        GcnDiscPreparation* prep=p->disc_preparation;
        const u8* cached=find_disc_range(prep,offset,size);
        if(prep && prep->count) {
            if(cached)++prep->hit_reads;
            else ++prep->miss_reads;
        }
        const u64 seek_start=gcn_frame_now();
        const u64 io_begin_ns=gcn_hitch_now_ns();
        u64 io_ticks=0;
        if(!cached) {
            const bool seek_ok=seek_disc(p->disc,offset);
            io_ticks=gcn_frame_now()-seek_start;
            if(!seek_ok) {
                p->disc_io_ticks+=io_ticks;
                p->drive_error=0x00052100u;
                return DOL_DI_COMMAND_ERROR;
            }
        }
        if(!dma_before(p,command,size)) {
            p->disc_io_ticks+=io_ticks;
            return DOL_DI_COMMAND_ERROR;
        }
        const u64 io_start=gcn_frame_now();
        size_t actual=size;
        if(cached)
            memcpy(target,cached,size);
        else
            actual=fread(target,1,size,p->disc);
        io_ticks+=gcn_frame_now()-io_start;
        p->disc_io_ticks+=io_ticks;
        gcn_hitch_record(GCN_HITCH_DISC_IO,size,offset,io_begin_ns,gcn_hitch_now_ns(),0);
        if(prep && prep->reads) {
            const size_t index=prep->read_count++;
            if(index<DISC_TRACE_CAPACITY)prep->reads[index]=(GcnDiscRead){offset,seek_start,io_ticks,size};
        }
        /* Publish every actual write before the register device signals
         * completion, including a short read that returns a drive error. */
        if (actual) dma_after(p,command,(u32)actual);
        if (actual!=size) {p->drive_error=0x00031100u;return DOL_DI_COMMAND_ERROR;}
        p->disc_reads++;p->disc_bytes+=size;
        p->last_disc_offset=offset;p->last_disc_size=size;
        return DOL_DI_COMMAND_COMPLETE;
    }
    p->drive_error=0x00052000u; /* invalid command; never fabricate success */
    return DOL_DI_COMMAND_ERROR;
}
/* The boot provider is a synchronous drive client. Use the same bounds,
 * mount, DMA notifications and error results as later guest DI commands. */
bool gcn_native_boot_read(GcnNativePeripherals* p,CPUState* cpu,u32 address,u32 offset,u32 size,bool disc_id) {
    if((offset&3u) || (address>>30)!=2u || (disc_id && (offset || size!=32)))return false;
    DolDiCommand read={.cpu=cpu,.command={disc_id ? 0xA8000040u:0xA8000000u,offset>>2,size},
        .dma_address=address&0x3FFFFFFFu,.dma_length=size,.dma=true};
    if(di_execute(p,&read)!=DOL_DI_COMMAND_COMPLETE)return false;
    if(!disc_id)return true;
    DolDiCommand stream={.cpu=cpu,.command={cpu->ram[8] ? 0xE4010000u:0xE4000000u}};
    return di_execute(p,&stream)==DOL_DI_COMMAND_COMPLETE;
}
static DolDiCommandResult di_command(void* user,DolDiCommand* command) {
    GcnNativePeripherals* p=user;
    p->read.pending=0;
    if((command->command[0]>>24)==0xA8 && p->disc) {
        const u32 subcommand=command->command[0]&0xFFu;
        const u64 offset=subcommand==0x40 ? 0 : (u64)command->command[1]*4u;
        const u32 size=subcommand==0x40 ? 32 : command->command[2];
        if((subcommand==0 || subcommand==0x40) && size &&
           size==command->dma_length && dma_pointer(command,size) &&
           offset<=p->disc_size && size<=p->disc_size-offset) {
            /* Only an actual resident file request during the bound loader
             * can complete from memory. Use the normal bounds, DMA observers,
             * error and TCINT paths. No time advance or audio intervention. */
            GcnDiscPreparation* prep=p->disc_preparation;
            if(!subcommand && prep && prep->eligible && find_disc_range(prep,offset,size) &&
               prep->eligible(prep->user)) {
                const DolDiCommandResult result=di_execute(p,command);
                if(result==DOL_DI_COMMAND_COMPLETE)++prep->resident_reads;
                return result;
            }
            /* Host file speed must not collapse guest completion ordering.
             * The SDK can initialize a stream across several reads before
             * its first DSP parameter sync. Use the existing shared drive
             * policy, then publish both DMA bytes and TCINT at the deadline. */
            const u64 delay=gcn_di_read_delay(&p->read.timing,offset,size);
            if(!delay || delay>UINT64_MAX-p->read.timing.now_cycles)
                return DOL_DI_COMMAND_ERROR;
            p->read.due=p->read.timing.now_cycles+delay;
            memcpy(p->read.command,command->command,sizeof(p->read.command));
            p->read.address=command->dma_address;p->read.length=command->dma_length;
            p->read.pending=1;
            return DOL_DI_COMMAND_DEFERRED;
        }
    }
    return di_execute(user,command);
}
u64 gcn_native_peripherals_deadline(const GcnNativePeripherals* p,u64 now) {
    if(!p->read.pending)return UINT64_MAX;
    return p->read.due>now ? p->read.due-now:1;
}
bool gcn_native_peripherals_advance(GcnNativePeripherals* p,CPUState* cpu,u64 now) {
    if(now<p->read.timing.now_cycles)return false;
    p->read.timing.now_cycles=now;
    if(!p->read.pending || now<p->read.due)return true;
    p->read.pending=0;
    if(!(p->di.control&DOL_DI_CONTROL_TSTART))return true;
    DolDiCommand command={.cpu=cpu,
        .command={p->read.command[0],p->read.command[1],p->read.command[2]},
        .dma_address=p->read.address,.dma_length=p->read.length,
        .dma=true,.write=false,.immediate_data=&p->di.immediate_data};
    const DolDiCommandResult result=di_execute(p,&command);
    if(result==DOL_DI_COMMAND_DEFERRED)return false;
    dol_di_complete_command(&p->di,result);
    return true;
}
void gcn_native_peripherals_init(GcnNativePeripherals* p) {
    memset(p,0,sizeof(*p));
    dol_di_init(&p->di);gcn_si_init(&p->si);
    dol_di_set_command_callback(&p->di,di_command,p);
    gcn_native_peripherals_reset_drive(p,false);
}
void gcn_native_peripherals_reset_drive(GcnNativePeripherals* p,bool spinup) {
    const u64 now=p->read.timing.now_cycles;
    if(p->read.pending)dol_di_complete_command(&p->di,DOL_DI_COMMAND_ERROR);
    memset(&p->read,0,sizeof(p->read));
    p->read.timing.core_clock=486000000u;p->read.timing.now_cycles=now;
    p->drive_state=!p->disc ? DRIVE_COVER_OPEN:spinup ? DRIVE_ID_NOT_READ:DRIVE_CHANGED;
    p->drive_error=0;
    p->streaming_enabled=false;
    memset(&p->stream,0,sizeof(p->stream));p->cache_size=0;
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
    GcnDiscPreparation* prep=NULL;
    const char* plan=getenv("GCNLLR_DISC_PREFETCH_PLAN");
    const char* trace=getenv("GCNLLR_DISC_READ_TRACE");
    if ((plan && *plan) || (trace && *trace)) {
        prep=calloc(1,sizeof(*prep));
        if(!prep || (plan && *plan && !load_disc_ranges(prep,file,(u64)length,plan))) {
            free_disc_preparation(prep);fclose(file);return false;
        }
        if(trace && *trace) {
            prep->reads=malloc(DISC_TRACE_CAPACITY*sizeof(*prep->reads));
            if(!prep->reads) {
                free_disc_preparation(prep);fclose(file);return false;
            }
            prep->trace_output=trace;
        }
    }
    if (p->disc) fclose(p->disc);
    finish_disc_preparation(p->disc_preparation);
    p->disc_preparation=prep;
    p->disc=file;p->disc_size=(u64)length;p->drive_error=0;
    dol_di_set_disc_present(&p->di,true);
    gcn_native_peripherals_reset_drive(p,false);
    return true;
}
void gcn_native_peripherals_close(GcnNativePeripherals* p) {
    if (p->disc) fclose(p->disc);
    finish_disc_preparation(p->disc_preparation);p->disc_preparation=NULL;
    p->disc=NULL;p->disc_size=0;
    dol_di_set_disc_present(&p->di,false);
    gcn_native_peripherals_reset_drive(p,false);
}
void gcn_native_peripherals_beam_poll(GcnNativePeripherals* p,u32 halfline,int field) {
    if(halfline==p->si.next_poll_halfline)p->pad_polls++;
#ifdef GCNLLR_GBA_LINK
    gcn_si_beam_poll_devices(&p->si,halfline,field,&p->devices);
#else
    gcn_si_beam_poll(&p->si,halfline,field);
#endif
}
bool gcn_native_peripherals_si_pending(const GcnNativePeripherals* p) {
    return p->si.irq_level!=0;
}
#ifdef GCNLLR_GBA_LINK
#include "gcnllr/recompcore_link_events.h"
/* NOREP latch observation on device ports. Reads the latches only; the SI
 * register file and its side effects are untouched. */
static u32 device_norep(const GcnNativePeripherals* p) {
    u32 latched=0;
    for(u32 port=0;port<GCN_SI_CHANNELS && port<GCN_LINK_PORTS;++port)
        if((p->devices.ports&(1u<<port)) && p->si.ch[port].norep)latched|=1u<<port;
    return latched;
}
static void device_norep_changed(GcnNativePeripherals* p,u32 before,u32 after) {
    if(!p->link_observer || before==after)return;
    for(u32 port=0;port<GCN_LINK_PORTS;++port) {
        const u32 bit=1u<<port;
        if((after&bit) && !(before&bit))p->link_observer(p->link_observer_user,port,GCN_LINK_EVENT_NOREP_LATCH);
        else if((before&bit) && !(after&bit))p->link_observer(p->link_observer_user,port,GCN_LINK_EVENT_NOREP_CLEAR);
    }
}
#endif
void gcn_native_peripherals_si_advance(GcnNativePeripherals* p,u64 now) {
#ifdef GCNLLR_GBA_LINK
    const u32 before=device_norep(p);
    gcn_si_advance(&p->si,now,&p->devices);
    device_norep_changed(p,before,device_norep(p));
#else
    gcn_si_advance(&p->si,now,NULL);
#endif
}
u64 gcn_native_peripherals_si_deadline(const GcnNativePeripherals* p,u64 now) {
    return gcn_si_deadline(&p->si,now);
}
static void si_spacing_start(GcnNativePeripherals* p) {
    GcnSiSpacing* s=&p->si_spacing[p->si.xfer_chan];
    const u64 start=p->si.xfer_start;
    if(s->started && start>=s->last) {
        const unsigned kind=s->last_command==0x14 ? 0:s->last_command==0x15 ? 1:2;
        const u64 us=(start-s->last)/486u;
        if(!s->count[kind] || us<s->min[kind])s->min[kind]=us;
        s->count[kind]++;s->bins[kind][us<GCN_SI_SPACING_BINS-1 ? us:GCN_SI_SPACING_BINS-1]++;
    }
    s->started=1;s->last=start;s->last_command=p->si.xfer_buf[0];s->starts++;
}
void gcn_native_peripherals_si_report(const GcnNativePeripherals* p,FILE* out) {
    static const char* const kinds[GCN_SI_SPACING_KINDS]={"after-0x14","after-0x15","after-other"};
    for(u32 port=0;port<GCN_SI_CHANNELS;port++) {
        const GcnSiSpacing* s=&p->si_spacing[port];
        if(!s->starts)continue;
        fprintf(out,"[system-si-spacing] port=%u starts=%llu",port,(unsigned long long)s->starts);
        for(u32 k=0;k<GCN_SI_SPACING_KINDS;k++) {
            if(!s->count[k])continue;
            u64 seen=0;u32 median=0;
            for(u32 b=0;b<GCN_SI_SPACING_BINS;b++)if((seen+=s->bins[k][b])*2>=s->count[k]){median=b;break;}
            fprintf(out," %s(n=%llu min_us=%llu median_us=%u)",kinds[k],(unsigned long long)s->count[k],
                    (unsigned long long)s->min[k],median);
        }
        fputc('\n',out);
    }
}
bool gcn_native_peripherals_read(GcnNativePeripherals* p, u32 address, u8 size, u64* value) {
    if (dol_di_mmio_contains(address)) {*value=dol_di_mmio_read(&p->di,address,size);return true;}
    if (address>=GCN_SI_BASE && address<GCN_SI_BASE+GCN_SI_SIZE) {
        *value=gcn_si_read(&p->si,NULL,address,size);
#ifdef GCNLLR_GBA_LINK
        /* A guest SISR read that observed NOREP on a device port. */
        if(p->link_observer && address-GCN_SI_BASE==GCN_SI_SISR) {
            const u32 latched=device_norep(p);
            for(u32 port=0;port<GCN_LINK_PORTS;++port)
                if(latched&(1u<<port))p->link_observer(p->link_observer_user,port,GCN_LINK_EVENT_NOREP_READ);
        }
#endif
        return true;
    }
    return false;
}
bool gcn_native_peripherals_write(GcnNativePeripherals* p, CPUState* cpu, u32 address, u8 size, u64 value) {
    if (dol_di_mmio_contains(address)) {
        dol_di_mmio_write(&p->di,cpu,address,size,value);
        if(!(p->di.control&DOL_DI_CONTROL_TSTART))p->read.pending=0;
        return true;
    }
    if (address<GCN_SI_BASE || address>=GCN_SI_BASE+GCN_SI_SIZE) return false;
#ifdef GCNLLR_GBA_LINK
    const u32 norep_before=device_norep(p);
    gcn_si_write_devices(&p->si,address,(u32)value,size,&p->devices);
    device_norep_changed(p,norep_before,device_norep(p));
#else
    gcn_si_write(&p->si,cpu,address,(u32)value,size);
#endif
    if(size==4 && address==GCN_SI_BASE+GCN_SI_COMCSR && (value&GCN_SI_CSR_TSTART)) {
        p->pad_transfers++;
        if(p->si.xfer_stage==GCN_SI_XFER_REQUEST)si_spacing_start(p);
    }
    return true;
}

void gcn_native_peripherals_capture(const GcnNativePeripherals* p,GcnNativePeripheralsState* state) {
    memset(state,0,sizeof(*state));
    memcpy(state->di,&p->di,sizeof(state->di));
    memcpy(state->si,&p->si,sizeof(state->si));
    state->input[0]=p->si.input;
    memcpy(state->input+1,p->si.other_inputs,sizeof(p->si.other_inputs));
    state->next_poll_halfline=p->si.next_poll_halfline;
    state->drive_error=p->drive_error;state->drive_state=p->drive_state;
    state->streaming_enabled=p->streaming_enabled;
    state->stream=p->stream;
    state->disc_present=p->disc!=NULL;state->disc_size=p->disc_size;
    state->read=p->read;
}

bool gcn_native_peripherals_restore(GcnNativePeripherals* p,const GcnNativePeripheralsState* state) {
    if(!p || !state || state->drive_state>DRIVE_ID_NOT_READ ||
       (state->drive_state>DRIVE_CHANGED && state->drive_state<DRIVE_MOTOR_STOPPED) ||
       state->streaming_enabled>1u || !disc_stream_valid(state) ||
       state->disc_present!=(p->disc!=NULL) || state->disc_size!=p->disc_size ||
       state->read.pending>1u || state->read.timing.core_clock!=486000000u)return false;
    DolDi drive={0};memcpy(&drive,state->di,sizeof(state->di));
    if(state->read.pending && (!state->disc_present ||
       !(drive.control&DOL_DI_CONTROL_TSTART) ||
       (state->read.command[0]>>24)!=0xA8 || !state->read.length ||
       state->read.due<state->read.timing.now_cycles))return false;
    GcnSi serial={0};
    memcpy(&serial,state->si,sizeof(state->si));
    if(serial.irq_level<0 || serial.irq_level>1)return false;
    /* An in-flight transfer is guest state: TSTART is set exactly while one
     * is pending, its points are ordered and its lengths are real. */
    if(serial.xfer_stage>GCN_SI_XFER_REPLY || serial.xfer_chan>=GCN_SI_CHANNELS ||
       serial.xfer_device>1u || serial.xfer_result>1u ||
       (serial.xfer_stage!=GCN_SI_XFER_IDLE)!=((serial.comcsr&GCN_SI_CSR_TSTART)!=0))return false;
    if(serial.xfer_stage!=GCN_SI_XFER_IDLE &&
       (!serial.xfer_tx || serial.xfer_tx>128u || !serial.xfer_rx || serial.xfer_rx>128u ||
        serial.xfer_start>serial.xfer_turn || serial.xfer_turn>serial.xfer_due))return false;
    for(unsigned port=0;port<GCN_SI_CHANNELS;port++) {
        const GcnSiChannel* channel=&serial.ch[port];
        if(channel->connected>1u || channel->rdst>1u || channel->norep>1u)return false;
    }
    memcpy(&p->di,state->di,sizeof(state->di));
    memcpy(&p->si,state->si,sizeof(state->si));
    p->si.input=state->input[0];
    memcpy(p->si.other_inputs,state->input+1,sizeof(p->si.other_inputs));
    p->si.next_poll_halfline=state->next_poll_halfline;
    p->drive_error=state->drive_error;p->drive_state=state->drive_state;
    p->streaming_enabled=state->streaming_enabled!=0;
    p->stream=state->stream;p->cache_size=0;
    p->read=state->read;
    return true;
}
