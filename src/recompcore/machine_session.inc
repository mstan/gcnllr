/* SPDX-License-Identifier: MIT */
/* Gameplay Diagnostics machine glue (beads-dvy.1.57); see session_replay.h.
 *
 * ONE admission. Every pad sample reaches SI only through admit_pads():
 * local host pads, netplay seats, the development replay queue, development
 * overrides and session playback. It runs at guest-defined positions only:
 *   F  the VI field edge (field_present). The VI device raises it when the
 *      guest clock reaches the field boundary, so its field index and guest
 *      cycle count are fixed by guest execution alone. Local host pads have
 *      always been sampled here: sampling point and latency are unchanged.
 *      (The title's PADRead tick was rejected for local pads: it would move
 *      the established sampling point and needs a generated entry hook.)
 *   P  the title's pad-read entry (title.json function_native.replay_pad_read;
 *      Melee 0x8034DA00, PADRead). Netplay admits each agreed tick here because
 *      a peer wait cannot run inside the nested VI/SI device callback, and the
 *      development replay queue stages its tick-indexed inputs here.
 *   S  netplay seat setup before the first instruction; D a development
 *      override outside a tick, which ends recording/playback (no guest-
 *      deterministic position).
 * Each admission increments one sequence. A record names sequence, tick,
 * field index and guest cycles; playback requires the same admission at the
 * same guest position and never consults host time. SI then latches the
 * admitted values at its own guest-timed polls, identically in both runs.
 *
 * Other host values that reach guest state, and how each is settled:
 *   - host output view used by title framing (Melee's widescreen hooks call
 *     dr_native_ui_view_pixel_aspect; update_pixel_aspect writes it to guest
 *     RAM): sampled once per field at the field edge and latched in
 *     ui_view.c for every guest-visible use in that field, recorded as V and
 *     forced on playback, so a replay window cannot change guest state;
 *   - keyboard/mouse samples read by title code: recorded as K per read;
 *   - SRAM, the RTC start value and memory-card images: recorded as media and
 *     replayed from volatile copies; after boot the RTC advances from guest
 *     cycles only (rtc.c gcn_rtc_read_clock);
 *   - disc read completion (peripherals.c gcn_di_read_delay), timebase,
 *     VI/SI/DSP/AI/PE deadlines: guest cycles only;
 *   - GPU-produced bytes (EFB peeks, resident texture/display copies
 *     materialized into MEM1 when the guest reads them): identical for one
 *     GPU/driver once every renderer choice is guest-deterministic. The one
 *     host-timed choice is a retail draw's specialized pipeline versus the
 *     general fallback while the pipeline compiles; the session owns it
 *     (session_render_decide/drawn, RSTART + R and D records), so a replay uses the
 *     recording's path with any cache contents, including an empty cache.
 *     Every other renderer choice is a function of the guest command stream
 *     (general-variant pipelines and the fallback's staging are created or
 *     waited for blocking; copy-cache verified hits compare guest bytes;
 *     GPU-owned copy versus readback follows guest formats and the guest
 *     reads that materialize; texture replacement has no registration in
 *     this renderer; scanout interpolation and post effects are presentation
 *     only). The header records the adapter; a replay on another warns. */
#include <stdarg.h>
/* Some helpers serve only development or netplay products. */
#if defined(__GNUC__) || defined(__clang__)
#define SESSION_OPTIONAL __attribute__((unused))
#else
#define SESSION_OPTIONAL
#endif

static GcnSessionPad session_pad(const GcnllrPad* pad,bool legacy_triggers) {
    return (GcnSessionPad){(u16)pad->buttons,pad->stick_x,pad->stick_y,pad->substick_x,pad->substick_y,
        (legacy_triggers && (pad->buttons&GCN_SI_PAD_L)) ? 255:pad->trigger_l,
        (legacy_triggers && (pad->buttons&GCN_SI_PAD_R)) ? 255:pad->trigger_r};
}
static const GcnSessionPad session_neutral_pad={0,128,128,128,128,0,0};

SESSION_OPTIONAL static void session_set_port(GcnSessionInput* input,u32 port,const GcnllrPad* pad,bool legacy_triggers) {
    if(port>=GCN_SESSION_PORTS)return;
    if(pad) {
        input->port[port]=session_pad(pad,legacy_triggers);
        input->connected|=1u<<port;
    } else {
        input->port[port]=session_neutral_pad;
        input->connected&=~(1u<<port);
    }
}

/* The SI-visible input before the first admission (power-on state). */
static void session_si_input(const GcnNativeMachine* m,GcnSessionInput* out) {
    const GcnSi* si=&m->peripherals.si;
    memset(out,0,sizeof(*out));
    for(u32 port=0;port<GCN_SI_CHANNELS && port<GCN_SESSION_PORTS;port++) {
        const GcnSiPadInput* in=port==0 ? &si->input : &si->other_inputs[port-1];
        out->port[port]=(GcnSessionPad){in->buttons,in->stick_x,in->stick_y,in->substick_x,
            in->substick_y,in->trigger_l,in->trigger_r};
        if(si->ch[port].connected)out->connected|=1u<<port;
    }
}

/* Playback reached its end, its until-field or a divergence. Stop as a window
 * close does; the exit status comes from gcn_session_exit_code. */
static void session_stop_machine(GcnNativeMachine* m) {
    m->quit=true;
}

/* THE pad admission. Callers start from m->admitted, change the ports they
 * own and pass the complete four-port state. */
