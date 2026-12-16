/* SPDX-License-Identifier: MIT
 * Live binding/indexing adapted from src/cpu/rel_module.c. CPU ABI6 owns RAM.
 */
#include "gcnllr/native_rel.h"
#include "gcnllr/memory_access.h"
#include "gcnllr/native_rel_view.h"
#include <stdlib.h>
#include <stdio.h>
#define MAX_SECTIONS 1024u
#define MAX_MODULE_SECTIONS 64u
#define PAGE_COUNT (0x01800000u/4096u)
#define OWNER_WORDS (MAX_SECTIONS/32u)
typedef GcnNativeRelBindingView Binding;
struct GcnNativeRel {
    CPUState* cpu;
    const GcnNativeRelCatalog* catalog;
    Binding bindings[MAX_SECTIONS];
    u32 owners[PAGE_COUNT][OWNER_WORDS];
    u32 occupied[PAGE_COUNT];
    GcnNativeRelStats stats;
    GcnNativeRelOperandBinder bind_operands;
    GcnMemoryWatch* metadata_watch;
    GcnNativeRelView view;
    bool failed;
    u64 metadata_hits,metadata_checks;
    /* Initialization may pass a stack descriptor. Its section table remains
     * caller-owned, but the descriptor must live as long as this tracker. */
    GcnNativeRelCatalog owned_catalog;
};
struct GcnNativeRelCheckpoint {
    const GcnNativeRel* owner;
    Binding bindings[MAX_SECTIONS];
};
GcnNativeRelCheckpoint* gcn_native_rel_capture(GcnNativeRel* r) {
    if(!r || r->failed)return NULL;
    GcnNativeRelCheckpoint* saved=malloc(sizeof(*saved));
    if(saved){saved->owner=r;memcpy(saved->bindings,r->bindings,sizeof(saved->bindings));}
    return saved;
}
static bool range(const CPUState* c,u32 p,u32 n) {
    return p>=0x80000000u && p-0x80000000u<c->ram_size && n<=c->ram_size-(p-0x80000000u);
}
static u32 word(const CPUState* c,u32 p) {
    const u8* bytes=c->ram+(p-0x80000000u);
    if(!gcn_native_memory_prepare_pointer(c->ram,c->ram_size,bytes,4,false))return 0;
    return read_be32(bytes);
}
static unsigned bit(u32 bits) {
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctz(bits);
#else
    unsigned n=0;while(!(bits&1u)){bits>>=1;n++;}return n;
#endif
}
static void index_binding(GcnNativeRel* r,u32 i,bool add) {
    Binding* b=&r->bindings[i];if(!b->bound)return;
    const u32 first=(b->start-0x80000000u)/4096u;
    const u32 last=(b->start-0x80000000u+r->catalog->sections[i].size-1)/4096u;
    const u32 slot=i/32u,mask=1u<<(i%32u);
    for(u32 p=first;p<=last;p++) {
        if(add){r->owners[p][slot]|=mask;r->occupied[p]|=1u<<slot;}
        else {r->owners[p][slot]&=~mask;if(!r->owners[p][slot])r->occupied[p]&=~(1u<<slot);}
    }
}
static void unbind(GcnNativeRel* r,u32 i) {index_binding(r,i,false);r->bindings[i].bound=false;}
static bool linked_bytes(const GcnNativeRel* r,u32 i,const Binding* b) {
    const CPUState* c=r->cpu;
    const GcnNativeRelSection* s=&r->catalog->sections[i];
    if(!range(c,b->header,0x40) || !range(c,0x800030C8u,4))return false;
    const u32 head=word(c,0x800030C8u),prev=word(c,b->header+8);
    if(!head || word(c,b->header)!=s->module_id || word(c,b->header+16)!=b->table ||
       word(c,b->header+12)<=s->section || !range(c,b->table+s->section*8,8))return false;
    if(b->header!=head && (!range(c,prev,8) || word(c,prev+4)!=b->header))return false;
    return word(c,b->table+s->section*8)==(b->start|1u) &&
           word(c,b->table+s->section*8+4)==s->size;
}
static bool linked(GcnNativeRel* r,u32 i) {
    Binding* b=&r->bindings[i];
    const GcnMemoryWatchClock* clock=&r->view.clock;
    if(r->metadata_watch && b->metadata_valid && !*clock->disabled &&
       b->metadata_generation==(u64)*clock->generation) {
        ++r->metadata_hits;return true;
    }
    ++r->metadata_checks;b->metadata_valid=false;
    if(!linked_bytes(r,i,b))return false;
    if(r->metadata_watch) {
        /* Gather addresses before protecting anything: representation-only
         * GPU materialization can write during word()'s observation callback.
         * Epoch arming itself executes no guest/device work or writer. */
        const u32 head=word(r->cpu,0x800030C8u),prev=word(r->cpu,b->header+8);
        u64 unused=0;
        const bool ok=gcn_memory_watch_epoch(r->metadata_watch,0x30C8u,4,&unused) &&
            gcn_memory_watch_epoch(r->metadata_watch,b->header-0x80000000u,0x40,&unused) &&
            gcn_memory_watch_epoch(r->metadata_watch,b->table-0x80000000u+
                r->catalog->sections[i].section*8,8,&unused) &&
            (b->header==head || gcn_memory_watch_epoch(r->metadata_watch,prev-0x80000000u,8,&unused));
        if(ok && !*clock->disabled) {
            b->metadata_generation=(u64)*clock->generation;b->metadata_valid=true;
        }
    }
    return true;
}
static bool verify_section(GcnNativeRel* r,const GcnNativeRelSection* s,const u8* bytes) {
    r->stats.verifications++;
    if(!gcn_native_memory_prepare_pointer(r->cpu->ram,r->cpu->ram_size,
            bytes,s->size,false))return false;
    for(u32 j=0;j<s->size/4;j++)
        if((read_be32(bytes+j*4u)^s->words[j])&s->masks[j]) {
            r->stats.rejections++;return false;
        }
    return true;
}
static bool verify(GcnNativeRel* r,u32 i) {
    const GcnNativeRelSection* s=r->catalog->sections+i;
    Binding* b=r->bindings+i;
    const u8* code=r->cpu->ram+(b->start-0x80000000u);
    if(!verify_section(r,s,code))return false;
    if(r->bind_operands && !r->bind_operands(s->module_id,s->section,code,s->size)) {
        r->stats.rejections++;return false;
    }
    b->dirty=false;return true;
}
static int find(GcnNativeRel* r,u32 address) {
    CPUState* c=r->cpu;u32 header=word(c,0x800030C8u);
    for(u32 visited=0;header && visited<MAX_SECTIONS;visited++) {
        if((header&3u) || !range(c,header,0x40))return -1;
        const u32 id=word(c,header),next=word(c,header+4),count=word(c,header+12);
        const u32 table=word(c,header+16),version=word(c,header+28);
        if(!count || count>MAX_MODULE_SECTIONS || version<1 || version>3 || (table&3u) || !range(c,table,count*8))return -1;
        for(u32 i=0;i<r->catalog->count;i++) {
            const GcnNativeRelSection* s=&r->catalog->sections[i];
            if(s->module_id!=id || s->section>=count)continue;
            const u32 entry=word(c,table+s->section*8),start=entry&~3u;
            if((entry&3u)!=1 || word(c,table+s->section*8+4)!=s->size || !range(c,start,s->size) ||
               address<start || address-start>=s->size)continue;
            unbind(r,i);r->bindings[i]=(Binding){.header=header,.start=start,.table=table,.bound=true,.dirty=true};
            if(!linked(r,i) || !verify(r,i)){r->bindings[i].bound=false;return -1;}
            index_binding(r,i,true);r->stats.bindings++;
            fprintf(stderr,"[system-rel] id=%u section=%u actual=%08X canonical=%08X size=%u\n",
                s->module_id,s->section,start,s->canonical,s->size);
            return (int)i;
        }
        if(next==header)return -1;
        header=next;
    }
    return -1;
}
GcnNativeRel* gcn_native_rel_create(CPUState* c,const GcnNativeRelCatalog* catalog) {
    if(!c || !c->ram || !catalog || catalog->abi!=GCN_NATIVE_REL_ABI ||
       !catalog->count || catalog->count>MAX_SECTIONS || !catalog->sections)return NULL;
    for(u32 i=0;i<catalog->count;i++) {
        const GcnNativeRelSection* s=&catalog->sections[i];
        if(!s->module_id || s->section>=MAX_MODULE_SECTIONS || !s->words || !s->masks || !s->size ||
           (s->size&3u) || (s->canonical&3u) || s->size>c->ram_size ||
           (u64)s->canonical+s->size>0x100000000ull)return NULL;
        for(u32 j=0;j<i;j++)if(s->module_id==catalog->sections[j].module_id && s->section==catalog->sections[j].section)return NULL;
    }
    GcnNativeRel* r=calloc(1,sizeof(*r));
    if(r) {
        r->cpu=c;r->owned_catalog=*catalog;r->catalog=&r->owned_catalog;
        r->view=(GcnNativeRelView){.abi=GCN_NATIVE_REL_VIEW_ABI,.page_count=PAGE_COUNT,
            .owner_words=OWNER_WORDS,.memory_size=c->ram_size,.cpu=c,.memory=c->ram,
            .catalog=r->catalog,.bindings=r->bindings,.occupied=r->occupied,
            .owners=&r->owners[0][0],.failed=&r->failed};
    }
    return r;
}
bool gcn_native_rel_enable_view(GcnNativeRel* r) {
    if(!r || r->metadata_watch || r->failed)return false;
    r->metadata_watch=gcn_memory_watch_open(r->cpu->ram,r->cpu->ram_size);
    if(!r->metadata_watch)return false;
    if(!gcn_memory_watch_clock(r->metadata_watch,&r->view.clock)) {
        if(!gcn_memory_watch_close(r->metadata_watch))abort();
        r->metadata_watch=NULL;return false;
    }
    for(u32 i=0;i<r->catalog->count;i++)r->bindings[i].metadata_valid=false;
    return true;
}
const GcnNativeRelView* gcn_native_rel_view(GcnNativeRel* r) {
    return r && r->metadata_watch ? &r->view:NULL;
}
bool gcn_native_rel_prepare_write(GcnNativeRel* r,u32 address,u32 size) {
    if(!r || r->failed)return false;
    if(!r->metadata_watch || !size)return true;
    const u32 offset=address&0x1fffffffu;
    if(offset>=r->cpu->ram_size)return true;
    if(size>r->cpu->ram_size-offset)size=r->cpu->ram_size-offset;
    if(!gcn_memory_watch_prepare_write(r->metadata_watch,offset,size)) {
        r->failed=true;return false;
    }
    return true;
}
bool gcn_native_rel_restore(GcnNativeRel* r,const GcnNativeRelCheckpoint* saved) {
    if(!r || !saved || saved->owner!=r || r->failed ||
       !gcn_native_rel_prepare_write(r,0x80000000u,r->cpu->ram_size))return false;
    memcpy(r->bindings,saved->bindings,sizeof(r->bindings));
    memset(r->owners,0,sizeof(r->owners));memset(r->occupied,0,sizeof(r->occupied));
    for(u32 i=0;i<r->catalog->count;++i) {
        r->bindings[i].metadata_valid=false;
        index_binding(r,i,true);
    }
    return true;
}
void gcn_native_rel_checkpoint_close(GcnNativeRelCheckpoint* saved){free(saved);}
bool gcn_native_rel_resolve(void* user,CPUState* c,u32 address,u32* canonical,u32* bias) {
    GcnNativeRel* r=user;if(!r || r->failed || c!=r->cpu || !canonical || !bias || (address&3u) || !range(c,address,4))return false;
    const u32 p=(address-0x80000000u)/4096u;int found=-1;
    for(u32 slots=r->occupied[p];slots && found<0;slots&=slots-1) {
        const u32 slot=bit(slots);
        for(u32 entries=r->owners[p][slot];entries;entries&=entries-1) {
            const u32 i=slot*32u+bit(entries);Binding* b=&r->bindings[i];
            if(address<b->start || address-b->start>=r->catalog->sections[i].size)continue;
            if(!linked(r,i) || (b->dirty && !verify(r,i))){unbind(r,i);break;}
            found=(int)i;break;
        }
    }
    if(found<0)found=find(r,address);
    if(found<0)return false;
    const GcnNativeRelSection* s=&r->catalog->sections[found];
    *bias=r->bindings[found].start-s->canonical;*canonical=address-*bias;
    r->stats.resolutions++;return true;
}

