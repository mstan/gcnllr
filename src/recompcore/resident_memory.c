/* SPDX-License-Identifier: MIT */
#include "gcnllr/resident_memory.h"
#include <stddef.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct {GcnResidentCopy copy;bool owned;} Record;
struct GcnResidentMemory {
    GcnResidentMemoryConfig config;
    Record* records;
    uint32_t* page_refs;
    _Atomic(uint32_t)* pending;
    uint32_t pages;
    uint64_t generation;
    bool busy;
    GcnResidentError error;
    GcnResidentMemoryStats stats;
};
static bool begin(GcnResidentMemory* m) {
    if(!m)return false;
    if(m->busy) {m->error=GCN_RESIDENT_BUSY;++m->stats.reentrant_rejections;return false;}
    m->busy=true;m->error=GCN_RESIDENT_OK;return true;
}
static bool finish(GcnResidentMemory* m,bool result) {m->busy=false;return result;}
static bool valid_range(const GcnResidentMemory* m,uint32_t offset,uint32_t size) {
    return offset<=m->config.memory_size && size<=m->config.memory_size-offset;
}
static uint64_t end(const GcnResidentRows* r) {
    return (uint64_t)r->offset+(uint64_t)(r->rows-1)*r->stride+r->row_bytes;
}
static bool valid_rows(const GcnResidentMemory* m,const GcnResidentRows* r) {
    return r && r->row_bytes && r->rows && r->rows<=GCN_RESIDENT_MAX_ROWS &&
        r->stride>=r->row_bytes && r->offset<m->config.memory_size && end(r)<=m->config.memory_size;
}
/* Collapse adjacent rows for interval arithmetic without changing the
 * descriptor passed to the owner, which retains the original GPU layout. */
