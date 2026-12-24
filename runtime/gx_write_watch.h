#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include "rollback_memory.h"

namespace gx {
// Guest write barrier. Every guest store (and every native bulk write into guest RAM) records the current epoch in its 4 KiB page, so a cache
// holding a copy of guest memory can skip re-reading it when no store touched the pages since it last verified them. Written only by the thread
// holding the guest baton; the native code that reads it runs on that thread too, while no guest code executes.
inline constexpr uint32_t kWatchPages = 1u << 18;   // 1 GiB of guest address space / 4 KiB
#ifdef UC_GX_STREAM
using Epoch = std::atomic<uint32_t>;   // the thread that reads the stream takes stamps and reads the marks while the guest runs
#else
using Epoch = uint32_t;
#endif
inline Epoch write_epoch{2};
inline Epoch page_epoch[kWatchPages];
inline uint32_t watch_resets = 0;   // watch_reset() calls; for the caches' thread

// With the raw command stream (UC_GX_STREAM) stores by the processor mark nothing: as on the console, the graphics chip sees them only after the game has flushed the range
// from the processor's cache (DCFlushRange, DCStoreRange), and that call marks it. Data that does not go through the cache is marked by its writer: note_device_write.
#ifdef UC_GX_STREAM
inline void note_write(uint32_t) {}
inline void note_write_range(uint32_t, size_t) {}
#else
inline void note_write(uint32_t address) { page_epoch[(address & 0x3FFFFFFFu) >> 12] = write_epoch; uc::rollback_note_write(address); }
inline void note_device_write(uint32_t address, size_t size);
inline void note_write_range(uint32_t address, size_t size) { note_device_write(address,size); }
#endif
// A disc read, a transfer out of the locked cache, a recorded display list, a cache flush.
inline void note_device_write(uint32_t address, size_t size) {
    if (!size) return;
    uc::rollback_note_range(address,size);
    const uint64_t first = (address & 0x3FFFFFFFu) >> 12, last = ((address & 0x3FFFFFFFu) + uint64_t(size) - 1) >> 12;
#ifdef UC_GX_STREAM
    // Either the stamp of a reader comes after the last look at the epoch, and then it sees the bytes that were written before this call, or the look finds the new epoch and marks the pages with it.
    for (uint32_t seen = write_epoch, now;; seen = now) {
        for (uint64_t page = first; page <= last && page < kWatchPages; ++page) page_epoch[page] = seen;
        if ((now = write_epoch) == seen) return;
    }
#else
    if (first == last) { page_epoch[first] = write_epoch; return; }
    for (uint64_t page = first; page <= last && page < kWatchPages; ++page) page_epoch[page] = write_epoch;
#endif
}
// "Verified now": every store after this call gets a larger epoch than the returned stamp. Take it before reading the bytes: the guest may run meanwhile (UC_GX_STREAM).
inline uint32_t watch_stamp() { return write_epoch++; }
inline bool written_since(uint32_t address, size_t size, uint32_t stamp) {
    if (!size) return false;
    const uint64_t first = (address & 0x3FFFFFFFu) >> 12, last = ((address & 0x3FFFFFFFu) + uint64_t(size) - 1) >> 12;
#ifdef UC_GX_STREAM   // the reader learns of a write through the queue that hands it the commands, and that orders the marks too: no barrier for every page
    for (uint64_t page = first; page <= last; ++page) if (page >= kWatchPages || page_epoch[page].load(std::memory_order_relaxed) > stamp) return true;
#else
    for (uint64_t page = first; page <= last; ++page) if (page >= kWatchPages || page_epoch[page] > stamp) return true;
#endif
    return false;
}
// The epoch counter is 32 bit; callers drop their stamps and call this long before it wraps.
inline bool watch_exhausted() { return write_epoch > 0xF0000000u; }
inline void watch_reset() { for (auto& epoch : page_epoch) epoch = 0; write_epoch = 2; ++watch_resets; }
}
