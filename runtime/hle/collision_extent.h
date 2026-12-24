#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace collision_extent {
// One fixed table in this Vita replay. Registration wraps and removal leaves
// holes, so neither the insertion cursor nor the object count is a length.
constexpr uint32_t scene = 0x8044C69Cu, count = 1024, stride = 60, first = scene + 336;
struct Extent {
    std::atomic<uint32_t> high{0};
    bool seeded = false; // Only read and written on the serialized guest scan path.

    void activate(uint32_t address) {
        const uint32_t offset = address - first;
        if (offset >= count * stride) return;
        const uint32_t end = 1 + offset / stride;
        auto old = high.load(std::memory_order_relaxed);
        while (old < end && !high.compare_exchange_weak(old, end, std::memory_order_relaxed)) {}
    }

    uint32_t limit(const uint8_t* table) {
        if (!seeded) {
            for (uint32_t i = count; i; --i) {
                if (!table[(i - 1) * stride]) continue;
                activate(first + (i - 1) * stride);
                break;
            }
            seeded = true;
        }
        return high.load(std::memory_order_relaxed);
    }
};

// Raised by the instrumented registration code (tools/vita_slot_limit.py) and read by sdk_math.cpp: UC_VITA_COLLISION builds both.
inline Extent extent;

inline int mode() {
    static const int value = [] {
        const char* env = std::getenv("UC_VITA_SLOT_LIMIT");
        return env ? std::atoi(env) : 1;
    }();
    return value;
}

inline uint32_t begin(uint32_t base, const uint8_t* table) {
    return base == scene && (mode() == 1 || mode() == 2) ? extent.limit(table) : count;
}

// i is the next unvisited slot. A tail of N slots has N-1 back edges.
// Polling can schedule a guest that registers a triangle. Resume at exactly
// the next unvisited slot if this made previously empty space relevant.
template<class Poll>
inline bool resume(const uint8_t* table, uint32_t& i, uint32_t& end,
                   uint32_t& polls, Poll slow) {
    while (i < count) {
        end = extent.limit(table);
        if (i < end) return true;
        const uint32_t until = 2048 - (polls & 2047);
        const uint32_t left = count - 1 - i;
        const uint32_t next = until <= left ? i + until : count;
        if (mode() == 2) {
            for (uint32_t j = i; j < next; ++j) {
                if (!table[j * stride]) continue;
                std::fprintf(stderr, "[slot-limit] missed occupied slot %u, limit %u\n", j, end);
                std::abort();
            }
            static unsigned checks;
            if (++checks == 1 || checks % 10000 == 0)
                std::fprintf(stderr, "[slot-limit] verified %u empty ranges\n", checks);
        }
        polls += std::min(left, until);
        i = next;
        if (i == count) break;
        polls = slow(polls);
    }
    return false;
}
} // namespace collision_extent