static GcnResidentRows compact(GcnResidentRows r) {
    if(r.stride==r.row_bytes) {r.row_bytes*=r.rows;r.stride=r.row_bytes;r.rows=1;}
    return r;
}
static bool intersects(const GcnResidentRows* r,uint64_t first,uint64_t last) {
    if(first>=last || last<=r->offset || first>=end(r))return false;
    uint64_t row=first>r->offset ? (first-r->offset)/r->stride:0;
    if(row>=r->rows)return false;
    uint64_t start=(uint64_t)r->offset+row*r->stride;
    if(start+r->row_bytes<=first) {++row;start+=r->stride;}
    return row<r->rows && start<last;
}
static bool overlap(GcnResidentRows a,GcnResidentRows b) {
    a=compact(a);b=compact(b);
    if(a.rows>b.rows) {const GcnResidentRows swap=a;a=b;b=swap;}
    for(uint32_t row=0;row<a.rows;row++) {
        const uint64_t start=(uint64_t)a.offset+(uint64_t)row*a.stride;
        if(intersects(&b,start,start+a.row_bytes))return true;
    }
    return false;
}
static bool covers(GcnResidentRows outer,GcnResidentRows inner) {
    outer=compact(outer);inner=compact(inner);
    if(outer.offset>inner.offset || end(&outer)<end(&inner))return false;
    for(uint32_t row=0;row<inner.rows;row++) {
        const uint64_t start=(uint64_t)inner.offset+(uint64_t)row*inner.stride;
        const uint64_t index=(start-outer.offset)/outer.stride;
        if(index>=outer.rows || start+inner.row_bytes>
            (uint64_t)outer.offset+index*outer.stride+outer.row_bytes)return false;
    }
    return true;
}
static void flags(GcnResidentMemory* m,const GcnResidentRows* r,bool add) {
    const GcnResidentRows active=compact(*r);
    for(uint32_t row=0;row<active.rows;row++) {
        const uint64_t start=(uint64_t)active.offset+(uint64_t)row*active.stride;
        const uint32_t first=(uint32_t)(start/m->config.page_size);
        const uint32_t last=(uint32_t)((start+active.row_bytes-1)/m->config.page_size);
        for(uint32_t page=first;page<=last;page++) {
            const uint32_t before=m->page_refs[page];
            if(add)++m->page_refs[page];else --m->page_refs[page];
            m->config.page_flags[page]=m->page_refs[page]!=0;
            const uint32_t mask=1u<<(page%32);
            if(!before)atomic_fetch_or_explicit(m->pending+page/32,mask,memory_order_release);
            else if(!m->page_refs[page])atomic_fetch_and_explicit(m->pending+page/32,~mask,memory_order_release);
        }
    }
}
static void retire(GcnResidentMemory* m,uint32_t index,bool discarded) {
    Record* r=m->records+index;const GcnResidentCopy copy=r->copy;
    flags(m,&copy.destination,false);r->owned=false;--m->stats.owned;
    if(discarded)++m->stats.discards;
    m->config.release(m->config.user,&copy);
}
static bool materialize(GcnResidentMemory* m,uint32_t index) {
    if(!m->config.materialize(m->config.user,&m->records[index].copy)) {
        m->error=GCN_RESIDENT_MATERIALIZE_FAILED;++m->stats.callback_failures;return false;
    }
    ++m->stats.materializations;retire(m,index,false);return true;
}
static uint32_t oldest(const GcnResidentMemory* m) {
    uint32_t selected=m->config.capacity;uint64_t generation=UINT64_MAX;
    for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned &&
        (selected==m->config.capacity || m->records[i].copy.generation<generation)) {
        selected=i;generation=m->records[i].copy.generation;
    }
    return selected;
}
GcnResidentMemory* gcn_resident_memory_create(const GcnResidentMemoryConfig* config) {
    if(!config || !config->memory_size || !config->page_size ||
       (config->page_size&(config->page_size-1)) || !config->capacity ||
       config->capacity>GCN_RESIDENT_MAX_RECORDS || !config->page_flags ||
       !config->materialize || !config->release)return NULL;
    const uint64_t pages=((uint64_t)config->memory_size+config->page_size-1)/config->page_size;
    if(pages>GCN_RESIDENT_MAX_PAGES || pages>config->page_count)return NULL;
    GcnResidentMemory* m=calloc(1,sizeof(*m));if(!m)return NULL;
    m->records=calloc(config->capacity,sizeof(*m->records));
    m->page_refs=calloc((size_t)pages,sizeof(*m->page_refs));
    const size_t words=((size_t)pages+31)/32;
    m->pending=malloc(words*sizeof(*m->pending));
    if(!m->records || !m->page_refs || !m->pending) {
        free(m->records);free(m->page_refs);free(m->pending);free(m);return NULL;
    }
    for(size_t i=0;i<words;i++)atomic_init(m->pending+i,0);
    m->config=*config;m->pages=(uint32_t)pages;
    memset(config->page_flags,0,m->pages);return m;
}
bool gcn_resident_memory_publish(GcnResidentMemory* m,uint64_t token,
                                 const GcnResidentRows* destination,uint64_t* generation) {
    if(!begin(m))return false;
    if(!token || !valid_rows(m,destination)) {m->error=GCN_RESIDENT_INVALID;return finish(m,false);}
    /* Snapshot caller metadata before any callback can run. */
    const GcnResidentRows next=*destination;
    for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned && m->records[i].copy.token==token) {
        m->error=GCN_RESIDENT_INVALID;return finish(m,false);
    }
    if(m->generation==UINT64_MAX) {m->error=GCN_RESIDENT_GENERATION_EXHAUSTED;return finish(m,false);}
    uint32_t slot=m->config.capacity;
    for(uint32_t i=0;i<m->config.capacity;i++) {
        const Record* r=m->records+i;
        if(r->owned && overlap(next,r->copy.destination) && !covers(next,r->copy.destination))
            if(!materialize(m,i))return finish(m,false);
    }
    /* Covered predecessors stay owned until all fallible work succeeds. If
     * publication fails, their stale RAM must not become accessible. */
    for(uint32_t i=0;i<m->config.capacity;i++)if(!m->records[i].owned ||
        covers(next,m->records[i].copy.destination)) {slot=i;break;}
    if(slot==m->config.capacity) {
        slot=oldest(m);
        if(!materialize(m,slot))return finish(m,false);
        ++m->stats.evictions;
    }
    /* Publish conservative bits before retiring fully covered predecessors:
     * replacement must not transiently clear a continuously owned page. */
    flags(m,&next,true);
    for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned &&
        covers(next,m->records[i].copy.destination))retire(m,i,true);
    Record* r=m->records+slot;
    r->copy=(GcnResidentCopy){token,++m->generation,next};r->owned=true;
    ++m->stats.owned;++m->stats.publications;
    if(generation)*generation=r->copy.generation;
    m->error=GCN_RESIDENT_OK;return finish(m,true);
}
static bool prepare(GcnResidentMemory* m,uint32_t offset,uint32_t size,bool overwrite) {
    if(!begin(m))return false;
    if(!valid_range(m,offset,size)) {m->error=GCN_RESIDENT_INVALID;return finish(m,false);}
    const uint64_t last=(uint64_t)offset+size;
    /* Materialize partial records before committing any promised full-cover
     * discard. On failure the caller must not perform its intended store. */
    for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned) {
        const GcnResidentRows* r=&m->records[i].copy.destination;
        if(intersects(r,offset,last) && !(overwrite && offset<=r->offset && last>=end(r)))
            if(!materialize(m,i))return finish(m,false);
    }
    if(overwrite && size)for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned) {
        const GcnResidentRows* r=&m->records[i].copy.destination;
        if(offset<=r->offset && last>=end(r))retire(m,i,true);
    }
    m->error=GCN_RESIDENT_OK;return finish(m,true);
}
bool gcn_resident_memory_prepare_read(GcnResidentMemory* m,uint32_t offset,uint32_t size) {
    return prepare(m,offset,size,false);
}
bool gcn_resident_memory_prepare_write(GcnResidentMemory* m,uint32_t offset,uint32_t size,bool complete) {
    return prepare(m,offset,size,complete);
}
bool gcn_resident_memory_flush(GcnResidentMemory* m) {
    if(!m)return true;
    if(!begin(m))return false;
    while(m->stats.owned)if(!materialize(m,oldest(m)))return finish(m,false);
    m->error=GCN_RESIDENT_OK;return finish(m,true);
}
bool gcn_resident_memory_destroy(GcnResidentMemory* m) {
    if(!m)return true;
    if(!gcn_resident_memory_flush(m))return false;
    free(m->records);free(m->page_refs);free(m->pending);free(m);return true;
}
bool gcn_resident_memory_pending(const GcnResidentMemory* m,uint32_t offset,uint32_t size) {
    if(!m || !valid_range(m,offset,size))return true;
    if(!size)return false;
    const uint32_t first=offset/m->config.page_size;
    const uint32_t last=(uint32_t)(((uint64_t)offset+size-1)/m->config.page_size);
    for(uint32_t word=first/32;word<=last/32;word++) {
        uint32_t mask=UINT32_MAX;
        if(word==first/32)mask&=UINT32_MAX<<(first%32);
        if(word==last/32)mask&=UINT32_MAX>>(31-last%32);
        if(atomic_load_explicit(m->pending+word,memory_order_acquire)&mask)return true;
    }
    return false;
}
bool gcn_resident_memory_copy_at(const GcnResidentMemory* m,uint32_t index,GcnResidentCopy* copy) {
    if(!m || !copy)return false;
    for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned) {
        if(!index) {*copy=m->records[i].copy;return true;}--index;
    }
    return false;
}
bool gcn_resident_memory_find(const GcnResidentMemory* m,uint32_t offset,GcnResidentCopy* copy) {
    if(!m || !copy || offset>=m->config.memory_size)return false;
    for(uint32_t i=0;i<m->config.capacity;i++)if(m->records[i].owned &&
        intersects(&m->records[i].copy.destination,offset,(uint64_t)offset+1)) {
        *copy=m->records[i].copy;return true;
    }
    return false;
}
GcnResidentMemoryStats gcn_resident_memory_stats(const GcnResidentMemory* m) {
    const GcnResidentMemoryStats empty={0};return m ? m->stats:empty;
}
GcnResidentError gcn_resident_memory_error(const GcnResidentMemory* m) {
    return m ? m->error:GCN_RESIDENT_INVALID;
}