static bool admit_pads(GcnNativeMachine* m,char tick,GcnSessionInput* input) {
#ifdef GCNLLR_GBA_LINK
    if(m->blocked_local_ports) {
        for(u32 port=0;port<GCN_SI_CHANNELS;port++)
            if(m->blocked_local_ports&(1u<<port))session_set_port(input,port,NULL,false);
    }
#endif
    if(gcn_session_active() &&
       !gcn_session_admit(tick,gcn_vi_get_field_count(),m->clock.absolute_cycles,input))
        session_stop_machine(m);
    bool ok=true;
#ifdef GCNLLR_GCMB
    // One GameCube pad operates the power switches even without a second
    // input device. Apply after session admission so playback sees the edge.
    static const unsigned direction[]={GCN_SI_PAD_UP,GCN_SI_PAD_RIGHT,GCN_SI_PAD_DOWN,GCN_SI_PAD_LEFT};
    const unsigned b=input->port[0].buttons;
    const unsigned d=b&(direction[0]|direction[1]|direction[2]|direction[3]);
    unsigned toggle=0;
    if ((input->connected&1) && (b&GCN_SI_PAD_Z))
        for (unsigned i=0;i<4;i++)
            if (d==direction[i]) toggle=m->cartridge_ports&(1u<<i);
    if (toggle && !m->swap_down) {
        for (unsigned i=0;i<4;i++)
            if ((toggle&m->peripherals.devices.ports&(1u<<i)) && !gba_host_power_off(m->handhelds,i))
                m->failed=true;
        m->peripherals.devices.ports^=toggle;
    }
    m->swap_down=toggle!=0;
#endif
    for(u32 port=0;port<GCN_SI_CHANNELS && port<GCN_SESSION_PORTS;port++) {
        const GcnSessionPad* p=&input->port[port];
        u16 buttons=p->buttons;
#ifdef GCNLLR_GCMB
        if (!port && toggle) buttons&=~(GCN_SI_PAD_Z|d);
#endif
        const GcnSiPadInput in={buttons,p->stick_x,p->stick_y,p->substick_x,p->substick_y,p->trigger_l,p->trigger_r};
        ok&=gcn_si_set_port(&m->peripherals.si,port,(input->connected&(1u<<port)) ? &in:NULL);
    }
    m->admitted=*input;
    return ok;
}

/* A development or debugger intervention the recording cannot express at a
 * guest-deterministic position: recording stops (one message) and playback
 * ends. Mods, hooks and guest RAM writes made by the title build itself are
 * part of the build identity and are never affected. */
SESSION_OPTIONAL static void session_intervention(const char* what) {
    if(gcn_session_active())gcn_session_suspend(what);
}

/* Title tick (P): development replay-queue inputs staged during the tick, or
 * the recorded input during playback. */
static void session_title_tick(GcnNativeMachine* m) {
    GcnSessionInput input=m->session_has_staged ? m->session_staged : m->admitted;
    m->session_has_staged=false;
    (void)admit_pads(m,'P',&input);
}
SESSION_OPTIONAL static GcnSessionInput session_debug_input(const GcnNativeMachine* m) {
    return m->session_in_tick && m->session_has_staged ? m->session_staged : m->admitted;
}
SESSION_OPTIONAL static bool session_debug_admit(GcnNativeMachine* m,GcnSessionInput* input,const char* what) {
    if(m->session_in_tick) {
        m->session_staged=*input;
        m->session_has_staged=true;
        return true;
    }
    session_intervention(what);
    return admit_pads(m,'D',input);
}

/* ── Scripted host input (GCNLLR_TEST_INPUT_SCRIPT) ───────────────────────
 * Replaces the host controller source for automated hidden runs: the script
 * advances one step per field at the field edge and feeds the same F
 * admission as a physical controller. Commands, one per line ('#' comments):
 *   connect MASK                     connected ports (bit per port)
 *   hold PORT BUTTONS [SX SY CX CY L R]  set a port until changed
 *   release PORT                     neutral port
 *   resize WIDTH HEIGHT             hidden renderer viewport
 *   wait FIELDS
 *   until ADDR VALUE TIMEOUT         wait for guest byte ADDR == VALUE
 *   mash PORT BUTTONS ADDR VALUE TIMEOUT  tap BUTTONS until byte == VALUE
 *   chaos PORTMASK FIELDS SEED       varied sticks/buttons, new pattern every 6 fields
 *   watch ADDR                       log changes of a guest byte (bounded)
 *   mark TEXT                        log TEXT with the field
 *   portrait ID X Y WIDTH HEIGHT     mod media crop in 1280x960 coordinates
 *   quit                             stop the machine at this field edge
 * Numbers accept 0x hex. Logs are bounded to 512 lines. */
enum { SCRIPT_CONNECT, SCRIPT_HOLD, SCRIPT_RELEASE, SCRIPT_WAIT, SCRIPT_UNTIL, SCRIPT_MASH,
       SCRIPT_CHAOS, SCRIPT_WATCH, SCRIPT_MARK, SCRIPT_QUIT, SCRIPT_RESIZE, SCRIPT_PORTRAIT };
typedef struct GcnSessionScriptOp {
    u8 kind,port;
    u16 buttons;
    u8 pad[6];
    u32 address,value,count,seed;
    char text[48];
} GcnSessionScriptOp;
typedef struct GcnSessionScript {
    GcnSessionScriptOp* ops;
    size_t count,pc;
    u32 remaining;   /* fields left in the current timed op */
    bool started,hidden,hidden_match;
    GcnSessionInput input;
    u32 watch[8];u8 watched[8];u32 watches;
    u32 logs;
} GcnSessionScript;

