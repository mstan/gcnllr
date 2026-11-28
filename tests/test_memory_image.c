/* SPDX-License-Identifier: MIT */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "gcnllr/memory_image.h"
#include <assert.h>
#include <string.h>
static unsigned hash_calls;
typedef struct {
    size_t offsets[5],sizes[5],count,reject;
} Prepared;
static bool prepare_range(void* user,size_t offset,size_t size) {
    Prepared* prepared=user;
    assert(prepared->count<5);
    prepared->offsets[prepared->count]=offset;prepared->sizes[prepared->count]=size;
    ++prepared->count;
    return !prepared->reject || prepared->count!=prepared->reject;
}
static uint64_t page_hash(const void* source,size_t size) {
    const unsigned char* bytes=source;uint64_t hash=UINT64_C(14695981039346656037);++hash_calls;
    for(size_t i=0;i<size;++i)hash=(hash^bytes[i])*UINT64_C(1099511628211);
    return hash;
}
int main(void) {
    enum { SIZE=4*4096+13 };
    unsigned char memory[SIZE],expected[SIZE],restored[SIZE];
    for(unsigned i=0;i<SIZE;++i)memory[i]=(unsigned char)(i*17u);
    memcpy(expected,memory,SIZE);
    GcnMemoryImage* a=gcn_memory_image_capture(memory,SIZE,NULL);assert(a);
    assert(gcn_memory_image_size(a)==SIZE && gcn_memory_image_copied_bytes(a)==SIZE);
    GcnMemoryImage* b=gcn_memory_image_capture(memory,SIZE,a);assert(b);
    assert(gcn_memory_image_copied_bytes(b)==0);
    memory[0]^=1;memory[4099]^=2;memory[SIZE-1]^=3;
    GcnMemoryImage* c=gcn_memory_image_capture(memory,SIZE,b);assert(c);
    assert(gcn_memory_image_copied_bytes(c)==2*4096+13);
    // Restore a branched image without copying its unchanged shared pages.
    size_t copied=99;Prepared prepared={0};
    memcpy(restored,expected,SIZE);
    assert(gcn_memory_image_restore_from(c,b,restored,SIZE,prepare_range,&prepared,&copied));
    assert(!memcmp(restored,memory,SIZE) && copied==2*4096+13);
    assert(prepared.count==2 && prepared.offsets[0]==0 && prepared.sizes[0]==2*4096 &&
           prepared.offsets[1]==4*4096 && prepared.sizes[1]==13);
    prepared=(Prepared){0};copied=99;
    assert(gcn_memory_image_restore_from(c,c,restored,SIZE,prepare_range,&prepared,&copied));
    assert(!prepared.count && !copied && !memcmp(restored,memory,SIZE));
    prepared=(Prepared){.reject=2};copied=99;
    assert(!gcn_memory_image_restore_from(b,c,restored,SIZE,prepare_range,&prepared,&copied));
    assert(prepared.count==2 && !copied && !memcmp(restored,memory,SIZE));
    prepared=(Prepared){0};
    assert(!gcn_memory_image_restore_from(b,c,restored,SIZE-1,prepare_range,&prepared,&copied));
    assert(!prepared.count && !copied && !memcmp(restored,memory,SIZE));
    assert(gcn_memory_image_restore_from(b,c,restored,SIZE,prepare_range,&prepared,&copied));
    assert(copied==2*4096+13 && !memcmp(restored,expected,SIZE));
    // Rejecting a later prepare range commits no bytes from an earlier one.
    memcpy(restored,expected,SIZE);prepared=(Prepared){.reject=2};copied=99;
    assert(!gcn_memory_image_restore_from(c,b,restored,SIZE,prepare_range,&prepared,&copied));
    assert(prepared.count==2 && !copied && !memcmp(restored,expected,SIZE));
    prepared=(Prepared){0};copied=99;
    assert(!gcn_memory_image_restore_from(c,b,restored,SIZE-1,prepare_range,&prepared,&copied));
    assert(!prepared.count && !copied && !memcmp(restored,expected,SIZE));
    assert(gcn_memory_image_restore_from(c,NULL,restored,SIZE,prepare_range,&prepared,&copied));
    assert(copied==SIZE && prepared.count==1 && prepared.offsets[0]==0 && prepared.sizes[0]==SIZE);
    assert(!memcmp(restored,memory,SIZE));
    assert(gcn_memory_image_restore(c,restored,SIZE) && !memcmp(memory,restored,SIZE));
    assert(gcn_memory_image_restore(a,restored,SIZE) && !memcmp(expected,restored,SIZE));
    GcnMemoryImage* d=gcn_memory_image_capture(restored,SIZE,c);assert(d);
    assert(gcn_memory_image_copied_bytes(d)==2*4096+13);
    gcn_memory_image_release(a);gcn_memory_image_release(b);
    assert(gcn_memory_image_retain(c));gcn_memory_image_release(c);
    assert(gcn_memory_image_restore(c,restored,SIZE) && !memcmp(memory,restored,SIZE));
    memset(restored,0x55,SIZE);
    assert(!gcn_memory_image_restore(c,restored,SIZE-1));
    for(unsigned i=0;i<SIZE;++i)assert(restored[i]==0x55);
    assert(!gcn_memory_image_capture(memory,SIZE-1,c));
    assert(gcn_memory_image_restore(d,restored,SIZE) && !memcmp(expected,restored,SIZE));
    for(unsigned i=0;i<1000;++i) {
        restored[i%SIZE]^=(unsigned char)i;
        GcnMemoryImage* next=gcn_memory_image_capture(restored,SIZE,d);assert(next);
        gcn_memory_image_release(d);d=next;
        assert(gcn_memory_image_restore(d,expected,SIZE) && !memcmp(expected,restored,SIZE));
    }
    gcn_memory_image_release(c);gcn_memory_image_release(d);
    assert(!gcn_memory_image_capture(NULL,SIZE,NULL));
    assert(!gcn_memory_image_capture(memory,0,NULL));
    uint64_t baseline,current,independent;
    GcnMemoryImage* first=gcn_memory_image_capture_hashed(memory,SIZE,NULL,page_hash);assert(first);
    assert(hash_calls==5 && gcn_memory_image_fingerprint(first,&baseline));
    GcnMemoryImage* same=gcn_memory_image_capture_hashed(memory,SIZE,first,page_hash);assert(same);
    assert(hash_calls==5 && !gcn_memory_image_copied_bytes(same));
    assert(gcn_memory_image_fingerprint(same,&current) && current==baseline);
    assert(!gcn_memory_image_capture(memory,SIZE,first));
    gcn_memory_image_release(same);
    uint8_t dirty[5]={0};
    GcnMemoryImage* tracked=gcn_memory_image_capture_dirty(memory,SIZE,first,page_hash,dirty,5);assert(tracked);
    assert(!gcn_memory_image_scanned_bytes(tracked) && !gcn_memory_image_copied_bytes(tracked));
    assert(gcn_memory_image_matches(tracked,memory,SIZE));
    gcn_memory_image_release(tracked);
    memory[4095]^=3;memory[4096]^=6;memory[SIZE-1]^=9;
    assert(!gcn_memory_image_matches(first,memory,SIZE));
    assert(gcn_memory_image_matches_range(first,memory,SIZE,8192,4096));
    assert(!gcn_memory_image_matches_range(first,memory,SIZE,4095,2));
    assert(!gcn_memory_image_matches_range(first,memory,SIZE,SIZE-1,1));
    assert(!gcn_memory_image_matches_range(first,memory,SIZE,SIZE,1));
    assert(gcn_memory_image_matches_range(first,memory,SIZE,SIZE,0));
    dirty[0]=dirty[1]=dirty[4]=1;
    tracked=gcn_memory_image_capture_dirty(memory,SIZE,first,page_hash,dirty,5);assert(tracked);
    GcnMemoryImage* oracle=gcn_memory_image_capture_hashed(memory,SIZE,NULL,page_hash);assert(oracle);
    assert(gcn_memory_image_scanned_bytes(tracked)==2*4096+13);
    assert(gcn_memory_image_fingerprint(tracked,&current) && gcn_memory_image_fingerprint(oracle,&independent) && current==independent);
    assert(gcn_memory_image_matches(tracked,memory,SIZE));
    assert(gcn_memory_image_restore(tracked,restored,SIZE) && !memcmp(restored,memory,SIZE));
    assert(!gcn_memory_image_capture_dirty(memory,SIZE,first,page_hash,dirty,4));
    dirty[2]=2;assert(!gcn_memory_image_capture_dirty(memory,SIZE,first,page_hash,dirty,5));
    gcn_memory_image_release(tracked);gcn_memory_image_release(oracle);
    memory[4095]^=3;memory[4096]^=6;memory[SIZE-1]^=9;
    // Exercise every byte, including full-page boundaries and the short tail.
    for(unsigned i=0;i<SIZE;++i) {
        unsigned before=hash_calls;memory[i]^=1;
        GcnMemoryImage* changed=gcn_memory_image_capture_hashed(memory,SIZE,first,page_hash);assert(changed);
        assert(hash_calls==before+1);
        assert(gcn_memory_image_fingerprint(changed,&current) && current!=baseline);
        GcnMemoryImage* fresh=gcn_memory_image_capture_hashed(memory,SIZE,NULL,page_hash);assert(fresh);
        assert(gcn_memory_image_fingerprint(fresh,&independent) && independent==current);
        gcn_memory_image_release(changed);gcn_memory_image_release(fresh);memory[i]^=1;
    }
    gcn_memory_image_release(first);
    return 0;
}
