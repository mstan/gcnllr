/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_LINK_EVENTS_H
#define GCNLLR_LINK_EVENTS_H
/* Writer and exit dump for the always-on Joy Bus link record; the layout and
 * retention contract are in gcnllr/recompcore_link_events.h. Single writer
 * (the machine thread); readers run on the same thread. */
#include "gcnllr/recompcore_link_events.h"
#include <stdio.h>
#include <string.h>

static const char* const gcn_link_reason_names[]={"ok","no_buffer","not_joy_mode","serial_device",
    "size","unknown_command","boot_phase","boot_length","boot_capacity","boot_download","boot_crc","other"};
enum { GCN_LINK_REASON_NAMES=sizeof(gcn_link_reason_names)/sizeof(*gcn_link_reason_names) };
static const char* const gcn_link_kind_names[GCN_LINK_EVENT_KIND_COUNT]={"transfer","run",
    "norep_latch","norep_read","norep_clear"};
static inline const char* gcn_link_reason_name(unsigned reason) {
    return reason<GCN_LINK_REASON_NAMES ? gcn_link_reason_names[reason] : "unknown";
}

static inline void gcn_link_push(GcnLinkPort* p,GcnLinkEvent event) {
    event.sequence=++p->written;
    p->events[(event.sequence-1)%GCN_LINK_EVENT_CAPACITY]=event;
}
static inline void gcn_link_close_run(GcnLinkPort* p) {
    if(!p->run_open)return;
    gcn_link_push(p,p->run);
    p->run_open=false;
}
static inline unsigned gcn_link_command_slot(uint8_t command) {
    return command==0x00 ? 0u : command==0xFF ? 1u : command==0x14 ? 2u : command==0x15 ? 3u : 4u;
}
static inline void gcn_link_run_add(GcnLinkPort* p,const GcnLinkEvent* e) {
    if(p->run_open && e->field-p->run.field>=GCN_LINK_RUN_FIELDS)gcn_link_close_run(p);
    if(!p->run_open) {
        p->run=*e;
        p->run.kind=GCN_LINK_EVENT_RUN;p->run.kept=0;
        p->run.run_count=0;p->run.run_max_gap=0;
        memset(p->run.run_commands,0,sizeof(p->run.run_commands));
        p->run_open=true;
    }
    ++p->run.run_count;
    p->run.run_last_field=e->field;p->run.run_last_cycle=e->guest_cycle;
    if(e->gap_cycles>p->run.run_max_gap)p->run.run_max_gap=e->gap_cycles;
    ++p->run.run_commands[gcn_link_command_slot(e->command)];
    /* The run's own register/PC fields describe its latest transaction. */
    p->run.phase_after=e->phase_after;p->run.rcnt_after=e->rcnt_after;
    p->run.joycnt_after=e->joycnt_after;p->run.joystat_after=e->joystat_after;
    p->run.pc=e->pc;p->run.halted=e->halted;p->run.gba_cycle=e->gba_cycle;
}
/* Quiet successes leave the detailed window oldest first, into a run. */
static inline void gcn_link_quiet(GcnLinkPort* p,const GcnLinkEvent* e) {
    if(p->recent_count==GCN_LINK_RECENT) {
        const uint32_t oldest=(p->recent_next+GCN_LINK_RECENT-p->recent_count)%GCN_LINK_RECENT;
        gcn_link_run_add(p,&p->recent[oldest]);
        --p->recent_count;
    }
    p->recent[p->recent_next]=*e;
    p->recent_next=(p->recent_next+1)%GCN_LINK_RECENT;
    ++p->recent_count;
}
/* Before a transition: everything quiet so far stays aggregated. */
static inline void gcn_link_settle(GcnLinkPort* p) {
    while(p->recent_count) {
        const uint32_t oldest=(p->recent_next+GCN_LINK_RECENT-p->recent_count)%GCN_LINK_RECENT;
        gcn_link_run_add(p,&p->recent[oldest]);
        --p->recent_count;
    }
    gcn_link_close_run(p);
}
/* Before a failure: older successes as a run, then the last few in full. */
static inline void gcn_link_context(GcnLinkPort* p) {
    gcn_link_close_run(p);
    while(p->recent_count) {
        const uint32_t oldest=(p->recent_next+GCN_LINK_RECENT-p->recent_count)%GCN_LINK_RECENT;
        GcnLinkEvent e=p->recent[oldest];
        e.kept|=GCN_LINK_KEPT_CONTEXT;
        gcn_link_push(p,e);
        --p->recent_count;
    }
}
static inline GcnLinkEpisode* gcn_link_episode(GcnLinkPort* p) {
    return p->episode_count ? &p->episodes[(p->episode_count-1)%GCN_LINK_EPISODE_CAPACITY] : NULL;
}

