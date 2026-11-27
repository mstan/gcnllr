/* SPDX-License-Identifier: MIT */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "gcnllr/memory_image.h"
#include <assert.h>
#include <string.h>
static unsigned hash_calls;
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
