#pragma once
// Starts a detached thread that runs guest code beside the game (runtime/hle/model_split.h, views_split.h, physics_split.h) until the program ends.
// Not std::thread: these need a stack of a known size, which it cannot set.
#include <stdexcept>
#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif
namespace uc {
constexpr unsigned kWorkerStack = 1u << 20;
using WorkerBody = void* (*)(void*);
#ifdef _WIN32
inline void yield_thread() { SwitchToThread(); }
inline void start_worker(WorkerBody body, void* argument, const char* failure) {
    struct Start { WorkerBody body; void* argument; };
    auto* const start = new Start{body, argument};
    const auto run = [](void* p) -> unsigned { const Start s = *static_cast<Start*>(p); delete static_cast<Start*>(p); s.body(s.argument); return 0; };
    const uintptr_t thread = _beginthreadex(nullptr, kWorkerStack, run, start, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!thread) { delete start; throw std::runtime_error(failure); }
    CloseHandle(reinterpret_cast<HANDLE>(thread));
}
#else
inline void yield_thread() { sched_yield(); }
inline void start_worker(WorkerBody body, void* argument, const char* failure) {
    pthread_attr_t attributes; pthread_attr_init(&attributes); pthread_attr_setstacksize(&attributes, kWorkerStack);
#ifdef __APPLE__
    pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    pthread_t id; const int error = pthread_create(&id, &attributes, body, argument);
    pthread_attr_destroy(&attributes);
    if (error) throw std::runtime_error(failure);
    pthread_detach(id);
}
#endif
}
