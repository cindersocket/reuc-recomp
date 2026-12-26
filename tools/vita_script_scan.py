"""Part of vita_actor_token.py. UC_VITA_SCRIPT_SCAN=0 off, 1 batches, 2 indexes, 3 (default) scans eight records with NEON.

Mode 2 targets the known 235-entry table in the unmodified Vita game image.
It reads an initial copy and verifies the skipped bytes on every hit.
"""
import argparse
import hashlib
from pathlib import Path

INDEX = """
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
namespace {
struct ScriptTable {
    static constexpr unsigned count = 235;
#if defined(__ARM_NEON)
    // Read only the bounded table. A match or a null handler anywhere
    // in the block returns control to the ordered scalar scan.
    static unsigned blocks(const uint8_t* table, uint32_t key, unsigned limit) {
        const auto* p = reinterpret_cast<const uint32_t*>(table);
        const auto wanted = vdupq_n_u32(__builtin_bswap32(key));
        unsigned n = 0;
        while (n + 8 <= limit && n + 8 < count) {
            const auto a = vld3q_u32(p);
            const auto b = vld3q_u32(p + 12);
            const auto matches = vorrq_u32(vceqq_u32(a.val[0], wanted), vceqq_u32(b.val[0], wanted));
            const auto sentinel = vceqq_u32(vminq_u32(a.val[1], b.val[1]), vdupq_n_u32(0));
            const auto stop = vorrq_u32(matches, sentinel);
            const auto either = vorr_u32(vget_low_u32(stop), vget_high_u32(stop));
            uint32_t next;
            std::memcpy(&next, p + 25, 4);
            if (!next || vget_lane_u32(vpmax_u32(either, either), 0)) break;
            p += 24;
            n += 8;
        }
        return n;
    }
#endif
    unsigned char snapshot[count * 12];
    uint8_t slots[512]{}; // one-based offsets, zero ends a probe
    uint32_t keys[count];
    static unsigned hash(uint32_t k) { return (k * 0x9e3779b1u) >> 23; }
    explicit ScriptTable(const uint8_t* p) {
        std::memcpy(snapshot, p, sizeof snapshot);
        for (unsigned i = 0; i < count; ++i) {
            uint32_t word, handler;
            std::memcpy(&word, snapshot + i * 12, 4);
            std::memcpy(&handler, snapshot + i * 12 + 4, 4);
            if (!handler) break;
            keys[i] = __builtin_bswap32(word);
            auto pos = hash(keys[i]);
            while (slots[pos] && keys[slots[pos]-1] != keys[i]) pos = (pos + 1) & 511;
            if (!slots[pos]) slots[pos] = uint8_t(i + 1);
        }
    }
    unsigned lookup(const uint8_t* p, uint32_t key, unsigned limit) const {
        for (auto pos = hash(key); slots[pos]; pos = (pos + 1) & 511) {
            const unsigned i = slots[pos]-1;
            if (keys[i] != key) continue;
            // A changed earlier key or sentinel can steal a match. Only
            // skip a prefix that is still identical, through the next handler.
            const auto n = i < limit ? i : limit;
            return n && !std::memcmp(snapshot, p, n * 12 + 8) ? n : 0;
        }
        return 0;
    }
};
}
"""

BODY = """
  // At 77CFC the current record has already passed its non-null test and poll.
  // Each skipped mismatch needs a non-null successor and one ordinary poll.
  if (script_scan) {
    const unsigned limit = 2047u - (c.poll_count & 2047u);
    const auto owner = l.r[25];
    const auto index = ppcv::rd32(l, owner, owner + 132u);
    const auto arg = owner + 60u * index;
    const auto key = ppcv::rd32(l, arg, arg + 140u);
    unsigned n = 0;
    if (script_scan >= 2 && l.r[3] == 0x803D9D38u && l.r[7] == l.r[3] && !l.r[10]) {
      const auto* table = ppcv::hp(l, l.r[3], l.r[3]);
      if (script_scan == 2) {
        static const ScriptTable index_cache(table);
        n = index_cache.lookup(table, key, limit);
      }
#if defined(__ARM_NEON)
      if (script_scan == 3) n = ScriptTable::blocks(table, key, limit);
#endif
    }
    while (n < limit) {
      const auto record = l.r[3] + n * 12u;
      if (ppcv::rd32(l, record, record) == key) break;
      const auto next = l.r[7] + (n + 1u) * 12u;
      if (!ppcv::rd32(l, next, next + 4u)) break;
      ++n;
    }
    // The original iteration rewrites r0, r4, r5, r8 and CR0 before
    // any observable use. Leave the match or final miss to that path.
    c.poll_count += n;
    l.r[3] += n * 12u;
    l.r[6] += n * 12u;
    l.r[7] += n * 12u;
    l.r[10] += n;
  }
"""


def generate(path):
    s = path.read_text()
    start = s.index('void fn_80077408(')
    body = s[start:s.index('\n}', start) + 2]
    if hashlib.sha256(body.encode()).hexdigest() != 'e629e5f068bbe3e154de556b4b7005456aeb9e1e3c801c534284dc1d343d5f40':
        raise ValueError('script function changed, inspect the loop before batching')
    label = 'L_80077CFC:;'
    if s.count(label) != 1:
        raise ValueError('unexpected lookup loop')
    switch = """
  static const int script_scan = [] {
    const char* text = std::getenv("UC_VITA_SCRIPT_SCAN");
    return text ? (text[0] >= '1' && text[0] <= '3' && !text[1] ? text[0] - '0' : 0) : 3;
  }();
"""
    return '#include <cstdlib>\n#include <cstdint>\n' + INDEX + s.replace(label, label + switch + BODY)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    code = generate(args.source)
    with args.output.open('x') as output:
        output.write(code)