/* One completed transaction. `e` carries everything but sequence/gap/kept. */
static inline void gcn_link_transfer(GcnLinkEvents* events,unsigned port,GcnLinkEvent e) {
    if(!events || port>=GCN_LINK_PORTS)return;
    GcnLinkPort* p=&events->port[port];
    e.kind=GCN_LINK_EVENT_TRANSFER;e.port=(uint8_t)port;e.kept=0;
    e.gap_cycles=p->have_last && e.guest_cycle>=p->last_cycle ? e.guest_cycle-p->last_cycle : 0;
    const bool first=!p->have_last;
    const bool joy_before=((e.rcnt_before>>14)&3u)==3u,joy_last=((p->last_rcnt>>14)&3u)==3u;
    const bool joy_after=((e.rcnt_after>>14)&3u)==3u;
    const bool transition=!first && (e.phase_before!=p->last_phase || e.phase_after!=e.phase_before ||
        joy_before!=joy_last || joy_after!=joy_before);
    p->have_last=true;p->last_cycle=e.guest_cycle;p->last_phase=e.phase_after;p->last_rcnt=e.rcnt_after;
    ++p->transfers;
    GcnLinkEpisode* episode=gcn_link_episode(p);
    if(!e.result) {
        ++p->failures;
        ++p->failure_reasons[e.reason<GCN_LINK_REASON_SLOTS ? e.reason : GCN_LINK_REASON_SLOTS-1];
        if(++p->consecutive_failures>p->longest_failure_run)p->longest_failure_run=p->consecutive_failures;
        gcn_link_context(p);
        e.kept=GCN_LINK_KEPT_FAILURE|(first?GCN_LINK_KEPT_FIRST:0)|(transition?GCN_LINK_KEPT_TRANSITION:0);
        gcn_link_push(p,e);
        if(!episode || !episode->open) {
            episode=&p->episodes[p->episode_count++%GCN_LINK_EPISODE_CAPACITY];
            memset(episode,0,sizeof(*episode));
            episode->open=1;episode->first_sequence=p->written;
            episode->first_field=e.field;episode->first_cycle=e.guest_cycle;
            episode->first_reason=e.reason;episode->first_command=e.command;episode->phase=e.phase_before;
        }
        ++episode->failures;episode->last_field=e.field;episode->last_cycle=e.guest_cycle;
        episode->reasons|=1u<<(e.reason&31u);
        return;
    }
    const bool recovery=p->consecutive_failures!=0;
    p->consecutive_failures=0;
    if(recovery && episode && episode->open) {
        episode->open=0;episode->end_field=e.field;episode->end_cycle=e.guest_cycle;
    }
    if(first || transition || recovery) {
        gcn_link_settle(p);
        e.kept=(first?GCN_LINK_KEPT_FIRST:0)|(transition?GCN_LINK_KEPT_TRANSITION:0)|
            (recovery?GCN_LINK_KEPT_RECOVERY:0);
        gcn_link_push(p,e);
        return;
    }
    gcn_link_quiet(p,&e);
}

