// SPDX-License-Identifier: MIT
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "ordered_effects.hpp"
#include <cassert>
#include <stdexcept>
#include <vector>
int main() {
    gcnllr::OrderedEffects q;
    std::vector<unsigned> effects;
    bool first=false,second=true;
    unsigned submissions=0,waits=0;
    auto progress=[&](bool wait){if(wait){++waits;first=true;}else ++submissions;};
    q.push([&]{return first;},[&]{effects.push_back(1);});
    q.push({},[&]{effects.push_back(2);}); // PE token cannot overtake copy 1
    q.push([&]{return second;},[&]{effects.push_back(3);});
    q.drain(false,progress);assert(effects.empty() && q.size()==3 && !waits);
    q.drain(true,progress);assert((effects==std::vector<unsigned>{1,2,3}));
    assert(!q.size() && waits==1 && submissions==1);
    // A fully ready batch needs neither a poll nor a worker barrier.
    q.push([]{return true;},[&]{effects.push_back(9);});
    q.drain(true,progress);assert(effects.back()==9 && waits==1 && submissions==1);
    effects.pop_back();
    /* A rejected RAM publication must not expose a later PE finish/IRQ. */
    q.push([]{return true;},[]{throw std::runtime_error("RAM publication failed");});
    q.push({},[&]{effects.push_back(4);});
    bool rejected=false;
    try {q.drain(true,progress);}catch(const std::runtime_error&){rejected=true;}
    assert(rejected && q.size()==2 && effects.back()==3);
    gcnllr::OrderedEffects stalled;
    stalled.push([]{return false;},[&]{effects.push_back(5);});
    rejected=false;
    try {stalled.drain(true,[](bool){});}catch(const std::runtime_error&){rejected=true;}
    assert(rejected && stalled.size()==1 && effects.back()==3);
}
