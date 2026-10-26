// SPDX-License-Identifier: GPL-3.0-or-later
#include "gxruntime/guest_memory_dirty.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <thread>
#include <vector>
int main() {
    dol_guest_memory_dirty_reset();u64 a=99,b=99;
    assert(dol_guest_memory_dirty_epoch(0x80001000,1,&a) && !a);
    dol_guest_memory_flush_mark(0x80001FE0,32);
    assert(dol_guest_memory_dirty_epoch(0xC0001000,4096,&a) && a);
    assert(dol_guest_memory_write_epoch(0x1000,4096,&b) && !b);
    const u64 flushed=a;
    dol_guest_memory_dirty_mark(0x1FF0,32);
    assert(dol_guest_memory_dirty_epoch(0x1000,8192,&a) && a>flushed);
    assert(dol_guest_memory_write_epoch(0x2000,1,&b) && b==a);
    assert(!dol_guest_memory_dirty_epoch(0x02000000,1,&a));
    assert(!dol_guest_memory_dirty_epoch(0x81FFFFFF,2,&a));
    assert(!dol_guest_memory_dirty_epoch(0x1000,0,&a));
    assert(!dol_guest_memory_dirty_epoch(0x1000,1,nullptr));

    // Multiple producers may finish out of order. The observing translator
    // must never see a page generation move backwards or lose a publication.
    std::atomic<unsigned> completed=0;std::vector<std::thread> writers;
    for(unsigned n=0;n<4;n++)writers.emplace_back([&,n] {
        for(unsigned i=0;i<20000;i++) {
            if(n&1)dol_guest_memory_flush_mark(0x2000,32);
            else dol_guest_memory_dirty_mark(0x2000,32);
        }
        ++completed;
    });
    u64 previous=0;
    while(completed.load()!=4) {
        assert(dol_guest_memory_dirty_epoch(0x2000,32,&a));
        assert(a>=previous);previous=a;
    }
    for(auto& t:writers)t.join();
    assert(dol_guest_memory_dirty_epoch(0x2000,32,&a) && a==80002);
    assert(dol_guest_memory_write_epoch(0x2000,32,&b) && b && b<=a);
    dol_guest_memory_dirty_reset();assert(dol_guest_memory_dirty_epoch(0x2000,1,&a) && !a);
}