/* SI NOREP latch transitions and the guest's observation of them. */
static inline void gcn_link_norep(GcnLinkEvents* events,unsigned port,GcnLinkEventKind kind,
                                  uint64_t field,uint64_t guest_cycle) {
    if(!events || port>=GCN_LINK_PORTS)return;
    GcnLinkPort* p=&events->port[port];
    GcnLinkEpisode* episode=gcn_link_episode(p);
    if(kind==GCN_LINK_EVENT_NOREP_LATCH) {
        ++p->norep_latches;p->norep_latched=true;p->norep_read_logged=false;
    } else if(kind==GCN_LINK_EVENT_NOREP_READ) {
        ++p->norep_reads;
        if(episode && episode->open)++episode->norep_reads;
        if(p->norep_read_logged)return;   /* counted; one detailed record per latch */
        p->norep_read_logged=true;
    } else if(kind==GCN_LINK_EVENT_NOREP_CLEAR) {
        ++p->norep_clears;p->norep_latched=false;
        if(episode && episode->open)++episode->norep_clears;
    } else return;
    gcn_link_settle(p);
    GcnLinkEvent e;
    memset(&e,0,sizeof(e));
    e.kind=(uint32_t)kind;e.port=(uint8_t)port;e.field=field;e.guest_cycle=guest_cycle;
    gcn_link_push(p,e);
}

static inline void gcn_link_event_json(FILE* file,const GcnLinkEvent* e,bool comma) {
    fprintf(file,"%s{\"sequence\":%llu,\"kind\":\"%s\",\"field\":%llu,\"guest_cycle\":%llu",comma?",":"",
        (unsigned long long)e->sequence,e->kind<GCN_LINK_EVENT_KIND_COUNT?gcn_link_kind_names[e->kind]:"unknown",
        (unsigned long long)e->field,(unsigned long long)e->guest_cycle);
    if(e->kind==GCN_LINK_EVENT_TRANSFER || e->kind==GCN_LINK_EVENT_RUN) {
        fprintf(file,",\"gba_cycle\":%llu,\"gap_cycles\":%llu,\"command\":%u,\"tx\":%u,\"rx\":%u,"
            "\"phase_before\":%u,\"phase_after\":%u,\"rcnt_before\":%u,\"rcnt_after\":%u,"
            "\"joycnt_before\":%u,\"joycnt_after\":%u,\"joystat_before\":%u,\"joystat_after\":%u,"
            "\"ie\":%u,\"if\":%u,\"gba_pc\":%u,\"gba_cpsr\":%u,\"gba_halted\":%u",
            (unsigned long long)e->gba_cycle,(unsigned long long)e->gap_cycles,e->command,e->tx,e->rx,
            e->phase_before,e->phase_after,e->rcnt_before,e->rcnt_after,e->joycnt_before,e->joycnt_after,
            e->joystat_before,e->joystat_after,e->ie,e->if_reg,e->pc,e->cpsr,e->halted);
    }
    if(e->kind==GCN_LINK_EVENT_TRANSFER) {
        fprintf(file,",\"result\":%u,\"reason\":\"%s\",\"kept\":%u,\"out\":[%u,%u,%u,%u,%u],\"in\":[%u,%u,%u,%u,%u]",
            e->result,gcn_link_reason_name(e->reason),e->kept,e->out[0],e->out[1],e->out[2],e->out[3],e->out[4],
            e->in[0],e->in[1],e->in[2],e->in[3],e->in[4]);
    } else if(e->kind==GCN_LINK_EVENT_RUN) {
        fprintf(file,",\"run_count\":%llu,\"run_last_field\":%llu,\"run_last_cycle\":%llu,\"run_max_gap\":%llu,"
            "\"run_commands\":{\"00\":%llu,\"ff\":%llu,\"14\":%llu,\"15\":%llu,\"other\":%llu}",
            (unsigned long long)e->run_count,(unsigned long long)e->run_last_field,
            (unsigned long long)e->run_last_cycle,(unsigned long long)e->run_max_gap,
            (unsigned long long)e->run_commands[0],(unsigned long long)e->run_commands[1],
            (unsigned long long)e->run_commands[2],(unsigned long long)e->run_commands[3],
            (unsigned long long)e->run_commands[4]);
    }
    fputc('}',file);
}

