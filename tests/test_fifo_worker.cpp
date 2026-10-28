// SPDX-License-Identifier: GPL-3.0-or-later
#include "fifo_worker.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <array>
#include <cassert>
#include <future>
#include <string>

using gcnllr::FifoWorker;
int main() {
    const auto owner=std::this_thread::get_id();
    std::promise<void> entered,release;
    auto released=release.get_future();
    std::vector<uint8_t> stream,memory;
    unsigned finished=0,flushes=0;
    bool first=true;
    FifoWorker* active=nullptr;
    FifoWorker worker([&](std::span<const uint8_t> bytes,bool flush) {
        assert(std::this_thread::get_id()!=owner);
        if(first) {first=false;entered.set_value();released.wait();}
        // Deliberately carry an incomplete two-byte packet across handoffs.
        stream.insert(stream.end(),bytes.begin(),bytes.end());
        while(stream.size()>=2) {
            const uint8_t data=stream[0],token=stream[1];
            active->on_owner([&,data,token] {
                assert(std::this_thread::get_id()==owner);
                memory.push_back(data);
                assert(token==uint8_t(finished));++finished;
            });
            stream.erase(stream.begin(),stream.begin()+2);
        }
        if(flush){assert(stream.empty());++flushes;}
    });
    active=&worker;
    std::array<uint8_t,1> transient{42};worker.append(transient);
    entered.get_future().wait();assert(worker.pending());transient[0]=99;release.set_value();
    const std::array<uint8_t,3> rest{0,43,1};worker.append(rest);
    worker.wait(true);
    assert(!worker.pending());
    assert(memory==std::vector<uint8_t>({42,43}) && finished==2 && flushes==1);
    for(unsigned i=2;i<90;i++) {
        const std::array<uint8_t,2> packet{uint8_t(i+42),uint8_t(i)};
        worker.append(packet);
        if(i%7==0)worker.wait();
    }
    worker.wait(true);assert(finished==90 && memory.size()==90 && flushes==2);
    const auto stats=worker.stats();assert(stats.bytes==180 && stats.owner_calls==90 && stats.barriers==2);
    worker.stop();worker.stop();

    unsigned empty_polls=0;
    FifoWorker idle([&](std::span<const uint8_t> bytes,bool flush){
        assert(bytes.empty() && !flush);++empty_polls;
    });
    idle.poke();idle.wait();assert(empty_polls==1);idle.stop();

    FifoWorker bad_worker([](std::span<const uint8_t>,bool){throw std::runtime_error("parser failure");});
    bad_worker.append(rest);bool caught=false;
    try {bad_worker.wait();}catch(const std::runtime_error& e){caught=std::string(e.what())=="parser failure";}
    assert(caught);bad_worker.stop();

    FifoWorker* rejected=nullptr;
    FifoWorker bad_owner([&](std::span<const uint8_t>,bool){
        rejected->on_owner([]{throw std::runtime_error("memory effect rejected");});
    });
    rejected=&bad_owner;bad_owner.append(rest);caught=false;
    try {bad_owner.wait();}catch(const std::runtime_error& e){caught=std::string(e.what())=="memory effect rejected";}
    assert(caught);bad_owner.stop();

    // Shutdown cancels an effect that cannot be delivered after failure.
    std::promise<void> effect_pending;FifoWorker* cancelled=nullptr;
    FifoWorker stopping([&](std::span<const uint8_t>,bool){
        effect_pending.set_value();cancelled->on_owner([]{assert(false);});
    });
    cancelled=&stopping;stopping.append(rest);effect_pending.get_future().wait();stopping.stop();

    // A frame transition and an acknowledged memory effect both need the
    // recording lock on the owner. Holding it while awaiting the owner would
    // deadlock. The worker must reacquire it even when the effect rejects.
    for(bool reject:{false,true}) {
        std::mutex recording;FifoWorker* translator=nullptr;
        bool effect_ran=false,reacquired=false;
        FifoWorker gated([&](std::span<const uint8_t>,bool) {
            std::unique_lock lock(recording);
            try {
                translator->on_owner([&] {
                    std::lock_guard transition(recording);
                    effect_ran=true;
                    if(reject)throw std::runtime_error("recording effect rejected");
                },lock);
                reacquired=lock.owns_lock();
            }catch(...) {reacquired=lock.owns_lock();throw;}
        });
        translator=&gated;gated.append(rest);caught=false;
        try {gated.wait();}catch(const std::runtime_error& e) {
            caught=std::string(e.what())=="recording effect rejected";
        }
        gated.stop();
        assert(effect_ran && reacquired && caught==reject);
    }
}
