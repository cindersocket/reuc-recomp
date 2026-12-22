#include "check.h"
#include "clock.h"
#include "dispatch.h"
#include "sched.h"
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
uc::Sched* scheduler;
constexpr uint32_t resume_pc=0x80001000, wait_key=0x1234;
void loop(ppc::Ctx& c) {
    for (;;) {
        ++c.r[7];
        c.lr=resume_pc;
        uc::PendingHle pending(*scheduler,c);
        scheduler->block_on(wait_key);
    }
}
// A disc read (D) and a finished frame (G) are both under way when the guest reaches a safe point (s) and then goes idle. How soon the host answers must not show.
enum class Host { frame_first, read_first, slow, frame_before_request };
std::string answer_order(Host host) {
    using Kind=uc::Sched::EventKind;
    uc::Sched s(nullptr); s.set_deterministic(true); s.set_ordered_async(true);
    std::string order;
    auto* main=s.create(0,16,[&](ppc::Ctx&) {
        const auto answer=[&](char name,Kind kind) { s.post_external([&,name] { order+=name; if(order.size()==3) s.wake_all(wait_key); },kind,s.generation()); };
        s.async_begin();
        if(host!=Host::frame_before_request) s.async_begin();
        std::thread worker([&] {
            if(host==Host::slow) std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if(host==Host::frame_first) answer('G',Kind::Gx);
            answer('D',Kind::Dvd);
            if(host==Host::slow) std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if(host==Host::read_first || host==Host::slow) answer('G',Kind::Gx);
        });
        if(host!=Host::slow) worker.join();
        if(host==Host::frame_before_request) answer('G',Kind::Gx);   // the guest thread itself reports a frame that is already done
        s.safe_point();
        order+='s';
        s.block_on(wait_key);
        if(worker.joinable()) worker.join();
    });
    s.run(main);
    return order;
}
}
int main() {
    const uc::FnEntry table[]={{resume_pc,loop}};
    uc::dispatch_init(table,1,resume_pc,resume_pc+4);
    uc::set_deterministic_clock(true);
    uc::Sched s(nullptr); scheduler=&s; s.set_deterministic(true);
    auto* main=s.create(0,16,[&](ppc::Ctx& c) {
        c.native_depth=2;
        auto* worker=s.create(1,2,loop,&c);
        CHECK(worker->ctx.native_depth==0);
        c.native_depth=0;
        s.resume(worker);
        CHECK(worker->ctx.r[7]==1);
        const auto snapshot=s.checkpoint();
        const auto original_hash=uc::Sched::checkpoint_hash(*snapshot);
        c.ps1[13]=1.25; CHECK(uc::Sched::checkpoint_hash(*s.checkpoint())!=original_hash); c.ps1[13]=0;
        c.gqr[2]=3; CHECK(uc::Sched::checkpoint_hash(*s.checkpoint())!=original_hash); c.gqr[2]=0;
        c.spr[500]=7; CHECK(uc::Sched::checkpoint_hash(*s.checkpoint())!=original_hash); c.spr[500]=0;
        ++c.poll_count; CHECK(uc::Sched::checkpoint_hash(*s.checkpoint())!=original_hash); --c.poll_count;
        CHECK(uc::Sched::checkpoint_hash(*s.checkpoint())==original_hash);
        for(int trial=0;trial<4;++trial) {
            s.wake_all(wait_key);
            CHECK(worker->ctx.r[7]==2);
            s.wake_all(wait_key);
            CHECK(worker->ctx.r[7]==3);
            c.r[8]=123;
            s.restore(*snapshot);
            CHECK(worker->ctx.r[7]==1 && c.r[8]==0);
            CHECK(worker->state==uc::Thread::State::Waiting);
            CHECK(uc::Sched::checkpoint_hash(*s.checkpoint())==original_hash);
        }
        s.wake_all(wait_key);
        CHECK(worker->ctx.r[7]==2);
    });
    s.run(main);
    for(const Host host:{Host::frame_first,Host::read_first,Host::slow,Host::frame_before_request}) CHECK(answer_order(host)=="sDG");
    uc::set_deterministic_clock(false);
}
