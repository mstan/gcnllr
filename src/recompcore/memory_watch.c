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
    volatile LONG watched,armed;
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
static GcnMemoryWatch* volatile active;
static LONG CALLBACK write_fault(EXCEPTION_POINTERS* exception) {
    GcnMemoryWatch* w=InterlockedCompareExchangePointer((void* volatile*)&active,NULL,NULL);
    const EXCEPTION_RECORD* record=exception->ExceptionRecord;
    if(!w || record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
       record->NumberParameters<2 || record->ExceptionInformation[0]!=1)
        return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t address=(uintptr_t)record->ExceptionInformation[1],base=(uintptr_t)w->memory;
    if(address<base || address-base>=w->size)return EXCEPTION_CONTINUE_SEARCH;
    const uint32_t index=(uint32_t)(address-base)/w->page_size;
    Page* page=w->pages+index;
    if(!page->watched)return EXCEPTION_CONTINUE_SEARCH;
    const DWORD saved_error=GetLastError();
    const LONG64 epoch=InterlockedIncrement64(&w->clock);
    if(epoch<=0)InterlockedExchange(&w->disabled,1); /* hash on counter exhaustion */
    InterlockedExchange64(&page->epoch,epoch);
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
       (uintptr_t)memory%page || size%page || active)return NULL;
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
    if(InterlockedCompareExchangePointer((void* volatile*)&active,w,NULL)!=NULL) {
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
        if(page->armed) {
            DWORD previous;
            if(!VirtualProtect(w->memory+(size_t)i*w->page_size,w->page_size,page->original_protection,&previous)) {
                w->disabled=1;return false;
            }
            InterlockedExchange(&page->armed,0);
        }
    }
    return true;
}
GcnMemoryWatchStats gcn_memory_watch_stats(const GcnMemoryWatch* w) {
    if(!w)return (GcnMemoryWatchStats){0};
    return (GcnMemoryWatchStats){w->queries,(uint64_t)w->faults,w->rearms,w->watched_pages,w->disabled!=0};
}
bool gcn_memory_watch_close(GcnMemoryWatch* w) {
    if(!w)return true;
    w->disabled=1;
    if(!restore(w))return false;
    InterlockedCompareExchangePointer((void* volatile*)&active,NULL,w);
    RemoveVectoredExceptionHandler(w->handler);free(w);return true;
}
#else
struct GcnMemoryWatch {int unused;};
bool gcn_memory_watch_available(void) {return false;}
bool gcn_memory_watch_clock(GcnMemoryWatch* w,GcnMemoryWatchClock* out)
    {(void)w;if(out)*out=(GcnMemoryWatchClock){0};return false;}
GcnMemoryWatch* gcn_memory_watch_open(void* memory,uint32_t size) {(void)memory;(void)size;return 0;}
bool gcn_memory_watch_epoch(GcnMemoryWatch* w,uint32_t o,uint32_t n,uint64_t* e) {(void)w;(void)o;(void)n;(void)e;return false;}
bool gcn_memory_watch_prepare_write(GcnMemoryWatch* w,uint32_t o,uint32_t n) {(void)w;(void)o;(void)n;return true;}
GcnMemoryWatchStats gcn_memory_watch_stats(const GcnMemoryWatch* w) {(void)w;return (GcnMemoryWatchStats){0};}
bool gcn_memory_watch_close(GcnMemoryWatch* w) {(void)w;return true;}
#endif