bool gcn_native_rel_linked(GcnNativeRel* r,u32 header,GcnNativeRelPublish publish,void* user) {
    if(!r || r->failed || !publish || (header&3u) || !range(r->cpu,header,0x40))return false;
    const CPUState* c=r->cpu;
    const u32 id=word(c,header),count=word(c,header+12),table=word(c,header+16);
    const u32 version=word(c,header+28);
    if(!id || !count || count>c->ram_size/8u || version<1 || version>3 ||
       (table&3u) || !range(c,table,count*8u))return false;

    GcnNativeRelPublication batch[MAX_MODULE_SECTIONS];
    u32 pending=0,already=0;
    for(u32 i=0;i<r->catalog->count;++i) {
        const GcnNativeRelSection* section=r->catalog->sections+i;
        const Binding* old=r->bindings+i;
        if(section->module_id!=id) {
            if(old->bound && old->header==header)return false;
            continue;
        }
        if(section->section>=count)return false;
        const u32 entry=word(c,table+section->section*8u),start=entry&~3u;
        if((entry&3u)!=1 || !range(c,start,section->size))return false;
        const Binding live={.header=header,.start=start,.table=table,.bound=true};
        if(!linked_bytes(r,i,&live))return false;
        if(old->bound) {
            if(old->header!=header || old->start!=start || old->table!=table)return false;
            if(!old->dirty) {
                ++already;
                continue;
            }
        }
        const u8* code=c->ram+(start-0x80000000u);
        if(!verify_section(r,section,code))return false;
        batch[pending++]=(GcnNativeRelPublication){section,start,code};
    }
    if(!pending)return already!=0;
    if(!publish(user,batch,pending,true))return false;
    for(u32 j=0;j<pending;++j) {
        const GcnNativeRelPublication* item=batch+j;
        const u32 i=(u32)(item->section-r->catalog->sections);
        if(r->bindings[i].bound) {
            r->bindings[i].dirty=false;
        } else {
            r->bindings[i]=(Binding){.header=header,.start=item->address,.table=table,.bound=true};
            index_binding(r,i,true);
            ++r->stats.bindings;
        }
    }
    return true;
}

