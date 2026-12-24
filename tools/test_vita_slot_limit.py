"""Differential checks of collision traversal at every guest poll alignment."""

import os
from pathlib import Path
import subprocess
import tempfile


HARNESS = r"""
#include "collision_extent.h"
#include <cassert>
#include <array>
#include <vector>
using namespace collision_extent;

struct Result {
    uint32_t polls;
    std::vector<uint32_t> visited, switches;
    bool operator==(const Result&) const = default;
};

Result scan(bool bounded, uint32_t initial, uint32_t polls, unsigned action) {
    static std::array<uint8_t, count*stride> flags;
    flags.fill(0);
    extent.high.store(0);
    extent.seeded = false;
    if (initial) flags[(initial - 1)*stride] = 1;
    uint32_t end = bounded ? begin(scene, flags.data()) : count;
    assert(end == (bounded ? initial : count));
    Result result{polls, {}, {}};
    auto enable = [&](uint32_t slot) {
        flags[slot*stride] = 1;
        if (bounded) extent.activate(first + slot*stride);
    };
    auto slow = [&](uint32_t value) {
        result.switches.push_back(value);
        if (result.switches.size() == 1) {
            if (action == 1) enable(1023);
            if (action == 2) enable(512);
            if (action == 3) { enable(0); enable(767); }
        }
        // Guest work inside the interrupt can cause another slow poll.
        return value + (action == 3 ? 2000 : 0);
    };
    for (uint32_t i = 0; i < count; ++i) {
        if (bounded && i >= end && !resume(flags.data(), i, end, result.polls, slow)) break;
        if (flags[i*stride]) {
            result.visited.push_back(i);
            if (action == 4 && i < 768) enable(768);
        }
        if (i + 1 < count && !(++result.polls & 2047)) result.polls = slow(result.polls);
    }
    return result;
}

int main() {
    assert(begin(scene+4, nullptr) == count);
    extent.activate(first-1);
    extent.activate(first+count*stride);
    assert(extent.high.load() == 0);
    extent.activate(first+812*stride);
    extent.activate(first+stride);
    assert(extent.high.load() == 813);
    std::array<uint8_t, count*stride> empty{};
    assert(begin(scene, empty.data()) == 813);
    for (uint32_t start : {0u, 1u, 64u, 1023u, 1024u}) {
        for (unsigned action = 0; action < 5; ++action) {
            for (uint32_t offset = 0; offset < 2048; ++offset) {
                auto poll = 0xfffff800u + offset;
                assert(scan(false, start, poll, action) == scan(true, start, poll, action));
            }
        }
    }
}
"""


def test_slot_limit():
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'slots'
        headers = Path(__file__).resolve().parents[1] / 'runtime/hle'
        subprocess.run(['c++', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-I', headers, '-x', 'c++', '-', '-o', exe],
                       input=HARNESS, text=True, check=True)
        for mode in ('1', '2'):
            subprocess.run([exe], check=True, env=dict(os.environ, UC_VITA_SLOT_LIMIT=mode))


if __name__ == '__main__':
    test_slot_limit()