static bool script_number(const char* text,u32* out) {
    char* end;
    if(!text || !*text)return false;
    const unsigned long long v=strtoull(text,&end,0);
    if(*end || v>0xffffffffull)return false;
    *out=(u32)v;
    return true;
}
static void script_log(GcnSessionScript* s,const char* format,...) {
    if(s->logs>=512)return;
    if(++s->logs==512) {fprintf(stderr,"[test-input] log limit reached\n");return;}
    va_list args;va_start(args,format);
    fprintf(stderr,"[test-input] field=%llu ",(unsigned long long)gcn_vi_get_field_count());
    vfprintf(stderr,format,args);
    fputc('\n',stderr);
    va_end(args);
}
static GcnSessionScript* session_script_open(const char* path) {
    FILE* f=path && *path ? fopen(path,"rb") : NULL;
    if(!f) {
        if(path && *path)fprintf(stderr,"[test-input] cannot open %s\n",path);
        return NULL;
    }
    GcnSessionScript* s=calloc(1,sizeof(*s));
    size_t capacity=0;
    char line[256];
    unsigned number=0;
    bool ok=s!=NULL;
    while(ok && fgets(line,sizeof line,f)) {
        ++number;
        char* hash=strchr(line,'#');if(hash)*hash='\0';
        char* word[9]={0};unsigned words=0;
        for(char* t=strtok(line," \t\r\n");t && words<9;t=strtok(NULL," \t\r\n"))word[words++]=t;
        if(!words)continue;
        GcnSessionScriptOp op={0};
        u32 v[8]={0};
        const bool text=!strcmp(word[0],"mark");
        for(unsigned i=1;!text && i<words;i++)if(!script_number(word[i],&v[i-1])) {ok=false;break;}
        if(!ok)break;
        const char* k=word[0];
        if(!strcmp(k,"connect") && words==2) {op.kind=SCRIPT_CONNECT;op.value=v[0]&15u;}
        else if(!strcmp(k,"hold") && (words==3 || words==9) && v[0]<4) {
            op.kind=SCRIPT_HOLD;op.port=(u8)v[0];op.buttons=(u16)v[1];
            const u8 neutral[6]={128,128,128,128,0,0};
            for(unsigned i=0;i<6;i++)op.pad[i]=words==9 ? (u8)v[2+i] : neutral[i];
        }
        else if(!strcmp(k,"release") && words==2 && v[0]<4) {op.kind=SCRIPT_RELEASE;op.port=(u8)v[0];}
        else if(!strcmp(k,"resize") && words==3) {op.kind=SCRIPT_RESIZE;op.address=v[0];op.value=v[1];}
        else if(!strcmp(k,"wait") && words==2) {op.kind=SCRIPT_WAIT;op.count=v[0];}
        else if(!strcmp(k,"until") && words==4) {op.kind=SCRIPT_UNTIL;op.address=v[0];op.value=v[1];op.count=v[2];}
        else if(!strcmp(k,"mash") && words==6 && v[0]<4) {
            op.kind=SCRIPT_MASH;op.port=(u8)v[0];op.buttons=(u16)v[1];op.address=v[2];op.value=v[3];op.count=v[4];
        }
        else if(!strcmp(k,"chaos") && words==4) {op.kind=SCRIPT_CHAOS;op.value=v[0]&15u;op.count=v[1];op.seed=v[2];}
        else if(!strcmp(k,"watch") && words==2) {op.kind=SCRIPT_WATCH;op.address=v[0];}
        else if(text && words>=2) {op.kind=SCRIPT_MARK;snprintf(op.text,sizeof op.text,"%s",word[1]);}
        else if(!strcmp(k,"portrait") && words==6 && v[0]<256 &&
                v[1]<1280 && v[2]<960 && v[3]>0 && v[3]<=1280-v[1] &&
                v[4]>0 && v[4]<=960-v[2]) {
            op.kind=SCRIPT_PORTRAIT; op.value=v[0]; op.address=(v[1]<<16)|v[2];
            op.seed=(v[3]<<16)|v[4];
        }
        else if(!strcmp(k,"quit") && words==1) op.kind=SCRIPT_QUIT;
        else {ok=false;break;}
        if(s->count==capacity) {
            capacity=capacity ? capacity*2 : 64;
            GcnSessionScriptOp* grown=realloc(s->ops,capacity*sizeof(*grown));
            if(!grown){ok=false;break;}
            s->ops=grown;
        }
        s->ops[s->count++]=op;
    }
    fclose(f);
    if(!ok) {
        fprintf(stderr,"[test-input] invalid script line %u in %s\n",number,path);
        if(s)free(s->ops);
        free(s);
        return NULL;
    }
    for(u32 port=0;port<4;port++)s->input.port[port]=session_neutral_pad;
    s->input.connected=1u;
    fprintf(stderr,"[test-input] scripted host input: %zu commands (test-only; replaces host controllers)\n",s->count);
    return s;
}
static void session_script_close(GcnSessionScript* s) {
    if(!s)return;
    free(s->ops);
    free(s);
}
static bool script_byte(const GcnNativeMachine* m,u32 address,u8* out) {
    const u32 offset=address&0x01ffffffu;
    if(offset>=m->cpu->ram_size)return false;
    *out=m->cpu->ram[offset];
    return true;
}
static u32 script_random(u32* state) {
    *state=*state*1664525u+1013904223u;
    return *state>>8;
}
/* One field of the script. Runs at the field edge before the F admission. */
static void session_script_field(GcnNativeMachine* m) {
    GcnSessionScript* s=m->session_script;
    if(!s)return;
    for(u32 i=0;i<s->watches;i++) {
        u8 value;
        if(script_byte(m,s->watch[i],&value) && value!=s->watched[i]) {
            script_log(s,"watch %08X %02X -> %02X",s->watch[i],s->watched[i],value);
            s->watched[i]=value;
        }
    }
    while(s->pc<s->count) {
        GcnSessionScriptOp* op=&s->ops[s->pc];
        if(!s->started) {s->started=true;s->remaining=op->count;}
        bool done=true;
        switch(op->kind) {
        case SCRIPT_CONNECT:s->input.connected=op->value;break;
        case SCRIPT_HOLD:
            s->input.port[op->port]=(GcnSessionPad){op->buttons,op->pad[0],op->pad[1],op->pad[2],op->pad[3],op->pad[4],op->pad[5]};
            break;
        case SCRIPT_RELEASE:s->input.port[op->port]=session_neutral_pad;break;
        case SCRIPT_WATCH:
            if(s->watches<8) {
                s->watch[s->watches]=op->address;
                (void)script_byte(m,op->address,&s->watched[s->watches]);
                script_log(s,"watch %08X = %02X",op->address,s->watched[s->watches]);
                s->watches++;
            }
            break;
        case SCRIPT_MARK:script_log(s,"mark %s",op->text);break;
        case SCRIPT_RESIZE:
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
            if(s->hidden && gcnllr_native_gx_resize_window(op->address,op->value))
                break;
#endif
            script_log(s,"failed to resize hidden viewport");m->failed=true;return;
        case SCRIPT_PORTRAIT: {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
            if(!s->hidden_match && !getenv("GCNLLR_PREPARE_MEDIA")) {m->failed=true;return;}
            if(!s->remaining) {
                if(!gcnllr_native_gx_request_present()){m->failed=true;return;}
                s->remaining=1;
                return;
            }
            const u8* pixels=NULL;u32 width=0,height=0;
            if(!gcnllr_native_gx_take_present(&pixels,&width,&height))return;
            if(!pixels || !width || !height || width>16384 || height>16384){m->failed=true;return;}
            char filename[48];
            snprintf(filename,sizeof filename,"portrait-%u.rgb",op->value);
            FILE* f=fopen(filename,"wb");
            if(!f){m->failed=true;return;}
            /* Frame coordinates are in a 1280x960 reference viewport. Average
             * each footprint to keep small details when making menu artwork. */
            for(unsigned y=0;y<150;y++) {
                u8 row[160*3];
                unsigned top=((op->address&65535)*150+y*(op->seed&65535))*height/(960*150);
                unsigned bottom=((op->address&65535)*150+(y+1)*(op->seed&65535))*height/(960*150);
                for(unsigned x=0;x<160;x++) {
                    unsigned left=((op->address>>16)*160+x*(op->seed>>16))*width/(1280*160);
                    unsigned right=((op->address>>16)*160+(x+1)*(op->seed>>16))*width/(1280*160);
                    unsigned sums[3]={0},n=0;
                    for(unsigned j=top;j==top || j<bottom;j++)
                        for(unsigned i=left;i==left || i<right;i++,n++)
                            for(unsigned k=0;k<3;k++)sums[k]+=pixels[4*(j*width+i)+k];
                    for(unsigned k=0;k<3;k++)row[x*3+k]=(u8)(sums[k]/n);
                }
                if(fwrite(row,1,sizeof row,f)!=sizeof row){m->failed=true;break;}
            }
            if(fclose(f))m->failed=true;
#else
            m->failed=true;
#endif
            break;
        }
        case SCRIPT_QUIT:
            script_log(s,"quit");
            m->quit=true;
            s->pc=s->count;
            return;
        case SCRIPT_WAIT:
            done=s->remaining==0;
            if(!done)s->remaining--;
            break;
        case SCRIPT_UNTIL:
        case SCRIPT_MASH: {
            u8 value=0;
            const bool reached=script_byte(m,op->address,&value) && value==op->value;
            const char* name=op->kind==SCRIPT_MASH ? "mash" : "until";
            if(op->kind==SCRIPT_MASH)
                s->input.port[op->port].buttons=reached || ((s->remaining/4)&1u) ? 0 : op->buttons;
            if(reached) {script_log(s,"%s %08X == %02X",name,op->address,op->value);break;}
            if(s->remaining==0) {
                script_log(s,"%s %08X timed out (byte %02X, wanted %02X)",name,op->address,value,op->value);
                if(getenv("GCNLLR_PREPARE_MEDIA")) {m->failed=true;return;}
                if(op->kind==SCRIPT_MASH)s->input.port[op->port].buttons=0;
                break;
            }
            s->remaining--;
            done=false;
            break;
        }
        case SCRIPT_CHAOS:
            if(s->remaining==0) {
                for(u32 port=0;port<4;port++)if(op->value&(1u<<port))s->input.port[port]=session_neutral_pad;
                break;
            }
            if(s->remaining%6==0 || s->remaining==op->count) {
                u32 state=op->seed^(s->remaining*2654435761u);
                static const u16 buttons[]={0,GCN_SI_PAD_A,GCN_SI_PAD_B,GCN_SI_PAD_X,GCN_SI_PAD_Y,
                    GCN_SI_PAD_Z,GCN_SI_PAD_R,GCN_SI_PAD_L,0,GCN_SI_PAD_A,0,GCN_SI_PAD_B};
                for(u32 port=0;port<4;port++) {
                    if(!(op->value&(1u<<port)))continue;
                    const u32 r=script_random(&state);
                    GcnSessionPad* p=&s->input.port[port];
                    p->buttons=buttons[r%12u];
                    p->stick_x=(u8)(script_random(&state)&0xffu);
                    p->stick_y=(u8)(script_random(&state)&0xffu);
                    p->substick_x=(r&0x100u) ? (u8)(script_random(&state)&0xffu) : 128;
                    p->substick_y=(r&0x200u) ? (u8)(script_random(&state)&0xffu) : 128;
                    p->trigger_l=(r&0x400u) ? 200 : 0;
                    p->trigger_r=0;
                }
            }
            s->remaining--;
            done=false;
            break;
        }
        if(!done)return;
        s->pc++;
        s->started=false;
    }
}
static bool session_script_pads(const GcnNativeMachine* m,GcnSessionInput* out) {
    if(!m->session_script)return false;
    *out=m->session_script->input;
    return true;
}

