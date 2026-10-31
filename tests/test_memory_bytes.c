/* SPDX-License-Identifier: MIT */
#include "gcnllr/memory_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum {LIMIT=512};
typedef struct {GcnResidentMemory* owner;const GcnNativeMemoryByteMaps* maps;unsigned reads,releases;bool fail;} Fixture;
static unsigned checks;
static bool materialize(void* user,const GcnResidentCopy* copy) {
    Fixture* f=user;(void)copy;++f->reads;
    assert(!gcn_resident_memory_set_byte_flags(f->owner,f->maps->bytes,LIMIT));
    return !f->fail;
}
static void release(void* user,const GcnResidentCopy* copy) {(void)copy;++((Fixture*)user)->releases;}
static bool prepare(void* user,uint32_t first,uint32_t size,bool writing) {
    Fixture* f=user;return writing?gcn_resident_memory_prepare_write(f->owner,first,size,false):gcn_resident_memory_prepare_read(f->owner,first,size);
}
static void verify(Fixture* f) {
    for(unsigned i=0;i<LIMIT;i++) {
        GcnResidentCopy copy;bool owned=gcn_resident_memory_find(f->owner,i,&copy);
        assert((f->maps->bytes[i]!=0)==owned);++checks;
        for(unsigned size=0;size<=16 && size<=LIMIT-i;size++) {
            if(gcn_native_memory_pending_range(i,size)!=gcn_resident_memory_owned_range(f->owner,i,size)) {printf("mismatch check=%u i=%u size=%u native=%u oracle=%u owned=%u\n",checks,i,size,gcn_native_memory_pending_range(i,size),gcn_resident_memory_owned_range(f->owner,i,size),gcn_resident_memory_stats(f->owner).owned);exit(12);}++checks;
        }
    }
}
static void publish(Fixture* f,uint64_t token,GcnResidentRows rows,bool slices) {
    uint64_t generation=0;
    assert(slices?gcn_resident_memory_publish_slices(f->owner,token,&rows,&generation):gcn_resident_memory_publish(f->owner,token,&rows,&generation));
    assert(generation);verify(f);
}
int main(void) {
    Fixture f={0};f.maps=gcnllr_module_memory_bytes_v1(prepare,&f);
    assert(f.maps && f.maps->abi==1 && f.maps->size==sizeof(*f.maps));
    assert(gcnllr_module_memory_mode_v1()==GCN_NATIVE_MEMORY_MODE_BYTES);
    assert(gcnllr_module_memory_v1(prepare,&f)==NULL);
    GcnResidentMemoryConfig config={.memory_size=LIMIT,.page_size=16,.capacity=8,
        .page_flags=f.maps->pages,.page_count=32,.materialize=materialize,.release=release,.user=&f};
    f.owner=gcn_resident_memory_create(&config);assert(f.owner);
    assert(!gcn_resident_memory_set_byte_flags(f.owner,f.maps->bytes,LIMIT-1));
    assert(!gcn_resident_memory_set_byte_flags(f.owner,NULL,LIMIT));
    assert(!gcn_resident_memory_set_byte_flags(f.owner,f.maps->pages,GCN_NATIVE_MEMORY_BYTES));
    assert(gcn_resident_memory_set_byte_flags(f.owner,f.maps->bytes,LIMIT));
    assert(!gcn_resident_memory_set_byte_flags(f.owner,f.maps->bytes,LIMIT));verify(&f);
    publish(&f,1,(GcnResidentRows){3,5,3,16},false);
    publish(&f,2,(GcnResidentRows){9,4,1,4},false);
    unsigned before=f.reads;assert(gcn_native_memory_prepare_offset(8,1,false));assert(f.reads==before);verify(&f);
    assert(gcn_native_memory_prepare_offset(4,1,true));assert(f.reads==before+1);verify(&f);
    publish(&f,3,(GcnResidentRows){100,80,1,80},true);
    publish(&f,4,(GcnResidentRows){120,20,1,20},true);
    assert(gcn_resident_memory_complete(f.owner,4));verify(&f);
    assert(f.maps->bytes[119] && !f.maps->bytes[120] && f.maps->bytes[140]);
    publish(&f,5,(GcnResidentRows){108,36,1,36},true);
    publish(&f,6,(GcnResidentRows){105,10,3,22},false);
    f.fail=true;assert(!gcn_native_memory_prepare_offset(105,1,false));verify(&f);
    assert(f.maps->bytes[105]);assert(!gcn_resident_memory_destroy(f.owner));verify(&f);
    f.fail=false;assert(gcn_native_memory_prepare_offset(105,1,false));verify(&f);
    publish(&f,7,(GcnResidentRows){400,17,4,25},false);
    publish(&f,8,(GcnResidentRows){499,13,1,13},false);
    assert(gcn_resident_memory_prepare_write(f.owner,400,92,true));verify(&f);
    assert(gcn_resident_memory_complete(f.owner,8));verify(&f);
    assert(!gcn_native_memory_prepare_offset(GCN_NATIVE_MEMORY_BYTES,1,false));
    assert(gcn_native_memory_pending_range(GCN_NATIVE_MEMORY_BYTES,1));
    assert(!gcn_native_memory_pending_range(GCN_NATIVE_MEMORY_BYTES,0));
    assert(!gcn_native_memory_pending_range(GCN_NATIVE_MEMORY_BYTES-8,8));
    assert(gcn_resident_memory_flush(f.owner));verify(&f);
    assert(gcn_resident_memory_destroy(f.owner));
    printf("exact-byte ownership oracle: %u comparisons, %u materializations, %u releases\n",checks,f.reads,f.releases);
    return 0;
}
