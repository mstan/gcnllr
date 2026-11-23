/* SPDX-License-Identifier: GPL-3.0-or-later
 * Fixed native storage selection adapted from BlueWake's
 * cmake/composite/module_cpu_contract.h. No direct-title initialization. */
#include "gcnllr/native_module.h"
#include "gcnllr/native_rel.h"
#include "gcnllr/native_rel_view.h"
#include "StaticRecompABI.h"
#include "direct_skip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifndef GCNLLR_REL_NATIVE_VIEW
#define GCNLLR_REL_NATIVE_VIEW 0
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
typedef HMODULE Library;
static Library library_open(const char* path) {
    return LoadLibraryExA(path,NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
}
static void* symbol(Library l,const char* name) {return (void*)GetProcAddress(l,name);}
static void library_close(Library l) {FreeLibrary(l);}
#else
#include <dlfcn.h>
typedef void* Library;
static Library library_open(const char* path) {return dlopen(path,RTLD_NOW|RTLD_LOCAL);}
static void* symbol(Library l,const char* name) {return dlsym(l,name);}
static void library_close(Library l) {dlclose(l);}
#endif
enum { MODULE_FIXED_STORAGE_ABI=5, MEM1_CAPACITY=0x02000000, MEM1_PHYSICAL_SIZE=0x01800000 };
typedef bool (*CanSkip)(void*,const CPUState*,u32);
struct GcnNativeModule {
    Library library;
    const StaticRecompModuleDesc* descriptor;
    CPUState* cpu;
    u8* mem1;
    u8* chunk_states;
    u8 watched_pages[MEM1_CAPACITY/4096];
    void (*set_edge)(GcnNativeModuleBoundary,void*);
    GcnNativeModuleBoundary boundary;
    void* boundary_user;
    void (*entry_observer)(void*);
    void* entry_user;
    GcnNativeModuleStats stats;
    bool initialized;
    const GcnFirmwareModuleApi* firmware;
    bool firmware_active;
    GcnNativeRel* rel;
    void (*set_rel_resolver)(GcnNativeRelResolver,void*);
    void (*set_rel_view)(const GcnNativeRelView*,bool);
    void (*report_rel_view)(void);
    int (*set_direct)(bool,const bool*,const bool*,const u32*,const u32*,CanSkip,void*);
    int (*set_direct_v3)(bool,const bool*,const bool*,const u32*,const u32*,CanSkip,void*,const BwHostSkipFast*,bool);
    int (*set_edge_filter)(bool);
    BwHostSkipFast skip_fast;
    void (*set_gather_word)(void (*)(u64,u8));
    void (*set_gather_bytes)(void (*)(const u8*,u32));
    u8* (*set_memory)(GcnNativeMemoryPrepare,void*);
    int (*set_sdk[5])(bool,CanSkip,void*);
    void (*report_sdk[5])(void);
    const bool* failed;
    bool main_verified;
    u32 sdk_used;
};
static int chunk(const GcnNativeModule* m,u32 address) {
    u32 lo=0,hi=m->descriptor->num_chunk_ranges;
    while(lo<hi) {
        const u32 mid=lo+(hi-lo)/2;
        const StaticRecompRange* r=m->descriptor->chunk_ranges+mid;
        if(address<r->start)hi=mid;
        else if(address>=r->end)lo=mid+1;
        else return (int)mid;
    }
    return -1;
}
static bool verified(GcnNativeModule* m,u32 address) {
    if(address&3)return false;
    const int index=chunk(m,address);
    if(index<0) {u32 canonical,bias;return m->rel && gcn_native_rel_resolve(m->rel,m->cpu,address,&canonical,&bias);}
    u8* state=m->chunk_states+index;
    if(*state)return *state==1;
    const StaticRecompRange* r=m->descriptor->chunk_ranges+index;
    const u32 size=r->end-r->start;
    const u32 offset=r->start&0x1FFFFFFFu;
    if(offset<MEM1_CAPACITY && size<=MEM1_CAPACITY-offset)
        for(u32 page=offset/4096;page<=(offset+size-1)/4096;page++)m->watched_pages[page]=1;
    const u8* p=get_ram_ptr(m->cpu,r->start,size,NULL);
    if(p && !gcn_native_memory_prepare_pointer(m->cpu->ram,m->cpu->ram_size,p,size,false))return false;
    m->stats.verifications++;
    u64 hash=0xCBF29CE484222325ull;
    if(p)for(u32 i=0;i<size;i++)hash=(hash^p[i])*0x100000001B3ull;
    *state=p && hash==m->descriptor->chunk_hashes[index] ? 1:2;
    if(*state==2) {
        m->stats.rejections++;
        fprintf(stderr,"[system-module] code-rejected start=%08X size=%u\n",r->start,size);
    }
    return *state==1;
}
static bool edge(void* user,CPUState* cpu,u32 address) {
    GcnNativeModule* m=user;
    if(!verified(m,address))return true;
    if(m->skip_fast.single[0] && (address==m->skip_fast.single[0] || address==m->skip_fast.single[1]))return true;
    return m->boundary && m->boundary(m->boundary_user,cpu,address);
}
static bool can_skip(void* user,const CPUState* cpu,u32 address) {
    GcnNativeModule* m=user;
    if(m->skip_fast.single[0] && (address==m->skip_fast.single[0] || address==m->skip_fast.single[1]))return false;
    if(cpu!=m->cpu || !verified(m,address) || (m->boundary && m->boundary(m->boundary_user,m->cpu,address)))return false;
    m->stats.boundary_skips++;return true;
}
static bool verify_main(GcnNativeModule* m) {
    if(!m->main_verified) {
        bool found=false;
        u32 first=0,end=0,best_first=0,best_end=0;
        for(u32 i=0;i<m->descriptor->num_chunk_ranges;i++) {
            const StaticRecompRange* r=m->descriptor->chunk_ranges+i;
            if(r->start<0x80000000u || r->end>0x81800000u)continue;
            found=true;if(!verified(m,r->start))return false;
            if(r->start!=end)first=r->start;
            end=r->end;
            if(end-first>best_end-best_first){best_first=first;best_end=end;}
        }
        if(!found)return false;
        m->main_verified=true;
        /* The donor v3 protocol can express two excluded intervals. Admit
         * only the longest contiguous interval of fully verified main code;
         * live RELs and all other addresses retain the resolving callback. */
        m->skip_fast.range_first[0]=0;m->skip_fast.range_span[0]=best_first-1;
        m->skip_fast.range_first[1]=best_end;m->skip_fast.range_span[1]=UINT32_MAX-best_end;
    }
    m->skip_fast.simple=m->stats.inline_boundary;
    return true;
}
static bool sdk_ready(void* user,const CPUState* cpu,u32 address) {
    GcnNativeModule* m=user;
    m->stats.sdk_queries++;
    if(cpu!=m->cpu || (m->failed && *m->failed) || cpu->exception ||
       (m->boundary && m->boundary(m->boundary_user,m->cpu,address)))return false;
    const u32 first=m->skip_fast.range_span[0]+1,end=m->skip_fast.range_first[1];
    if(!m->main_verified || address<first || address>=end) {
        if(!verified(m,address) || !verify_main(m))return false;
    }
    m->stats.boundary_skips++;
    m->stats.sdk_ready++;return true;
}
static bool title_ready(void* user,const CPUState* view,u32 address) {
    GcnNativeModule* m=user;
    /* Some donor kernels preflight an internal call using a read-only CPU
     * view. Observation/interrupt state always comes from the real machine;
     * the view must refer to that same MEM1 and callback owner. */
    if(!view || view->ram!=m->cpu->ram || view->ram_size!=m->cpu->ram_size ||
       view->external_user_data!=m->cpu->external_user_data)return false;
    if(view!=m->cpu && !m->stats.inline_boundary)return false;
    return sdk_ready(m,m->cpu,address);
}
static bool firmware_valid(const GcnFirmwareModuleApi* a,const char* hash) {
    if(!a || a->abi!=GCN_FIRMWARE_MODULE_ABI || a->size!=sizeof(*a) ||
       a->cpu_abi!=GXRUNTIME_CPU_ABI_VERSION || a->cpu_size!=sizeof(CPUState) ||
       !a->ipl_sha256 || strlen(a->ipl_sha256)!=64 || (hash && strcmp(hash,a->ipl_sha256)) ||
       a->physical_mem1_bytes!=0x1800000u || !a->range_count || a->range_count>1000000u ||
       !a->ranges || !a->dispatch || !a->bind_context || !a->calls || !a->turns)return false;
    u64 end=0;
    for(u32 i=0;i<a->range_count;i++) {
        const GcnFirmwareModuleRange* r=a->ranges+i;
        if((r->first&3u) || !r->size || (r->size&3u) || r->first<end ||
           (u64)r->first+r->size>0x100000000ull)return false;
        end=(u64)r->first+r->size;
    }
    return true;
}
static GcnNativeModule* module_open(const char* path,const char* game_id,const char* ipl,bool allow_firmware_only) {
    GcnNativeModule* m=calloc(1,sizeof(*m));
    if(!m)return NULL;
    const char* error="could not load native library";
    if(!path || (!game_id && !ipl) || !(m->library=library_open(path)))goto failed;
    StaticRecompGetModuleFn get=(StaticRecompGetModuleFn)symbol(m->library,STATICRECOMP_GET_MODULE_SYMBOL);
    if(!get){error="missing descriptor export";goto failed;}
    m->descriptor=get();
    const StaticRecompModuleDesc* d=m->descriptor;
    if(!d || d->abi_version!=MODULE_FIXED_STORAGE_ABI ||
       d->cpu_abi_version!=GXRUNTIME_CPU_ABI_VERSION || d->cpu_state_size!=sizeof(CPUState) ||
       !d->dispatch || d->game_id[6]) {
        error="native module ABI/storage/title identity mismatch";goto failed;
    }
    GcnGetFirmwareModuleApi get_firmware=(GcnGetFirmwareModuleApi)symbol(m->library,"gcnllr_firmware_module_v2");
    if(get_firmware) {
        m->firmware=get_firmware();
        if(!firmware_valid(m->firmware,ipl)){error="native firmware ABI/IPL/physical memory mismatch";goto failed;}
    } else if(ipl){error="BIOS-only launch requires matching native firmware extension";goto failed;}
    const bool firmware_only=allow_firmware_only && m->firmware && !d->num_chunk_ranges;
    if(game_id && !firmware_only && memcmp(d->game_id,game_id,6)) {
        error="native module title identity mismatch";goto failed;
    }
    if((!d->num_chunk_ranges && !firmware_only) || d->num_chunk_ranges>1000000 ||
       (d->num_chunk_ranges && (!d->chunk_ranges || !d->chunk_hashes)) ||
       (firmware_only && (d->num_code_ranges || d->num_rel_modules))) {
        error="missing native chunk identities";goto failed;
    }
    u64 last=0;
    for(u32 i=0;i<d->num_chunk_ranges;i++) {
        const StaticRecompRange* r=d->chunk_ranges+i;
        if((r->start&3) || (r->end&3) || r->start<last || r->end<=r->start || r->end-r->start>MEM1_CAPACITY) {
            error="invalid native chunk ranges";goto failed;
        }
        last=r->end;
    }
    if(d->num_chunk_ranges) {
        m->chunk_states=calloc(d->num_chunk_ranges,1);
        if(!m->chunk_states){error="native code identity allocation failed";goto failed;}
    }
    typedef void (*SetEdge)(GcnNativeModuleBoundary,void*);
    SetEdge set_edge=(SetEdge)symbol(m->library,"bluewake_set_edge_service");
    if(!set_edge){error="missing native boundary service export";goto failed;}
    typedef CPUState* (*GetCpu)(void);
    typedef u8* (*GetMem1)(u32*);
    GetCpu cpu=(GetCpu)symbol(m->library,"bluewake_composite_guest_cpu");
    GetMem1 mem1=(GetMem1)symbol(m->library,"bluewake_composite_guest_mem1");
    if(!cpu || !mem1){error="required fixed CPU/MEM1 export missing";goto failed;}
    m->cpu=cpu();u32 size=0;m->mem1=mem1(&size);
    const uintptr_t cp=(uintptr_t)m->cpu,ram=(uintptr_t)m->mem1;
    if(!cp || !ram || cp%_Alignof(CPUState) || ram%16 ||
       (size!=MEM1_CAPACITY && !(firmware_only && size==MEM1_PHYSICAL_SIZE)) ||
       cp>UINTPTR_MAX-sizeof(CPUState) || ram>UINTPTR_MAX-size ||
       (ram<cp+sizeof(CPUState) && cp<ram+size)) {
        error="invalid native CPU/MEM1 storage";goto failed;
    }
    if(!cpu_init(m->cpu)){error="CPU initialization failed";goto failed;}
    m->initialized=true;
    free(m->cpu->ram);memset(m->mem1,0,size);
    m->cpu->ram=m->mem1;
    /* Retain donor backing capacity for its compiled storage layout. Devices
     * and normal native helpers observe the actual 24 MiB GameCube MEM1. */
    m->cpu->ram_size=MEM1_PHYSICAL_SIZE;
    typedef const GcnNativeRelCatalog* (*GetRelCatalog)(void);
    GetRelCatalog rel_catalog=(GetRelCatalog)symbol(m->library,"gcnllr_get_rel_catalog");
    typedef void (*SetRelResolver)(GcnNativeRelResolver,void*);
    m->set_rel_resolver=(SetRelResolver)symbol(m->library,"gcnllr_set_rel_resolver");
    if((rel_catalog!=NULL)!=(m->set_rel_resolver!=NULL)) {error="incomplete native REL ABI";goto failed;}
    if(rel_catalog) {
        m->rel=gcn_native_rel_create(m->cpu,rel_catalog());
        if(!m->rel){error="invalid native REL catalog";goto failed;}
        GcnNativeRelOperandBinder bind=(GcnNativeRelOperandBinder)
            symbol(m->library,"gcnllr_bind_rel_operands_v1");
        gcn_native_rel_set_operand_binder(m->rel,bind);
        fprintf(stderr,"[system-rel-operands] provider=%s\n",bind ? "verified native tables" : "live native word reads");
        m->set_rel_resolver(gcn_native_rel_resolve,m->rel);
        if(GCNLLR_REL_NATIVE_VIEW) {
            u32 (*view_abi)(void)=(u32(*)(void))symbol(m->library,"gcnllr_rel_view_abi_v1");
            m->set_rel_view=(void(*)(const GcnNativeRelView*,bool))symbol(m->library,"gcnllr_set_rel_view_v1");
            m->report_rel_view=(void(*)(void))symbol(m->library,"gcnllr_rel_view_report_v1");
            if(!view_abi || view_abi()!=GCN_NATIVE_REL_VIEW_ABI || !m->set_rel_view ||
               !m->report_rel_view || !gcn_native_rel_enable_view(m->rel)) {
                error="native REL view ABI/write-observation unavailable";goto failed;
            }
        }
        fprintf(stderr,"[system-rel-view] provider=%s\n",GCNLLR_REL_NATIVE_VIEW ? "observed-native-v1":"checked-host");
    }
    m->set_edge=set_edge;
    typedef int (*SetDirect)(bool,const bool*,const bool*,const u32*,const u32*,CanSkip,void*);
    typedef void (*SetWord)(void (*)(u64,u8));
    typedef void (*SetBytes)(void (*)(const u8*,u32));
    m->set_direct=(SetDirect)symbol(m->library,"bluewake_composite_direct_calls_v2");
    m->set_direct_v3=(int(*)(bool,const bool*,const bool*,const u32*,const u32*,CanSkip,void*,const BwHostSkipFast*,bool))
        symbol(m->library,"bluewake_composite_direct_calls_v3");
    m->set_edge_filter=(int(*)(bool))symbol(m->library,"gcnllr_module_edge_filter_v1");
    m->set_gather_word=(SetWord)symbol(m->library,"bluewake_composite_set_gather_pipe");
    m->set_gather_bytes=(SetBytes)symbol(m->library,"bluewake_composite_set_gather_pipe_bytes");
    m->set_memory=(u8*(*)(GcnNativeMemoryPrepare,void*))symbol(m->library,"gcnllr_module_memory_v1");
    static const char* const sdk_names[]={"math","vec","j3d","skin","game_math"};
    for(u32 i=0;i<5;i++) {
        char name[96];
        snprintf(name,sizeof(name),"bluewake_composite_native_%s_v1",sdk_names[i]);
        m->set_sdk[i]=(int(*)(bool,CanSkip,void*))symbol(m->library,name);
        snprintf(name,sizeof(name),"bluewake_native_%s_report",sdk_names[i]);
        m->report_sdk[i]=(void(*)(void))symbol(m->library,name);
    }
    set_edge(edge,m);
    fprintf(stderr,"[system-module] game=%.6s abi=%u cpu-abi=%u fixed-cpu=1 fixed-mem1=1 backing=%u physical=%u\n",
        d->game_id,d->abi_version,d->cpu_abi_version,size,m->cpu->ram_size);
    return m;
failed:
    fprintf(stderr,"[system-module] %s\n",error);gcn_native_module_close(m);return NULL;
}
GcnNativeModule* gcn_native_module_open(const char* path,const char game_id[6]) {
    return game_id?module_open(path,game_id,NULL,false):NULL;
}
GcnNativeModule* gcn_native_module_open_for_embedded_title(const char* path,const char game_id[6],const char* ipl) {
    return game_id && ipl?module_open(path,game_id,ipl,true):NULL;
}
GcnNativeModule* gcn_native_module_open_bios(const char* path,const char* ipl) {
    return ipl?module_open(path,NULL,ipl,true):NULL;
}
bool gcn_native_module_firmware_bind(GcnNativeModule* m,const char* ipl,GcnFirmwareModuleCaller caller,GcnFirmwareModuleBoundary boundary,void* user) {
    if(!m || !ipl || !firmware_valid(m->firmware,ipl))return false;
    m->firmware->bind_context(caller,boundary,user);m->firmware_active=true;return true;
}
int gcn_native_module_firmware_call(GcnNativeModule* m) {
    if(!m || !m->firmware_active)return 0;
    if(!m->cpu || m->cpu->ram!=m->mem1 || m->cpu->ram_size!=MEM1_PHYSICAL_SIZE || (m->cpu->pc&3u))return -1;
    const GcnFirmwareModuleApi* a=m->firmware;
    u32 lo=0,hi=a->range_count;
    while(lo<hi) {
        const u32 mid=lo+(hi-lo)/2;const GcnFirmwareModuleRange* r=a->ranges+mid;
        if(m->cpu->pc<r->first)hi=mid;
        else if((u64)m->cpu->pc>=(u64)r->first+r->size)lo=mid+1;
        else return a->dispatch(m->cpu)?1:-1;
    }
    return 0;
}
u64 gcn_native_module_firmware_calls(const GcnNativeModule* m) {
    return m && m->firmware_active?m->firmware->calls():0;
}
u64 gcn_native_module_firmware_turns(const GcnNativeModule* m) {
    return m && m->firmware_active?m->firmware->turns():0;
}
CPUState* gcn_native_module_cpu(GcnNativeModule* m) {return m ? m->cpu:NULL;}
const GcnFirmwareServicesApi* gcn_native_module_services(GcnNativeModule* m) {
    if(!m || !m->firmware)return NULL;
    GcnGetFirmwareServicesApi get=(GcnGetFirmwareServicesApi)symbol(m->library,"gcnllr_firmware_services_v1");
    const GcnFirmwareServicesApi* a=get?get():NULL;
    return a && a->abi==GCN_FIRMWARE_SERVICES_ABI && a->size>=sizeof(*a) &&
        a->bind && a->call && a->calls && a->failed ? a:NULL;
}
u8* gcn_native_module_memory(GcnNativeModule* m,GcnNativeMemoryPrepare prepare,void* user) {
    return m && m->set_memory ? m->set_memory(prepare,user):NULL;
}
u32 gcn_native_module_memory_mode(const GcnNativeModule* m) {
    u32 (*mode)(void)=m?(u32(*)(void))symbol(m->library,"gcnllr_module_memory_mode_v1"):NULL;
    return mode?mode():0;
}
void gcn_native_module_state_loaded(GcnNativeModule* m) {
    if(!m)return;
    gcn_native_module_invalidate(m,0x80000000u,m->cpu->ram_size);
    if(m->descriptor->on_state_loaded)m->descriptor->on_state_loaded(m->cpu);
}
void gcn_native_module_set_boundary(GcnNativeModule* m,GcnNativeModuleBoundary fn,void* user) {
    if(m){m->skip_fast.simple=0;m->stats.inline_boundary=false;m->boundary=fn;m->boundary_user=user;}
}
bool gcn_native_module_watch_entry(GcnNativeModule* m,u32 address,void (*observe)(void*),void* user) {
    if(!m || address<0x80003100u || (address&3u) || chunk(m,address)<0)return false;
    m->skip_fast.single[0]=address;
    m->skip_fast.single[1]=address|0x40000000u;
    m->entry_observer=observe;
    m->entry_user=user;
    return true;
}
bool gcn_native_module_set_fast_paths(GcnNativeModule* m,const GcnNativeModuleFastConfig* config) {
    if(!m)return true;
    if(!config && m->set_edge_filter)m->set_edge_filter(false);
    /* Restore the original callback before direct_calls_v3 replaces it, then
     * bind this build's cooperating code view to the new flags/callback. */
    if(m->set_rel_view)m->set_rel_view(NULL,false);
    m->skip_fast.simple=0;
    m->failed=config?config->failed:NULL;
    m->stats.sdk_providers=0;
    for(u32 i=0;i<5;i++)if(m->set_sdk[i]) {
        const bool enable=config && (i==4?config->title_math:config->sdk_hle);
        if(m->set_sdk[i](enable,enable?(i==4?title_ready:sdk_ready):NULL,m))m->stats.sdk_providers|=1u<<i;
    }
    m->sdk_used|=m->stats.sdk_providers;
    if(m->set_gather_bytes)m->set_gather_bytes(NULL);
    if(m->set_gather_word)m->set_gather_word(config ? config->gather_word:NULL);
    if(m->set_gather_bytes && config && config->gather_word)m->set_gather_bytes(config->gather_bytes);
    m->stats.gather_words=m->set_gather_word && config && config->gather_word;
    m->stats.gather_bytes=m->stats.gather_words && m->set_gather_bytes && config->gather_bytes;
    if(m->set_direct_v3) {
        m->stats.direct=m->set_direct_v3(config!=NULL,config?config->failed:NULL,
            config?config->decrementer_pending:NULL,config?config->pi_cause:NULL,config?config->pi_mask:NULL,
            config?can_skip:NULL,config?m:NULL,&m->skip_fast,false)!=0;
    } else m->stats.direct=m->set_direct && m->set_direct(config!=NULL,config?config->failed:NULL,
            config?config->decrementer_pending:NULL,config?config->pi_cause:NULL,config?config->pi_mask:NULL,
            config?can_skip:NULL,config?m:NULL)!=0;
    m->stats.inline_boundary=m->stats.direct && m->set_direct_v3 && config && config->inline_boundary;
    if(m->main_verified)m->skip_fast.simple=m->stats.inline_boundary;
    if(m->set_rel_view && config)
        m->set_rel_view(gcn_native_rel_view(m->rel),m->stats.inline_boundary);
    if(config)fprintf(stderr,"[system-module-fast] direct=%u gather-word=%u gather-bytes=%u sdk-provider-mask=%u inline-boundary=%u\n",
        m->stats.direct,m->stats.gather_words,m->stats.gather_bytes,m->stats.sdk_providers,m->stats.inline_boundary);
    if(config && m->set_edge_filter) {
        if(!m->stats.direct || !m->set_edge_filter(true)) {
            fprintf(stderr,"[system-module-fast] selected indirect-edge filter could not start\n");
            return false;
        }
        fprintf(stderr,"[system-module-fast] indirect-edge-filter=1\n");
    }
    return true;
}
bool gcn_native_module_call(GcnNativeModule* m) {
    if(!m || !verified(m,m->cpu->pc))return false;
    if(m->stats.inline_boundary && m->cpu->pc>=0x80000000u && m->cpu->pc<0x81800000u && chunk(m,m->cpu->pc)>=0)
        (void)verify_main(m);
    /* Watched targets return through the chassis so the observation happens
     * on actual entry, never during a readiness or return-address check. */
    if(m->entry_observer && (m->cpu->pc==m->skip_fast.single[0] || m->cpu->pc==m->skip_fast.single[1]))
        m->entry_observer(m->entry_user);
    if(!m->descriptor->dispatch(m->cpu,m->cpu->pc))return false;
    m->stats.calls++;return true;
}
bool gcn_native_module_prepare_write(GcnNativeModule* m,u32 address,u32 size) {
    return !m || !m->rel || gcn_native_rel_prepare_write(m->rel,address,size);
}
void gcn_native_module_invalidate(GcnNativeModule* m,u32 address,u32 size) {
    if(!m || !size)return;
    gcn_native_rel_invalidate(m->rel,address,size);
    const u32 start=address&0x1FFFFFFFu;
    if(start>=MEM1_CAPACITY)return;
    u64 end=(u64)start+size;if(end>MEM1_CAPACITY)end=MEM1_CAPACITY;
    bool watched=false;
    for(u32 page=start/4096;page<=(end-1)/4096;page++)if(m->watched_pages[page]){watched=true;break;}
    if(!watched)return;
    m->skip_fast.simple=0;
    m->main_verified=false;
    for(u32 i=0;i<m->descriptor->num_chunk_ranges;i++) {
        if(!m->chunk_states[i])continue;
        const StaticRecompRange* r=m->descriptor->chunk_ranges+i;
        const u32 offset=r->start&0x1FFFFFFFu;
        if((u64)offset<(u64)start+size && (u64)start<(u64)offset+r->end-r->start)m->chunk_states[i]=0;
    }
}
GcnNativeModuleStats gcn_native_module_stats(const GcnNativeModule* m) {
    const GcnNativeModuleStats empty={0};return m ? m->stats:empty;
}
void gcn_native_module_close(GcnNativeModule* m) {
    if(!m)return;
    const char* profile = getenv("GCNLLR_NATIVE_COMPILER_PROFILE");
    if (m->initialized && profile && *profile) {
        typedef int (*WriteProfile)(const char*);
        WriteProfile write_profile = (WriteProfile)symbol(m->library,"gcnllr_native_write_profile");
        if (write_profile && write_profile(profile) != 0)
            fprintf(stderr, "[system-module] compiler profile write failed\n");
    }
    typedef u64 (*DirectEdges)(void);
    DirectEdges direct_edges=(DirectEdges)symbol(m->library,"gcnllr_firmware_direct_calls");
    if(direct_edges)fprintf(stderr,"[system-firmware-native-calls] approved-edges=%llu\n",
        (unsigned long long)direct_edges());
    if(m->firmware_active)m->firmware->bind_context(NULL,NULL,NULL);
    fprintf(stderr,"[system-sdk] readiness-queries=%llu approved=%llu provider-mask=%u\n",
        (unsigned long long)m->stats.sdk_queries,(unsigned long long)m->stats.sdk_ready,m->sdk_used);
    for(u32 i=0;i<5;i++)if(m->report_sdk[i] && (m->sdk_used&(1u<<i)))m->report_sdk[i]();
    gcn_native_module_set_fast_paths(m,NULL);
    if(m->report_rel_view)m->report_rel_view();
    if(m->set_edge)m->set_edge(NULL,NULL);
    if(m->set_rel_resolver)m->set_rel_resolver(NULL,NULL);
    if(m->rel) {
        const GcnNativeRelStats s=gcn_native_rel_stats(m->rel);
        fprintf(stderr,"[system-rel-summary] bindings=%llu verifications=%llu rejections=%llu resolutions=%llu\n",
            (unsigned long long)s.bindings,(unsigned long long)s.verifications,(unsigned long long)s.rejections,(unsigned long long)s.resolutions);
        gcn_native_rel_destroy(m->rel);
    }
    if(m->initialized){if(m->cpu->ram==m->mem1)m->cpu->ram=NULL;cpu_free(m->cpu);}
    if(m->library)library_close(m->library);
    free(m->chunk_states);
    free(m);
}