/* Field-edge digest, layout GCN_SESSION_STATE_LAYOUT. Each part is a
 * GcnSessionDigestBuilder stream over an explicit list of architectural
 * guest state, serialized little-endian at its architectural width. Never a
 * host struct: padding, host pointers and bookkeeping (TLB lookup caches,
 * MMIO trace counters, cycle budgets, interrupt statistics) are excluded, so
 * the value is the same for the same guest state on every host and build
 * layout. Guest cycles are the H row's own part. Changing this list changes
 * the layout name, and a recording with another layout is refused. */
#define GCN_SESSION_STATE_LAYOUT "gcn-arch-1"
enum { SESSION_LOCKED_CACHE_SLICE = 16u*1024u };
static u64 session_cpu_digest(const GcnNativeMachine* m,u64 field) {
    const CPUState* c=m->cpu;
    GcnSessionDigestBuilder b;
    gcn_session_digest_begin(&b,0);
    gcn_session_digest_u32s(&b,c->gpr,32);
    gcn_session_digest_f64s(&b,c->fpr,32);
    gcn_session_digest_f64s(&b,c->ps1,32);
    const u32 registers[]={c->pc,c->lr,c->ctr,c->cr,c->xer,c->fpscr,c->msr,c->srr0,c->srr1,
        c->dar,c->dsisr,c->ear,c->hid2};
    gcn_session_digest_u32s(&b,registers,sizeof(registers)/sizeof(registers[0]));
    gcn_session_digest_u64(&b,c->timebase);
    gcn_session_digest_u32s(&b,c->sr,16);
    gcn_session_digest_u32s(&b,c->gqr,8);
    /* Every other SPR the guest reads through mfspr/mtspr (HIDs, BATs, WPAR,
     * DMA, performance monitors, L2CR, ...). DEC and TB live in the clock
     * registers and the timebase above. */
    gcn_session_digest_u32s(&b,m->spr,sizeof(m->spr)/sizeof(m->spr[0]));
    gcn_session_digest_u32(&b,c->reserve_addr);
    gcn_session_digest_bools(&b,&c->reserve_valid,1);
    gcn_session_digest_u32s(&b,c->locked_cache_tag,sizeof(c->locked_cache_tag)/sizeof(c->locked_cache_tag[0]));
    gcn_session_digest_bools(&b,c->locked_cache_valid,sizeof(c->locked_cache_valid)/sizeof(c->locked_cache_valid[0]));
    /* Locked-cache data: one rotating 16 KiB slice per field, like MEM1. */
    const u32 slices=(u32)(sizeof(m->locked_cache)/SESSION_LOCKED_CACHE_SLICE);
    const u32 slice=(u32)(field%slices);
    gcn_session_digest_u32(&b,slice);
    gcn_session_digest_u8s(&b,m->locked_cache+(size_t)slice*SESSION_LOCKED_CACHE_SLICE,SESSION_LOCKED_CACHE_SLICE);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    /* Function-native published register banks (volatile and per-thread
     * nonvolatile), lane by lane. */
    const DrNativeCpu* n=&m->function_cpu;
    gcn_session_digest_u32s(&b,n->gpr,14);
    const u32 native_registers[]={n->cr,n->lr,n->ctr,n->xer,n->fpscr};
    gcn_session_digest_u32s(&b,native_registers,5);
    for(u32 i=0;i<14;i++)gcn_session_digest_f64s(&b,n->fpr[i].lane,2);
    gcn_session_digest_u32s(&b,n->nonvolatile_gpr,18);
    for(u32 i=0;i<18;i++)gcn_session_digest_f64s(&b,n->nonvolatile_fpr[i].lane,2);
#endif
    return gcn_session_digest_end(&b);
}
static u64 session_device_digest(const GcnNativeMachine* m) {
    GcnSessionDigestBuilder b;
    gcn_session_digest_begin(&b,0);
    /* Processor interface and interrupt lines; decrementer with its
     * prescaler phase. */
    gcn_session_digest_u32s(&b,m->pi,sizeof(m->pi)/sizeof(m->pi[0]));
    gcn_session_digest_u32(&b,dol_interrupts_pi_cause(&m->interrupts));
    gcn_session_digest_u32(&b,dol_interrupts_pi_mask(&m->interrupts));
    gcn_session_digest_u32(&b,m->clock_registers.decrementer);
    gcn_session_digest_bools(&b,&m->clock_registers.decrementer_pending,1);
    gcn_session_digest_u64(&b,m->clock_registers.remainder);
    /* VI registers and beam position. */
    gcn_session_digest_u16s(&b,m->video.reg,sizeof(m->video.reg)/sizeof(m->video.reg[0]));
    gcn_session_digest_u32(&b,m->video.half_line_count);
    /* DI registers and drive. */
    const GcnNativePeripherals* p=&m->peripherals;
    const DolDi* di=&p->di;
    const u32 drive[]={di->status,di->cover,di->command[0],di->command[1],di->command[2],di->dma_address,
        di->dma_length,di->control,di->immediate_data,di->config,p->drive_error};
    gcn_session_digest_u32s(&b,drive,sizeof(drive)/sizeof(drive[0]));
    gcn_session_digest_u8(&b,p->drive_state);
    gcn_session_digest_bools(&b,&p->streaming_enabled,1);
    gcn_session_digest_u8(&b,p->disc!=NULL);
    gcn_session_digest_u64(&b,p->disc_size);
    const GcnNativeDiscRead* r=&p->read;
    const u64 read_timing[]={r->timing.core_clock,r->timing.now_cycles,r->timing.read_buffer_start_offset,
        r->timing.read_buffer_end_offset,r->timing.read_buffer_start_time,r->timing.read_buffer_end_time,r->due};
    gcn_session_digest_u64s(&b,read_timing,sizeof(read_timing)/sizeof(read_timing[0]));
    const u32 read_request[]={r->command[0],r->command[1],r->command[2],r->address,r->length};
    gcn_session_digest_u32s(&b,read_request,sizeof(read_request)/sizeof(read_request[0]));
    gcn_session_digest_u8(&b,r->pending);
    /* SI channels, control registers, I/O buffer, interrupt line, admitted
     * pads and the beam poll schedule. */
    const GcnSi* si=&p->si;
    for(u32 i=0;i<GCN_SI_CHANNELS;i++) {
        const GcnSiChannel* ch=&si->ch[i];
        const u32 words[]={ch->out,ch->in_hi,ch->in_lo};
        const u8 bytes[]={ch->connected,ch->rdst,ch->norep,ch->mode};
        gcn_session_digest_u32s(&b,words,3);
        gcn_session_digest_u8s(&b,bytes,4);
    }
    const u32 control[]={si->poll,si->comcsr,si->sisr,si->exilk,(u32)si->irq_level,si->next_poll_halfline};
    gcn_session_digest_u32s(&b,control,sizeof(control)/sizeof(control[0]));
    gcn_session_digest_u8s(&b,si->iobuf,sizeof(si->iobuf));
    /* The in-flight TSTART transfer is guest state (si.h wire time). */
    const u64 transfer_time[]={si->now_cycles,si->xfer_start,si->xfer_turn,si->xfer_due};
    gcn_session_digest_u64s(&b,transfer_time,sizeof(transfer_time)/sizeof(transfer_time[0]));
    const u32 transfer[]={si->xfer_finish,si->xfer_tx,si->xfer_rx};
    gcn_session_digest_u32s(&b,transfer,sizeof(transfer)/sizeof(transfer[0]));
    const u8 transfer_state[]={si->xfer_stage,si->xfer_chan,si->xfer_device,si->xfer_result};
    gcn_session_digest_u8s(&b,transfer_state,sizeof(transfer_state));
    gcn_session_digest_u8s(&b,si->xfer_buf,sizeof(si->xfer_buf));
    for(u32 i=0;i<GCN_SI_CHANNELS;i++) {
        const GcnSiPadInput* in=i==0 ? &si->input : &si->other_inputs[i-1];
        const u8 pad[]={in->stick_x,in->stick_y,in->substick_x,in->substick_y,in->trigger_l,in->trigger_r};
        gcn_session_digest_u16s(&b,&in->buttons,1);
        gcn_session_digest_u8s(&b,pad,6);
    }
    return gcn_session_digest_end(&b);
}
static void session_digest(const GcnNativeMachine* m,GcnSessionDigest* d) {
    const u64 field=gcn_vi_get_field_count();
    d->cycles=m->clock.absolute_cycles;
    d->cpu=session_cpu_digest(m,field);
    d->devices=session_device_digest(m);
    d->mem1=(GcnSessionRegion){m->cpu->ram,m->cpu->ram_size};
    d->aram=m->aram_live ? (GcnSessionRegion){aram_buffer(),ARAM_SIZE} : (GcnSessionRegion){NULL,0};
}

