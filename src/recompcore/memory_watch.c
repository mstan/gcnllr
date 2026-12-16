/* SPDX-License-Identifier: MIT
 * Observe writes to texture/resource pages, including raw AOT stores and DMA.
 * Static MEM1 keeps its address. Unqueried pages incur no protection overhead.
 * Windows supplies the fault context/continuation; no host assembly is used.
 */
#include "gcnllr/memory_watch.h"
#if defined(_WIN32) && defined(_WIN64) && !defined(GCNLLR_PORTABLE_MEMORY_WATCH)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdlib.h>
#include <stddef.h>
typedef struct {
    volatile LONG64 epoch;
    volatile LONG watched,armed,dirty;
    DWORD original_protection;
} Page;
struct GcnMemoryWatch {
    uint8_t* memory;
    uint32_t size,page_size,page_count,watched_pages;
    volatile LONG64 clock,faults;
    uint64_t queries,rearms;
    volatile LONG disabled;
    void* handler;
    Page pages[];
};
enum { WATCH_REGIONS=2 };
static GcnMemoryWatch* volatile active[WATCH_REGIONS];
static GcnMemoryWatch* region(unsigned index) {
    return InterlockedCompareExchangePointer((void* volatile*)&active[index],NULL,NULL);
}
static bool any_region(void) {
    for(unsigned i=0;i<WATCH_REGIONS;++i)if(region(i))return true;
    return false;
}
static LONG CALLBACK write_fault(EXCEPTION_POINTERS* exception) {
    const EXCEPTION_RECORD* record=exception->ExceptionRecord;
    if(record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
       record->NumberParameters<2 || record->ExceptionInformation[0]!=1)
        return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t address=(uintptr_t)record->ExceptionInformation[1];
    GcnMemoryWatch* w=NULL;
    for(unsigned i=0;i<WATCH_REGIONS;++i) {
        GcnMemoryWatch* candidate=region(i);
        if(candidate && address>=(uintptr_t)candidate->memory &&
           address-(uintptr_t)candidate->memory<candidate->size) {w=candidate;break;}
    }
    if(!w)return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t base=(uintptr_t)w->memory;
    const uint32_t index=(uint32_t)(address-base)/w->page_size;
    Page* page=w->pages+index;
    if(!page->watched)return EXCEPTION_CONTINUE_SEARCH;
    const DWORD saved_error=GetLastError();
    const LONG64 epoch=InterlockedIncrement64(&w->clock);
    if(epoch<=0)InterlockedExchange(&w->disabled,1); /* hash on counter exhaustion */
    InterlockedExchange64(&page->epoch,epoch);
    InterlockedExchange(&page->dirty,1);
    InterlockedIncrement64(&w->faults);
    DWORD previous;
    if(!VirtualProtect(w->memory+(size_t)index*w->page_size,w->page_size,
                       page->original_protection,&previous)) {
        InterlockedExchange(&w->disabled,1);SetLastError(saved_error);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    InterlockedExchange(&page->armed,0);
    SetLastError(saved_error);
    return EXCEPTION_CONTINUE_EXECUTION;
}
bool gcn_memory_watch_available(void) {return true;}
bool gcn_memory_watch_clock(GcnMemoryWatch* w,GcnMemoryWatchClock* out) {
    _Static_assert(sizeof(LONG64)==sizeof(int64_t),"Native epoch width");
    if(!out)return false;
    *out=(GcnMemoryWatchClock){0};
    if(!w || w->disabled)return false;
    out->generation=(const volatile int64_t*)&w->clock;
    out->disabled=&w->disabled;return true;
}
GcnMemoryWatch* gcn_memory_watch_open(void* memory,uint32_t size) {
    SYSTEM_INFO system;GetSystemInfo(&system);
    const uint32_t page=system.dwPageSize;
    if(!memory || !size || size>0x02000000u || !page ||
       (uintptr_t)memory%page || size%page || (uintptr_t)memory>UINTPTR_MAX-size)return NULL;
    unsigned slot=WATCH_REGIONS;
    for(unsigned i=0;i<WATCH_REGIONS;++i) {
        GcnMemoryWatch* existing=region(i);
        if(!existing) {if(slot==WATCH_REGIONS)slot=i;continue;}
        if((uintptr_t)memory<(uintptr_t)existing->memory+existing->size &&
           (uintptr_t)existing->memory<(uintptr_t)memory+size)return NULL;
    }
    if(slot==WATCH_REGIONS)return NULL;
    const uint32_t count=size/page;
    GcnMemoryWatch* w=calloc(1,sizeof(*w)+(size_t)count*sizeof(Page));
    if(!w)return NULL;
    w->memory=memory;w->size=size;w->page_size=page;w->page_count=count;
    for(uint32_t p=0;p<count;) {
        MEMORY_BASIC_INFORMATION info;
        const uintptr_t cursor=(uintptr_t)memory+(size_t)p*page;
        if(!VirtualQuery((void*)cursor,&info,sizeof(info)) || info.State!=MEM_COMMIT ||
           (info.Protect!=PAGE_READWRITE && info.Protect!=PAGE_WRITECOPY)) {free(w);return NULL;}
        const uintptr_t end=(uintptr_t)info.BaseAddress+info.RegionSize;
        if(end<=cursor){free(w);return NULL;}
        do {w->pages[p++].original_protection=info.Protect;}
        while(p<count && (uintptr_t)memory+(size_t)p*page<end);
    }
    w->handler=AddVectoredExceptionHandler(1,write_fault);
    if(!w->handler){free(w);return NULL;}
    if(InterlockedCompareExchangePointer((void* volatile*)&active[slot],w,NULL)!=NULL) {
        RemoveVectoredExceptionHandler(w->handler);free(w);return NULL;
    }
    return w;
}
static bool restore(GcnMemoryWatch* w) {
    bool result=true;
    for(uint32_t i=0;i<w->page_count;i++)if(w->pages[i].armed) {
        DWORD previous;
        if(VirtualProtect(w->memory+(size_t)i*w->page_size,w->page_size,w->pages[i].original_protection,&previous))
            InterlockedExchange(&w->pages[i].armed,0);
        else result=false;
    }
    return result;
}
bool gcn_memory_watch_epoch(GcnMemoryWatch* w,uint32_t offset,uint32_t size,uint64_t* epoch) {
    if(!w || !epoch || !size || offset>=w->size || size>w->size-offset)return false;
    w->queries++;
    if(w->disabled){(void)restore(w);return false;}
    uint64_t latest=0;
    for(uint32_t i=offset/w->page_size;i<=(offset+size-1)/w->page_size;i++) {
        Page* page=w->pages+i;
        if(!page->watched){page->watched=1;w->watched_pages++;}
        if(!page->armed) {
            DWORD previous;
            if(!VirtualProtect(w->memory+(size_t)i*w->page_size,w->page_size,PAGE_READONLY,&previous)) {
                w->disabled=1;(void)restore(w);return false;
            }
            page->armed=1;w->rearms++;
        }
        const uint64_t value=(uint64_t)page->epoch;
        if(value>latest)latest=value;
    }
    *epoch=latest;return true;
}
bool gcn_memory_watch_prepare_write(GcnMemoryWatch* w,uint32_t offset,uint32_t size) {
    if(!w || !size)return true;
    if(offset>=w->size || size>w->size-offset)return false;
    LONG64 epoch=0;
    for(uint32_t i=offset/w->page_size;i<=(offset+size-1)/w->page_size;i++) {
        Page* page=w->pages+i;
        if(!page->watched)continue;
        if(!epoch)epoch=InterlockedIncrement64(&w->clock);
        if(epoch<=0)InterlockedExchange(&w->disabled,1);
        InterlockedExchange64(&page->epoch,epoch);
        InterlockedExchange(&page->dirty,1);
    }
    const uint32_t last=(offset+size-1)/w->page_size+1;
    for(uint32_t i=offset/w->page_size;i<last;) {
        if(!w->pages[i].armed){++i;continue;}
        const DWORD protection=w->pages[i].original_protection;
        uint32_t end=i+1;
        while(end<last && w->pages[end].armed && w->pages[end].original_protection==protection)++end;
        DWORD previous;
        if(!VirtualProtect(w->memory+(size_t)i*w->page_size,(size_t)(end-i)*w->page_size,protection,&previous)) {
            w->disabled=1;return false;
        }
        for(;i<end;++i)InterlockedExchange(&w->pages[i].armed,0);
    }
    return true;
}
bool gcn_memory_watch_snapshot_dirty(GcnMemoryWatch* w,uint8_t* pages,uint32_t count) {
    if(!w || w->disabled || !pages || count!=w->page_count)return false;
    for(uint32_t i=0;i<count;++i)pages[i]=(uint8_t)(!w->pages[i].watched || w->pages[i].dirty);
    return true;
}
bool gcn_memory_watch_snapshot_commit(GcnMemoryWatch* w) {
    if(!w || w->disabled)return false;
    for(uint32_t i=0;i<w->page_count;) {
        if(w->pages[i].armed){++i;continue;}
        uint32_t end=i+1;
        while(end<w->page_count && !w->pages[end].armed)++end;
        DWORD previous;
        if(!VirtualProtect(w->memory+(size_t)i*w->page_size,(size_t)(end-i)*w->page_size,PAGE_READONLY,&previous)) {
            w->disabled=1;return false;
        }
        w->rearms+=end-i;
        for(;i<end;++i) {
            if(!w->pages[i].watched){w->pages[i].watched=1;++w->watched_pages;}
            w->pages[i].armed=1;
        }
    }
    for(uint32_t i=0;i<w->page_count;++i)w->pages[i].dirty=0;
    return true;
}
GcnMemoryWatchStats gcn_memory_watch_stats(const GcnMemoryWatch* w) {
    if(!w)return (GcnMemoryWatchStats){0};
    return (GcnMemoryWatchStats){w->queries,(uint64_t)w->faults,w->rearms,w->watched_pages,w->disabled!=0};
}
bool gcn_memory_watch_snapshot_dirty_range(GcnMemoryWatch* w,uint32_t prefix,uint32_t size,
                                          uint8_t* pages,uint32_t count) {
    if(!w || w->disabled || w->page_size!=4096 || !pages || prefix>=4096 ||
       !size || size%4096 || count!=size/4096 || prefix>size || w->size>size-prefix ||
       size-prefix-w->size>=4096)return false;
    for(uint32_t i=0;i<count;++i) {
        const uint32_t begin=i*4096,end=begin+4096;
        if(begin<prefix || end>prefix+w->size) {pages[i]=1;continue;}
        const Page* first=&w->pages[(begin-prefix)/4096];
        const Page* last=&w->pages[(end-1-prefix)/4096];
        pages[i]=(!first->watched || first->dirty || !last->watched || last->dirty) ? 1:0;
    }
    return true;
}
bool gcn_memory_watch_close(GcnMemoryWatch* w) {
    if(!w)return true;
    w->disabled=1;
    if(!restore(w))return false;
    for(unsigned i=0;i<WATCH_REGIONS;++i)
        InterlockedCompareExchangePointer((void* volatile*)&active[i],NULL,w);
    RemoveVectoredExceptionHandler(w->handler);free(w);return true;
}
#else
struct GcnMemoryWatch {int unused;};
bool gcn_memory_watch_available(void) {return false;}
bool gcn_memory_watch_clock(GcnMemoryWatch* w,GcnMemoryWatchClock* out)
    {(void)w;if(out)*out=(GcnMemoryWatchClock){0};return false;}
GcnMemoryWatch* gcn_memory_watch_open(void* memory,uint32_t size) {(void)memory;(void)size;return 0;}
bool gcn_memory_watch_snapshot_dirty_range(GcnMemoryWatch* w,uint32_t prefix,uint32_t size,uint8_t* pages,uint32_t count) {
    (void)w;(void)prefix;(void)size;(void)pages;(void)count;return false;
}
bool gcn_memory_watch_epoch(GcnMemoryWatch* w,uint32_t o,uint32_t n,uint64_t* e) {(void)w;(void)o;(void)n;(void)e;return false;}
bool gcn_memory_watch_prepare_write(GcnMemoryWatch* w,uint32_t o,uint32_t n) {(void)w;(void)o;(void)n;return true;}
bool gcn_memory_watch_snapshot_dirty(GcnMemoryWatch* w,uint8_t* p,uint32_t n) {(void)w;(void)p;(void)n;return false;}
bool gcn_memory_watch_snapshot_commit(GcnMemoryWatch* w) {(void)w;return false;}
GcnMemoryWatchStats gcn_memory_watch_stats(const GcnMemoryWatch* w) {(void)w;return (GcnMemoryWatchStats){0};}
bool gcn_memory_watch_close(GcnMemoryWatch* w) {(void)w;return true;}
#endif

#if defined(_WIN32) && defined(_WIN64) && !defined(GCNLLR_PORTABLE_MEMORY_WATCH)
enum { GUARD_PAGE_SIZE=4096u };
typedef struct {
    uint8_t* base;
    DWORD* original;
    uint8_t* armed;
} GuardView;
struct GcnMemoryGuards {
    const uint8_t* pending;
    GcnGuardResolve resolve;
    void* user;
    void* handler;
    uint32_t size,pages,views;
    bool fault_active;
    GuardView view[];
};
static GcnMemoryGuards* volatile active_guards;
static volatile LONG guard_thread;

static bool set_guards(GuardView* view,uint32_t first,uint32_t last,const uint8_t* pending) {
    for(uint32_t i=first;i<last;) {
        const bool arm=pending && pending[i];
        if(view->armed[i]==arm) {++i;continue;}
        const DWORD protection=arm?PAGE_NOACCESS:view->original[i];
        uint32_t end=i+1;
        while(end<last && view->armed[end]!=arm && (bool)(pending && pending[end])==arm &&
              (arm || view->original[end]==protection))++end;
        DWORD previous;
        if(!VirtualProtect(view->base+(size_t)i*GUARD_PAGE_SIZE,(size_t)(end-i)*GUARD_PAGE_SIZE,
                           protection,&previous))return false;
        for(;i<end;++i)view->armed[i]=(uint8_t)arm;
    }
    return true;
}

static LONG CALLBACK guard_fault(EXCEPTION_POINTERS* exception) {
    if((DWORD)InterlockedCompareExchange(&guard_thread,0,0)!=GetCurrentThreadId())
        return EXCEPTION_CONTINUE_SEARCH;
    GcnMemoryGuards* g=InterlockedCompareExchangePointer((void* volatile*)&active_guards,NULL,NULL);
    const EXCEPTION_RECORD* record=exception->ExceptionRecord;
    if(!g || g->fault_active || record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
       record->NumberParameters<2 || record->ExceptionInformation[0]>1)
        return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t address=(uintptr_t)record->ExceptionInformation[1];
    for(uint32_t i=0;i<g->views;++i) {
        const uintptr_t base=(uintptr_t)g->view[i].base;
        if(address<base || address-base>=g->size)continue;
        const uint32_t offset=(uint32_t)(address-base),page=offset/GUARD_PAGE_SIZE;
        if(!g->view[i].armed[page])return EXCEPTION_CONTINUE_SEARCH;
        const DWORD last_error=GetLastError();
        g->fault_active=true;
        const bool ok=g->resolve(g->user,offset,record->ExceptionInformation[0]==1) &&
            gcn_memory_guards_refresh(g) && !g->view[i].armed[page];
        g->fault_active=false;
        SetLastError(last_error);
        return ok?EXCEPTION_CONTINUE_EXECUTION:EXCEPTION_CONTINUE_SEARCH;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void free_guards(GcnMemoryGuards* g) {
    for(uint32_t i=0;i<g->views;++i) {
        free(g->view[i].original);free(g->view[i].armed);
    }
    free(g);
}
GcnMemoryGuards* gcn_memory_guards_open(uint8_t* const* views,uint32_t count,uint32_t size,
                                      const uint8_t* pending,GcnGuardResolve resolve,void* user) {
    SYSTEM_INFO info;GetSystemInfo(&info);
    if(!views || !count || !size || size%GUARD_PAGE_SIZE || info.dwPageSize!=GUARD_PAGE_SIZE ||
       !pending || !resolve || active_guards || any_region())return NULL;
    GcnMemoryGuards* g=calloc(1,sizeof(*g)+(size_t)count*sizeof(GuardView));
    if(!g)return NULL;
    g->pending=pending;g->resolve=resolve;g->user=user;g->size=size;
    g->pages=size/GUARD_PAGE_SIZE;g->views=count;
    for(uint32_t i=0;i<count;++i) {
        GuardView* v=&g->view[i];v->base=views[i];
        const uintptr_t base=(uintptr_t)v->base;
        if(!base || base%GUARD_PAGE_SIZE || size>UINTPTR_MAX-base)goto failure;
        for(uint32_t n=0;n<i;++n) {
            const uintptr_t previous=(uintptr_t)g->view[n].base;
            if(base<previous+size && previous<base+size)goto failure;
        }
        v->original=calloc(g->pages,sizeof(*v->original));v->armed=calloc(g->pages,1);
        if(!v->original || !v->armed)goto failure;
        for(uint32_t p=0;p<g->pages;) {
            MEMORY_BASIC_INFORMATION region;
            const uintptr_t address=base+(size_t)p*GUARD_PAGE_SIZE;
            if(!VirtualQuery((void*)address,&region,sizeof(region)) || region.State!=MEM_COMMIT ||
               (region.Protect!=PAGE_READWRITE && region.Protect!=PAGE_WRITECOPY))goto failure;
            const uintptr_t end=(uintptr_t)region.BaseAddress+region.RegionSize;
            if(end<=address)goto failure;
            do {v->original[p++]=region.Protect;}
            while(p<g->pages && base+(size_t)p*GUARD_PAGE_SIZE<end);
        }
    }
    g->handler=AddVectoredExceptionHandler(1,guard_fault);
    if(!g->handler)goto failure;
    if(InterlockedCompareExchangePointer((void* volatile*)&active_guards,g,NULL)!=NULL) {
        RemoveVectoredExceptionHandler(g->handler);goto failure;
    }
    InterlockedExchange(&guard_thread,(LONG)GetCurrentThreadId());
    return g;
failure:
    free_guards(g);return NULL;
}
bool gcn_memory_guards_refresh(GcnMemoryGuards* g) {
    if(!g)return true;
    for(uint32_t i=0;i<g->views;++i)
        if(!set_guards(&g->view[i],0,g->pages,g->pending))return false;
    return true;
}
bool gcn_memory_guards_allow_write(GcnMemoryGuards* g,const uint8_t* base,uint32_t offset,uint32_t size) {
    if(!g || !size)return true;
    if(offset>=g->size || size>g->size-offset)return false;
    for(uint32_t i=0;i<g->views;++i)
        if(g->view[i].base==base)
            return set_guards(&g->view[i],offset/GUARD_PAGE_SIZE,(offset+size-1u)/GUARD_PAGE_SIZE+1u,NULL);
    return true;
}
bool gcn_memory_guards_close(GcnMemoryGuards* g) {
    if(!g)return true;
    for(uint32_t i=0;i<g->views;++i)
        if(!set_guards(&g->view[i],0,g->pages,NULL))return false;
    InterlockedExchange(&guard_thread,0);
    InterlockedCompareExchangePointer((void* volatile*)&active_guards,NULL,g);
    RemoveVectoredExceptionHandler(g->handler);free_guards(g);return true;
}
#else
GcnMemoryGuards* gcn_memory_guards_open(uint8_t* const* views,uint32_t count,uint32_t size,
                                      const uint8_t* pending,GcnGuardResolve resolve,void* user) {
    (void)views;(void)count;(void)size;(void)pending;(void)resolve;(void)user;return 0;
}
bool gcn_memory_guards_refresh(GcnMemoryGuards* g) {(void)g;return true;}
bool gcn_memory_guards_allow_write(GcnMemoryGuards* g,const uint8_t* base,uint32_t offset,uint32_t size) {
    (void)g;(void)base;(void)offset;(void)size;return true;
}
bool gcn_memory_guards_close(GcnMemoryGuards* g) {(void)g;return true;}
#endif