bool gcn_native_rel_unlinked(GcnNativeRel* r,u32 header,GcnNativeRelPublish publish,void* user) {
    if(!r || r->failed || !publish)return false;
    GcnNativeRelPublication batch[MAX_MODULE_SECTIONS];
    u32 pending=0;
    for(u32 i=0;i<r->catalog->count;++i) {
        const Binding* binding=r->bindings+i;
        if(binding->bound && binding->header==header) {
            if(pending==MAX_MODULE_SECTIONS)return false;
            batch[pending++]=(GcnNativeRelPublication){r->catalog->sections+i,binding->start,NULL};
        }
    }
    if(!pending || !publish(user,batch,pending,false))return false;
    for(u32 j=0;j<pending;++j)unbind(r,(u32)(batch[j].section-r->catalog->sections));
    return true;
}

/* Re-verify every changed binding. A module whose live code no longer
 * verifies stays bound and dirty (gcn_native_rel_current is false) while the
 * others are republished; the result is false if any did not verify. */
bool gcn_native_rel_refresh(GcnNativeRel* r,GcnNativeRelPublish publish,void* user) {
    if(!r || r->failed || !publish)return false;
    bool verified=true;
    for(u32 i=0;i<r->catalog->count;++i) {
        const Binding* item=r->bindings+i;
        if(item->bound && item->dirty && !gcn_native_rel_linked(r,item->header,publish,user))
            verified=false;
    }
    return verified;
}

