// The PS Vita's versions of what fatal_posix.cpp, crash_report_posix.cpp, path_io.cpp and diagnostic_log_posix.cpp do elsewhere. Everything goes to one log file.
#include "platform_vita.h"
#include "crash_report.h"
#include "diagnostic_log.h"
#include "fatal.h"
#include "path_io.h"
#include "trace.h"
#include <atomic>
#include <cstdarg>
#include <cstdlib>
#include <exception>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <pthread.h>
#include <reent.h>

namespace {
std::atomic<int> g_log{-1};
void (*g_exit_hook)();
}
extern "C" {
_ssize_t __real__write_r(_reent*, int, const void*, size_t);
// stdout and stderr have no reader on the console: both go to the log file (linked with --wrap=_write_r), a line at a time because every write to the memory card is slow.
_ssize_t __wrap__write_r(_reent* r, int fd, const void* data, size_t size) {
    const int log = g_log.load();
    if ((fd != 1 && fd != 2) || log < 0) return __real__write_r(r, fd, data, size);
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static char line[1024];
    static size_t used = 0;
    pthread_mutex_lock(&mutex);
    for (size_t i = 0; i < size; ++i) {
        const char ch = static_cast<const char*>(data)[i];
        line[used++] = ch;
        if (ch == '\n' || used == sizeof line) { sceIoWrite(log, line, used); used = 0; }
    }
    pthread_mutex_unlock(&mutex);
    return _ssize_t(size);
}
int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
// Core 0 is the game's (runtime/sched.cpp): the port's own threads start on the other two.
struct HostThread { void* (*start)(void*); void* argument; };
static void* host_thread(void* given) {
    const HostThread thread = *static_cast<HostThread*>(given); delete static_cast<HostThread*>(given);
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
    return thread.start(thread.argument);
}
// std::thread cannot ask for a stack size and VitaSDK's default is a few KB (linked with --wrap=pthread_create).
int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes, void* (*start)(void*), void* argument) {
    if (attributes) return __real_pthread_create(thread, attributes, start, argument);
    pthread_attr_t own; pthread_attr_init(&own); pthread_attr_setstacksize(&own, 256 << 10);
    auto* host = new HostThread{start, argument};
    const int result = __real_pthread_create(thread, &own, host_thread, host);
    if (result) delete host;
    pthread_attr_destroy(&own);
    return result;
}
}

namespace uc {
void vita_log_open(const char* path) { g_log = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666); }
static void (*g_error_screen)(const std::string&);
void vita_set_error_screen(void (*show)(const std::string&)) { g_error_screen = show; }

[[noreturn]] static void die(const std::string& message) {
    static std::atomic<bool> dying{false};
    if (dying.exchange(true)) for (;;) sceKernelDelayThread(1000000);
    std::fprintf(stderr, "%s\n", message.c_str());
    trace_dump(stderr);
    std::fflush(stderr);
    if (g_exit_hook) g_exit_hook();
    if (g_error_screen) g_error_screen(message);   // stays until the player leaves
    sceKernelExitProcess(3);
    for (;;) {}
}
void set_exit_hook(void (*hook)()) { g_exit_hook = hook; }
void install_crash_handlers() {
    std::set_terminate([] {
        std::string message = "stopped by an unknown exception";
        try { if (const auto e = std::current_exception()) std::rethrow_exception(e); }
        catch (const std::exception& e) { message = std::string("uncaught exception: ") + e.what(); }
        catch (...) {}
        die(message);
    });
}
void fatal(const char* format, ...) {
    char text[512];
    std::va_list arguments; va_start(arguments, format); std::vsnprintf(text, sizeof text, format, arguments); va_end(arguments);
    die(std::string("fatal: ") + text);
}
void fatal_guest(uint32_t address, const char* what) {
    char text[256]; std::snprintf(text, sizeof text, "guest trap at %08X: %s %s", unsigned(address), what, symbol_name(address).c_str());
    die(text);
}
void crash_report_init(std::filesystem::path, std::function<std::string()>) {}
void crash_report_set_bundle(std::function<void(const std::filesystem::path&)>) {}
bool crash_report_write(std::string_view, const _CONTEXT*) noexcept { return false; }   // the system writes a core dump (ux0:data/*.psp2dmp) for a fault
void crash_guard_thread() {}

std::FILE* fopen_path(const std::filesystem::path& path, const char* mode) { return std::fopen(path.c_str(), mode); }
std::filesystem::path exe_path() { return "app0:/eboot.bin"; }
std::filesystem::path user_data_dir() { return kVitaData; }
unsigned long current_process_id() { return 1; }
unsigned long long thread_cpu_cycles() { return sceKernelGetProcessTimeWide() * 1000ull; }
bool open_folder(const std::filesystem::path&) { return false; }
const std::filesystem::path& diagnostic_directory() noexcept { static const std::filesystem::path none; return none; }
}
