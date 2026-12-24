"""Build private game_003.cpp with triangle batching for 80045B20.

Pass --slot-limit to retain the independent loose triangle high-water mark.
UC_VITA_TREE_BATCH 0 is off, 1 (default) runs, 2 verifies. UC_VITA_TREE_TYPES
is a bit mask of segment (1), sphere (2) and box (4), all by default.
"""
import argparse
import hashlib
from pathlib import Path


def verify(source, name, expected):
    begin = source.index(f'void fn_{name}(')
    body = source[begin:source.index('\n}', begin) + 2]
    if hashlib.sha256(body.encode()).hexdigest() != expected:
        raise ValueError(f'{name} changed, review the live registers and stack effects')


HEADER = r"""
#if !defined(UC_GX_STREAM) || defined(UC_TRACE) || defined(UC_TRACE_MEM)
#error Tree batching needs an untraced Vita stream translation
#endif
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "hle/tree_batch.h"
namespace tree_batch {
inline int mode() {
    static const int value = [] {
        if (std::getenv("UC_COLLISION_OFF")) return 0;
        const char* s = std::getenv("UC_VITA_TREE_BATCH");
        if (!s) return 1;
        return (s[0] == '1' || s[0] == '2') && !s[1] ? s[0]-'0' : 0;
    }();
    return value;
}

inline unsigned kinds() {
    static const unsigned mask = [] {
        const char* s = std::getenv("UC_VITA_TREE_TYPES");
        if (!s) return 7u;
        return s[0] >= '0' && s[0] <= '7' && !s[1] ? unsigned(s[0] - '0') : 0u;
    }();
    return mask;
}

struct Prediction : collision::TreeCheck {
    uint32_t remaining = 0, last_poll;

    void check(ppc::Ctx& c) {
        if (!remaining) return;
        --remaining;
        // The sphere callback can return zero after a hit. A rejected bound
        // also leaves the distance squared in f1 on the direct return path.
        if (c.r[3] || (kind && !(c.f[1] > radius2)) || c.poll_count + remaining != last_poll ||
            (!remaining && std::memcmp(expected, ppc::hp(c, address), size))) {
            std::fprintf(stderr, "[tree-batch] type %u wrong miss, poll or scratch at %u f1=%g r2=%g\n",
                         1u << kind, c.poll_count, c.f[1], double(radius2));
            std::abort();
        }
        static std::atomic<unsigned> total[3]{};
        const auto n = total[kind].fetch_add(1, std::memory_order_relaxed) + 1;
        if (n == 1 || n % 100000 == 0)
            std::fprintf(stderr, "[tree-batch] type %u %u verified misses\n", 1u << kind, n);
    }
};
}
"""

SCAN = r"""
  // r0 holds the bound loaded before the poll. After a slow poll, let
  // the original callback run once so a changed table gets reloaded.
  if (tree_mode && !prediction.remaining && (c.poll_count & 2047u) &&
      l.r[0] - l.r[31] > 1 && l.r[1] == c.r[1]) {
    const auto n = collision::tree_misses(c, l.r[23], l.r[25], l.r[26],
                                          l.r[21], l.r[30], l.r[0] - l.r[31],
                                          tree_batch::kinds(), tree_mode == 2 ? &prediction : nullptr);
    if (tree_mode == 1) {
        c.poll_count += n;
        l.r[21] += 4*n;
        l.r[31] += n;
    } else if (n) {
        // In verify mode the original callbacks run on their original bytes.
        prediction.remaining = n;
        prediction.last_poll = c.poll_count + n - 1;
    }
  }
"""


def generate(path, slot_limit=False):
    if slot_limit:
        import vita_slot_limit
        source = vita_slot_limit.generate(path)
    else:
        source = path.read_text()
    verify(source, '80045B20', '7283e66856193ae3dd112368339fe5bc30b32262815ad2bfc65d7e59dca78da9')
    queries = (path.parent / 'game_027.cpp').read_text()
    verify(queries, '80125788', 'f30cf65d50c79abaacb3ef791cc990ebc49397a943912fea3f119aa388125b13')
    verify(queries, '80124BEC', '8077513b8438fb00c57fa2290e5a1397b981f51e8b01df983d91f1f7fb158433')
    verify((path.parent / 'game_031.cpp').read_text(), '80147C78',
           'e1ede4bf949c19afdfdd729ec31317328f42e1bd541713052630e7a70ecba926')
    verify((path.parent / 'game_036.cpp').read_text(), '80187018',
           'd67f286af8a5751bca15c7eb866dc52a0b9e65e29b8f09251195261257b238a4')
    verify((path.parent / 'game_038.cpp').read_text(), '80197AC8',
           'ff1fbfaca1c7b17ae11993ef8110a5f807fe53749a845277ace823ddbf9022dc')
    for marker, extra in (
        ('#include "leaf_inline.h"', HEADER),
        ('UC_ENTER(0x80045B20u);', '\n  const int tree_mode = tree_batch::mode();\n  tree_batch::Prediction prediction;'),
        ('L_80045BDC:;', SCAN),
    ):
        if source.count(marker) != 1:
            raise ValueError(f'unexpected generated marker {marker}')
        source = source.replace(marker, marker + extra)
    end = '  /*80045C1C*/'
    if source.count(end) != 1:
        raise ValueError('unexpected callback return')
    return source.replace(end, '  if (tree_mode == 2) prediction.check(c);\n' + end)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--slot-limit', action='store_true')
    parser.add_argument('input', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    patched = generate(args.input, args.slot_limit)
    with args.output.open('x') as dest:
        dest.write(patched)
