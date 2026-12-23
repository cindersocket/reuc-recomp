// Profile-guided builds (UC_VITA_PGO=generate, scripts/vita/pgo.sh): the branch counters of every source file, written as one stream that `gcov-tool merge-stream` splits.
// The console's libgcov has no file support, so the counters are found through their section and written here.
#include "profile.h"
#ifdef UC_PGO_GENERATE
#include <cstdio>
#include <cstdlib>
struct gcov_info;
extern "C" {
extern const gcov_info* const __start_gcov_info[];
extern const gcov_info* const __stop_gcov_info[];
void __gcov_info_to_gcda(const gcov_info*, void (*filename)(const char*, void*), void (*dump)(const void*, unsigned, void*), void* (*allocate)(unsigned, void*), void* arg);
void __gcov_filename_to_gcfn(const char* name, void (*dump)(const void*, unsigned, void*), void* arg);
}
namespace {
void dump(const void* data, unsigned size, void* file) { std::fwrite(data, 1, size, static_cast<FILE*>(file)); }
void filename(const char* name, void* file) { __gcov_filename_to_gcfn(name, dump, file); }
void* allocate(unsigned size, void*) { return std::malloc(size); }
}
void uc::vita_pgo_write(const char* path) {
    FILE* file = std::fopen(path, "wb");
    if (!file) { std::fprintf(stderr, "[pgo] cannot write %s\n", path); return; }
    unsigned count = 0;
    for (const auto* info = __start_gcov_info; info != __stop_gcov_info; ++info, ++count) __gcov_info_to_gcda(*info, filename, dump, allocate, file);
    const bool failed = std::ferror(file);
    if (std::fclose(file) || failed) std::fprintf(stderr, "[pgo] writing %s failed\n", path);
    else std::fprintf(stderr, "[pgo] %u source files written to %s\n", count, path);
}
#else
void uc::vita_pgo_write(const char*) {}
#endif