/* Called first at every field edge, before the admissions, whether or not a
 * session runs: the view latch and scripted input must not depend on it. */
/* Recorder cost distribution: 5 us buckets to 2 ms, then one overflow bucket. */
enum {SESSION_COST_BUCKET_NS=5000,SESSION_COST_BUCKETS=401};
static u32 session_cost[SESSION_COST_BUCKETS];
static double session_cost_percentile(double fraction) {
    u64 total=0,seen=0;
    for(u32 i=0;i<SESSION_COST_BUCKETS;i++)total+=session_cost[i];
    if(!total)return 0.0;
    const u64 rank=(u64)(fraction*(double)(total-1));
    for(u32 i=0;i<SESSION_COST_BUCKETS;i++) {
        seen+=session_cost[i];
        if(seen>rank)return (i+1)*(SESSION_COST_BUCKET_NS/1000.0);
    }
    return SESSION_COST_BUCKETS*(SESSION_COST_BUCKET_NS/1000.0);
}
static bool session_render_hook(bool install);
static void session_field(GcnNativeMachine* m,double seconds) {
    const u64 field=gcn_vi_get_field_count();
    session_script_field(m);
    if(gcn_session_active()) {
        const u64 begin=gcn_frame_now();
        if(gcn_session_mode()==GCN_SESSION_RECORDING) {
            /* Host timeline: slow fields and audio underruns, never verified. */
            const u64 frequency=m->frame_cost.ticks_per_second;
            const u64 wall=m->session_last_field_ticks ? begin-m->session_last_field_ticks : 0;
            const u64 wall_ns=frequency ? wall/frequency*1000000000ull+(wall%frequency)*1000000000ull/frequency : 0;
            u64 underruns=0;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
            const u64 total=gcn_native_audio_host_stats().underrun_requests;
            underruns=total-m->session_underruns;
            m->session_underruns=total;
#endif
            if(underruns || (seconds>0.0 && wall_ns>(u64)(seconds*1.25e9)))
                gcn_session_host_field(field,wall_ns,underruns);
        }
        GcnSessionDigest digest;
        session_digest(m,&digest);
        const bool verified=gcn_session_field(field,&digest);
#ifdef GCNLLR_NATIVE_DEBUG
        if(m->review_field && (!verified || field>=m->review_field)) {
            /* Stop only on an exact, verified boundary. A short recording
             * (even a valid one) must never hand off the wrong scene.
             * Drain the renderer's choices before returning to live policy.
             * Recorded SRAM and cards stay volatile throughout live play. */
            if(!verified || field!=m->review_field || !session_render_hook(false) ||
               !gcn_session_finish_review(field)) {
                fprintf(stderr,"[review] could not restore field %u\n",m->review_field);
                m->failed=true;
                return;
            }
            gcn_session_close(field,m->clock.absolute_cycles);
            m->review_field=0;
            m->session_tick_p=false;
            gcn_native_debug_review_ready(m->debug);
        }
#endif
        if(!verified)session_stop_machine(m);
        const bool fast=gcn_session_fast_forward(field+1);
        if(fast!=m->session_fast) {
#ifdef GCNLLR_NATIVE_AUDIO_HOST
            if(!gcn_native_audio_host_set_fast_forward(fast,gcn_native_audio_output_rate(m->native_audio)))
                m->failed=true;
#endif
            m->session_fast=fast;
            if(!fast)fprintf(stderr,"[session-replay] normal pacing and audio from field %llu\n",
                (unsigned long long)(field+1));
        }
        const u64 end=gcn_frame_now();
        const u64 frequency=m->frame_cost.ticks_per_second;
        const u64 spent=frequency ? (end-begin)*1000000000ull/frequency : 0;
        m->session_ns+=spent;
        if(spent>m->session_ns_max)m->session_ns_max=spent;
        const u64 bucket=spent/SESSION_COST_BUCKET_NS;
        session_cost[bucket<SESSION_COST_BUCKETS ? bucket:SESSION_COST_BUCKETS-1]++;
        m->session_last_field_ticks=end;
    }
    /* One host view sample per field, latched for every guest-visible use. */
    GcnSessionView view;
    gcn_ui_view_sample(&view.mode,&view.width,&view.height);
    if(gcn_session_active() && !gcn_session_view(field,&view))session_stop_machine(m);
    gcn_ui_view_latch(view.mode,view.width,view.height);
}

