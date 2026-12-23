#pragma once
// Wakes one worker thread: every ring() lets one wait() return, also one that comes later. On the Vita it is a semaphore of the kernel: a wait on a condition variable there
// has been seen to outlast its wake-up at the end of a run (Sched::join_hosts), and a worker that sleeps on would stop the game.
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <atomic>
#include <stdexcept>
#else
#include <condition_variable>
#include <mutex>
#endif
namespace uc {
class Doorbell {
public:
#ifdef __vita__
    Doorbell() : id_(sceKernelCreateSema("doorbell", 0, 0, 0x7FFF, nullptr)) { if (id_ < 0) throw std::runtime_error("cannot create a semaphore"); }
    void ring() { std::atomic_thread_fence(std::memory_order_seq_cst); if (sceKernelSignalSema(id_, 1) < 0) throw std::runtime_error("cannot signal a semaphore"); }
    void wait() { while (sceKernelWaitSema(id_, 1, nullptr) < 0) sceKernelDelayThread(1000); std::atomic_thread_fence(std::memory_order_seq_cst); }
private:
    const SceUID id_;
#else
    void ring() { { std::lock_guard lock(mutex_); ++rung_; } wake_.notify_one(); }
    void wait() { std::unique_lock lock(mutex_); wake_.wait(lock, [&] { return rung_ != 0; }); --rung_; }
private:
    std::mutex mutex_; std::condition_variable wake_; unsigned rung_ = 0;
#endif
};
}