static inline int gcn_link_dump(FILE* file,const GcnLinkEvents* events) {
    if(!file || !events)return 0;
    fprintf(file,"{\"version\":1,\"capacity\":%d,\"recent\":%d,\"run_fields\":%d,\"ports\":%u,"
        "\"outside_device\":%llu,\"definitions\":{\"episode\":\"consecutive failed transfers on one port, "
        "ended by the next success; one failure then success is a missed response\","
        "\"kept\":\"1 failure, 2 context before a failure, 4 JoyBoot/RCNT transition, 8 recovery, 16 first\","
        "\"pending\":\"the open run, then the quiet successes not yet folded into it (oldest first)\"},"
        "\"port\":[",
        GCN_LINK_EVENT_CAPACITY,GCN_LINK_RECENT,GCN_LINK_RUN_FIELDS,events->ports,
        (unsigned long long)events->outside_device);
    for(unsigned port=0;port<events->ports && port<GCN_LINK_PORTS;++port) {
        const GcnLinkPort* p=&events->port[port];
        fprintf(file,"%s{\"port\":%u,\"transfers\":%llu,\"failures\":%llu,\"norep_latches\":%llu,"
            "\"norep_reads\":%llu,\"norep_clears\":%llu,\"longest_failure_run\":%llu,\"written\":%llu,"
            "\"failure_reasons\":{",port?",":"",port,(unsigned long long)p->transfers,
            (unsigned long long)p->failures,(unsigned long long)p->norep_latches,
            (unsigned long long)p->norep_reads,(unsigned long long)p->norep_clears,
            (unsigned long long)p->longest_failure_run,(unsigned long long)p->written);
        bool first=true;
        for(unsigned r=0;r<GCN_LINK_REASON_SLOTS;++r) {
            if(!p->failure_reasons[r])continue;
            fprintf(file,"%s\"%s\":%llu",first?"":",",gcn_link_reason_name(r),(unsigned long long)p->failure_reasons[r]);
            first=false;
        }
        fprintf(file,"},\"episode_count\":%llu,\"episodes\":[",(unsigned long long)p->episode_count);
        const uint64_t oldest_episode=p->episode_count>GCN_LINK_EPISODE_CAPACITY ?
            p->episode_count-GCN_LINK_EPISODE_CAPACITY : 0;
        for(uint64_t i=oldest_episode;i<p->episode_count;++i) {
            const GcnLinkEpisode* ep=&p->episodes[i%GCN_LINK_EPISODE_CAPACITY];
            fprintf(file,"%s{\"first_sequence\":%llu,\"first_field\":%llu,\"first_cycle\":%llu,\"last_field\":%llu,"
                "\"last_cycle\":%llu,\"end_field\":%llu,\"end_cycle\":%llu,\"failures\":%llu,\"norep_reads\":%llu,"
                "\"norep_clears\":%llu,\"reasons\":%u,\"first_reason\":\"%s\",\"first_command\":%u,\"phase\":%u,\"open\":%u}",
                i==oldest_episode?"":",",(unsigned long long)ep->first_sequence,(unsigned long long)ep->first_field,
                (unsigned long long)ep->first_cycle,(unsigned long long)ep->last_field,(unsigned long long)ep->last_cycle,
                (unsigned long long)ep->end_field,(unsigned long long)ep->end_cycle,(unsigned long long)ep->failures,
                (unsigned long long)ep->norep_reads,(unsigned long long)ep->norep_clears,ep->reasons,
                gcn_link_reason_name(ep->first_reason),ep->first_command,ep->phase,ep->open);
        }
        const uint64_t oldest=p->written>GCN_LINK_EVENT_CAPACITY ? p->written-GCN_LINK_EVENT_CAPACITY+1 : 1;
        fprintf(file,"],\"first_available\":%llu,\"events\":[",(unsigned long long)(p->written?oldest:0));
        for(uint64_t s=oldest;p->written && s<=p->written;++s)
            gcn_link_event_json(file,&p->events[(s-1)%GCN_LINK_EVENT_CAPACITY],s!=oldest);
        fputs("],\"pending\":[",file);
        bool comma=false;
        if(p->run_open) {gcn_link_event_json(file,&p->run,false);comma=true;}
        for(uint32_t i=0;i<p->recent_count;++i) {
            const uint32_t at=(p->recent_next+GCN_LINK_RECENT-p->recent_count+i)%GCN_LINK_RECENT;
            gcn_link_event_json(file,&p->recent[at],comma);comma=true;
        }
        fputs("]}",file);
    }
    fputs("]}\n",file);
    return !ferror(file);
}
#endif