static void session_setenv(const char* name,const char* value) {
#ifdef _WIN32
    (void)_putenv_s(name,value ? value : ""); /* "" removes the variable */
#else
    if(value)(void)setenv(name,value,1);
    else (void)unsetenv(name);
#endif
}

/* Playback renders with a new, empty renderer cache in its report directory;
 * the player's own cache and seed file are never opened. The renderer path
 * comes from the recording, so the cache only affects compile stalls. */
static bool session_render_cache(const char** cache) {
    static char directory[2048],seed[2048];
    const int made=gcn_session_render_cache(directory,sizeof directory,getenv("GCNLLR_PIPELINE_CACHE_SEED"),
        seed,sizeof seed);
    if(made<=0)return made==0;
    *cache=directory;
    session_setenv("GCNLLR_PIPELINE_CACHE_SEED",seed[0] ? seed : NULL);
    session_setenv("GCNLLR_DEVICE_CACHE_DIRECTORY",directory);
    return true;
}

/* Renderer path glue (gcnllr/native_render_path.h). The native GX service
 * calls decide and then drawn on its FIFO translation thread for every retail
 * draw that reaches pipeline selection; the field is informational. Order:
 * graphics start, then the render profile and adapter identity in the header,
 * the start set, record begin (or replay identity check), then the hook,
 * before the first guest draw. It is cleared before the session closes. */
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
#include <gcnllr/native_render_path.h>
#define SESSION_NATIVE_RENDER_PATH 1
_Static_assert(GCNLLR_RENDER_PATH_SPECIALIZED==GCN_SESSION_PATH_SPECIALIZED &&
               GCNLLR_RENDER_PATH_GENERAL==GCN_SESSION_PATH_GENERAL &&
               GCNLLR_RENDER_PATH_SKIPPED==GCN_SESSION_PATH_SKIPPED,"renderer path values");
static GcnSessionRenderDraw session_render_draw(const GcnllrRenderPathDraw* d) {
    GcnSessionRenderDraw s={0};
    s.pipeline=d->pipeline;s.refusal=d->refusal;s.host_refusal=d->host_refusal;
    s.specialized=d->specialized;s.ready=d->ready;s.choice=d->choice;
    s.requested=d->requested;s.drawn=d->drawn;
    return s;
}
static int session_render_decide(void* user,const GcnllrRenderPathDraw* draw) {
    (void)user;
    const GcnSessionRenderDraw d=session_render_draw(draw);
    return gcn_session_render_decide(&d,gcn_vi_get_field_count());
}
static void session_render_drawn(void* user,const GcnllrRenderPathDraw* draw) {
    (void)user;
    const GcnSessionRenderDraw d=session_render_draw(draw);
    gcn_session_render_drawn(&d,gcn_vi_get_field_count());
}
#else
#define SESSION_NATIVE_RENDER_PATH 0
#endif
/* After graphics start, before recording begins: the pipelines usable now,
 * when the render profile says the retail fallback may draw while a pipeline
 * compiles (render_path 1). */