bool gcn_native_rel_current(const GcnNativeRel* r,u32 section) {
    return r && section<r->catalog->count && r->bindings[section].bound && !r->bindings[section].dirty;
}

void gcn_native_rel_set_operand_binder(GcnNativeRel* r,GcnNativeRelOperandBinder binder) {
    if(!r)return;
    r->bind_operands=binder;
    for(u32 i=0;i<r->catalog->count;i++)if(r->bindings[i].bound)r->bindings[i].dirty=true;
}
bool gcn_native_rel_invalidate_code(GcnNativeRel* r,u32 address,u32 size) {
    if(!r || !size)return false;
    /* Logical GPU/device writes can precede their eventual RAM publication.
     * They invalidate metadata permission even before a native store faults. */
    if(!gcn_native_rel_prepare_write(r,address,size))return false;
    const u32 offset=address&0x1FFFFFFFu;if(offset>=r->cpu->ram_size)return false;
    bool changed=false;
    u64 end=(u64)offset+size;if(end>r->cpu->ram_size)end=r->cpu->ram_size;
    for(u32 p=offset/4096u;p<=(end-1)/4096u;p++)
        for(u32 slots=r->occupied[p];slots;slots&=slots-1) {
            const u32 slot=bit(slots);
            for(u32 entries=r->owners[p][slot];entries;entries&=entries-1) {
                const u32 i=slot*32u+bit(entries);Binding* b=&r->bindings[i];
                if((u64)(b->start-0x80000000u)<end && (u64)offset<(u64)(b->start-0x80000000u)+r->catalog->sections[i].size){b->dirty=true;changed=true;}
            }
        }
    return changed;
}
void gcn_native_rel_invalidate(GcnNativeRel* r,u32 address,u32 size) {
    (void)gcn_native_rel_invalidate_code(r,address,size);
}
GcnNativeRelStats gcn_native_rel_stats(const GcnNativeRel* r) {const GcnNativeRelStats empty={0};return r?r->stats:empty;}
void gcn_native_rel_destroy(GcnNativeRel* r) {
    if(r && r->metadata_watch) {
        const GcnMemoryWatchStats s=gcn_memory_watch_stats(r->metadata_watch);
        fprintf(stderr,"[system-rel-metadata] hits=%llu checks=%llu faults=%llu rearms=%llu pages=%u disabled=%u\n",
            (unsigned long long)r->metadata_hits,(unsigned long long)r->metadata_checks,
            (unsigned long long)s.write_faults,(unsigned long long)s.rearms,s.watched_pages,s.disabled);
        /* Do not detach an active handler from backing memory that could not
         * be restored. This host-code-provider failure must not report success. */
        if(!gcn_memory_watch_close(r->metadata_watch))abort();
    }
    free(r);
}
