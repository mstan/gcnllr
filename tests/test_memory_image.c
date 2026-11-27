/* SPDX-License-Identifier: MIT */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "gcnllr/memory_image.h"
#include <assert.h>
#include <string.h>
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
    return 0;
}