static void session_render_start(bool graphics) {
#if SESSION_NATIVE_RENDER_PATH
    if(!graphics) {gcn_session_render_start(NULL,0,"no-renderer");return;}
    GcnllrNativeGxRenderProfile profile={0};
    if(!gcnllr_native_gx_render_profile(&profile)) {
        gcn_session_render_start(NULL,0,"renderer-profile-unavailable");
        return;
    }
    if(profile.render_path!=1) {
        gcn_session_render_start(NULL,0,profile.render_path==2 ? "renderer-blocking" : "renderer-ungated");
        return;
    }
    uint32_t count=gcnllr_native_gx_ready_pipelines(NULL,0);
    uint64_t* set=malloc(((size_t)count+1u)*sizeof(*set));
    if(!set) {gcn_session_render_start(NULL,0,"out-of-memory");return;}
    const uint32_t total=gcnllr_native_gx_ready_pipelines(set,count);
    gcn_session_render_start(set,total<count ? total:count,NULL);
    free(set);
#else
    gcn_session_render_start(NULL,0,graphics ? "software-renderer" : "no-renderer");
#endif
}
/* Installs (or clears) the session's renderer-path hook. The renderer first
 * completes queued FIFO work; after a clear returns, the hook is never called
 * again. A refusal (-1) stops the recording or refuses the replay. */
static bool session_render_hook(bool install) {
#if SESSION_NATIVE_RENDER_PATH
    static const GcnllrRenderPathHook hook={GCNLLR_RENDER_PATH_ABI,(uint32_t)sizeof(GcnllrRenderPathHook),
        session_render_decide,session_render_drawn,NULL};
    if(gcnllr_native_gx_set_render_path(install ? &hook : NULL)>=0)return true;
    gcn_session_render_failed(install ? "the renderer refused the session's renderer path hook"
                                      : "the renderer refused to clear the session's renderer path hook");
    return false;
#else
    (void)install;
    return true;
#endif
}

/* End of run: one end-state line (scripted runs and sessions), the recorder
 * cost summary, then the record/replay close. The caller has run the final
 * scheduler barrier and drained graphics: no draw can reach the renderer-path
 * policy while it is cleared and the writer ends. */
static void session_finish(GcnNativeMachine* m) {
    const int mode=gcn_session_mode();
    if(m->session_script || mode!=GCN_SESSION_OFF) {
        GcnSessionDigest d;
        session_digest(m,&d);
        fprintf(stderr,"[session] end field=%llu cycles=%llu cpu=%016llx devices=%016llx mem1=%016llx aram=%016llx\n",
            (unsigned long long)gcn_vi_get_field_count(),(unsigned long long)d.cycles,
            (unsigned long long)d.cpu,(unsigned long long)d.devices,
            (unsigned long long)gcn_session_hash(d.mem1.data,d.mem1.size,0),
            (unsigned long long)gcn_session_hash(d.aram.data,d.aram.size,0));
    }
    if(mode!=GCN_SESSION_OFF) {
        const GcnSessionStats stats=gcn_session_stats();
        fprintf(stderr,"[session] host cost per field: fields=%llu mean_us=%.2f p50_us<=%.0f p99_us<=%.0f max_us=%.1f "
            "(digest+slice+writer hand-off)\n",
            (unsigned long long)stats.fields,stats.fields ? m->session_ns/1000.0/(double)stats.fields : 0.0,
            session_cost_percentile(0.50),session_cost_percentile(0.99),m->session_ns_max/1000.0);
    }
    /* Cleared before close: after it returns no decide/drawn runs. */
    if(mode!=GCN_SESSION_OFF)(void)session_render_hook(false);
    gcn_session_close(gcn_vi_get_field_count(),m->clock.absolute_cycles);
    session_script_close(m->session_script);
    m->session_script=NULL;
}

/* Playback of title-tick admissions installs the same PADRead observation
 * the recording used. Netplay recordings admit P through netplay_pads. */
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
extern const u32 dr_native_dol_observed_entry;
#else
static void session_title_tick_entry(void* user) {session_title_tick(user);}
#endif
static bool session_replay_ticks(GcnNativeMachine* m,bool netplay) {
    const char* tick=gcn_session_header("TICK");
    const char* p=tick ? strstr(tick,"P 0x") : NULL;
    if(!p || netplay)return true;
    const u32 address=(u32)strtoul(p+2,NULL,16);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    if(address && address==dr_native_dol_observed_entry) {
        m->session_tick_p=true;
        return true;
    }
#else
    if(address && gcn_native_module_watch_entry(m->module,address,session_title_tick_entry,m))return true;
#endif
    char why[160];
    snprintf(why,sizeof why,"TICK: the recording admits input at title entry %08X, which this build does not observe",
        address);
    gcn_session_refuse(why);
    return false;
}

/* ── Session header (main) ─────────────────────────────────────────────── */
typedef struct GcnSessionArgs {
    const char* record;
    const char* replay;
    GcnSessionOptions options;
    char build[96],rom[64],bios[80],tick[48],netplay[160],efb[24],aspect[48],gpu[256],host[16],view[224],
        rprofile[192];
} GcnSessionArgs;
/* Lines session_header fills; GPU and RPROFILE follow after graphics start. */
enum { GCN_SESSION_HEADER_LINES = 12, GCN_SESSION_RENDER_LINES = 2 };

