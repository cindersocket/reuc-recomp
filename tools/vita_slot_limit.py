"""Track every slot activation in the private Vita collision shard.

Build this copy of game_003.cpp and sdk_math.cpp with UC_VITA_SLOT_LIMIT
defined. The runtime switch defaults to 1. Set 2 to verify or 0 to turn it off.
"""

import argparse
import hashlib
from pathlib import Path


def generate(path):
    source = path.read_text()
    if hashlib.sha256(source.encode()).hexdigest() != '33c9aa3f19787ef3f8e35ad659cc1549648601dad2a883f6425813ebd52cfa39':
        raise ValueError("game_003.cpp changed, review all stores to collision slot flags")
    header = """
#if !defined(UC_VITA_SLOT_LIMIT) || !defined(UC_GX_STREAM) || defined(UC_TRACE_MEM)
#error Expected the private Vita stream collision build
#endif
#include "hle/collision_extent.h"
"""
    source = source.replace('#include "leaf_inline.h"', '#include "leaf_inline.h"\n' + header)
    # The first two stores create a pair. The other eight re-enable by ID.
    writes = [(0x80045448, 4, 3, 336), (0x8004555C, 5, 4, 336)]
    writes.extend((0x8004587C + 16 * i, 5, 3, 336 + 60 * i) for i in range(8))
    for pc, value, base, offset in writes:
        store = f'  /*{pc:08X}*/ {{ ppcv::op_stb(l, {value}, {base}, {offset}); }}'
        if source.count(store) != 1:
            raise ValueError(f'missing slot activation at {pc:08X}')
        source = source.replace(store, store + f'\n  collision_extent::extent.activate(l.r[{base}] + {offset});')
    return source


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('input', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    result = generate(args.input)
    with args.output.open('x') as dest:
        dest.write(result)