static const char* session_env(const char* name) {
    const char* value=getenv(name);
    return value && *value ? value : "-";
}
/* Header lines both directions compare. GPU is filled after graphics start. */
static size_t session_header(GcnSessionArgs* a,const char* module_path,const char* disc,
                             const char* const* netplay_args,bool netplay_blank,u32 replay_pad_read,
                             GcnSessionHeaderLine* lines) {
    size_t n=0;
    /* An identity that cannot be computed is recorded as unavailable; it
     * never matches, so strict playback refuses instead of comparing
     * placeholders. */
    if(!gcn_session_build_identity(module_path,a->build,sizeof a->build))
        snprintf(a->build,sizeof a->build,"%s",GCN_SESSION_UNAVAILABLE);
    lines[n++]=(GcnSessionHeaderLine){"BUILD",a->build,GCN_SESSION_REQUIRED,
        "different runtime build; replay with the executable and native module that recorded it"};
    snprintf(a->rom,sizeof a->rom,"none");
    if(disc && !gcn_session_disc_identity(disc,a->rom,sizeof a->rom))
        snprintf(a->rom,sizeof a->rom,"%s",GCN_SESSION_UNAVAILABLE);
    lines[n++]=(GcnSessionHeaderLine){"ROM",a->rom,GCN_SESSION_REQUIRED,
        "different disc image (game id, revision or size); the full SHA-256 is checked from disc.sha256"};
    snprintf(a->bios,sizeof a->bios,"%s",gcn_native_firmware_ipl_hash());
    lines[n++]=(GcnSessionHeaderLine){"BIOS",a->bios,GCN_SESSION_REQUIRED,"different boot provider or IPL image"};
    /* The launcher sorts enabled title IDs. Compiled hooks are covered by BUILD. */
    const char* title_mods=getenv("GCNLLR_TITLE_MODS");
    lines[n++]=(GcnSessionHeaderLine){"MODS",title_mods && *title_mods ? title_mods : "none",
        GCN_SESSION_REQUIRED,"different runtime mod plan"};
    lines[n++]=(GcnSessionHeaderLine){"RECORDS","I K V H T S E X R D",GCN_SESSION_REQUIRED,
        "different replay record layout"};
    lines[n++]=(GcnSessionHeaderLine){"STATE",GCN_SESSION_STATE_LAYOUT,GCN_SESSION_REQUIRED,
        "different field-edge state digest layout; the recorded digests cannot be compared"};
    snprintf(a->netplay,sizeof a->netplay,"none");
    if(netplay_args && netplay_args[0])
        snprintf(a->netplay,sizeof a->netplay,"ports=%s identity=%s blank-card-a=%u",netplay_args[3],
            netplay_args[6],netplay_blank ? 1u : 0u);
    lines[n++]=(GcnSessionHeaderLine){"NETPLAY",a->netplay,GCN_SESSION_REQUIRED,
        "different netplay seats, build identity or cold-start card"};
#ifdef GCNLLR_NETPLAY_FIELD_INPUT
    if(netplay_args && netplay_args[0])snprintf(a->tick,sizeof a->tick,"S F netplay");
#else
    if(netplay_args && netplay_args[0])snprintf(a->tick,sizeof a->tick,"S P netplay");
#endif
    else if(replay_pad_read)snprintf(a->tick,sizeof a->tick,"F P 0x%08X",replay_pad_read);
    else snprintf(a->tick,sizeof a->tick,"F");
    lines[n++]=(GcnSessionHeaderLine){"TICK",a->tick,GCN_SESSION_INFO,NULL};
    snprintf(a->efb,sizeof a->efb,"%s",session_env("GCNLLR_EFB_SCALE"));
    lines[n++]=(GcnSessionHeaderLine){"EFB_SCALE",a->efb,GCN_SESSION_REQUIRED,
        "different internal resolution; EFB readbacks the game observes can differ"};
    snprintf(a->aspect,sizeof a->aspect,"%s",session_env("GCNLLR_DISPLAY_PIXEL_ASPECT"));
    lines[n++]=(GcnSessionHeaderLine){"PIXEL_ASPECT_ADDRESS",a->aspect,GCN_SESSION_REQUIRED,
        "different title display pixel-aspect binding (guest RAM target)"};
    snprintf(a->view,sizeof a->view,"fill-window=%s display-aspect=%s interpolation=%s keyboard-mouse=%s",
        session_env("GCNLLR_DISPLAY_FILL_WINDOW"),session_env("GCNLLR_DISPLAY_ASPECT"),
        session_env("GCNLLR_FRAME_INTERPOLATION"),session_env("GCNLLR_KEYBOARD_MOUSE"));
    lines[n++]=(GcnSessionHeaderLine){"DISPLAY",a->view,GCN_SESSION_INFO,NULL};
#ifdef _WIN32
    snprintf(a->host,sizeof a->host,"windows");
#elif defined(__APPLE__)
    snprintf(a->host,sizeof a->host,"macos");
#else
    snprintf(a->host,sizeof a->host,"posix");
#endif
    lines[n++]=(GcnSessionHeaderLine){"HOST",a->host,GCN_SESSION_INFO,NULL};
    return n;
}
static GcnSessionHeaderLine session_gpu(GcnSessionArgs* a) {
    snprintf(a->gpu,sizeof a->gpu,"%s",GCN_SESSION_UNAVAILABLE);
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    extern int gcnllr_native_gx_adapter_identity(char*,uint32_t);
    if(!gcnllr_native_gx_adapter_identity(a->gpu,(uint32_t)sizeof a->gpu))
        snprintf(a->gpu,sizeof a->gpu,"%s",GCN_SESSION_UNAVAILABLE);
#else
    snprintf(a->gpu,sizeof a->gpu,"software");
#endif
    return (GcnSessionHeaderLine){"GPU",a->gpu,GCN_SESSION_WARNING,
        "different GPU or driver; GPU-produced bytes the game reads may differ"};
}
/* The host render profile: which draws the general path can draw (a host
 * capability refusal), the sample count in every pipeline identity, and what
 * GPU copies produce. Strict playback refuses another; inputs-only warns.
 * Vendor and device are the GPU line's (a warning). */
static GcnSessionHeaderLine session_render_profile(GcnSessionArgs* a,bool graphics) {
#if SESSION_NATIVE_RENDER_PATH
    GcnllrNativeGxRenderProfile p={0};
    if(!graphics)snprintf(a->rprofile,sizeof a->rprofile,"no-renderer");
    else if(!gcnllr_native_gx_render_profile(&p))snprintf(a->rprofile,sizeof a->rprofile,"%s",GCN_SESSION_UNAVAILABLE);
    else snprintf(a->rprofile,sizeof a->rprofile,
        "caps=%x msaa=%u scale=%u anisotropy=%u depth=%u ubershader=%u path=%u backend=%u",
        p.capabilities,p.msaa_samples,p.internal_scale,p.texture_anisotropy,p.depth_format,p.ubershader,
        p.render_path,p.backend);
#else
    snprintf(a->rprofile,sizeof a->rprofile,"%s",graphics ? "software" : "no-renderer");
#endif
    return (GcnSessionHeaderLine){"RPROFILE",a->rprofile,GCN_SESSION_REQUIRED,
        "different host render profile; which draws the general path can draw, and what GPU copies produce, can differ"};
}
