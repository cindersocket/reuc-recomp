"""Emit a private Vita shard with the collision owner and mask checks fused.

UC_VITA_HIT_FILTER selects original (0), native (1, the default), or verify (2).
"""

import argparse
import hashlib
from pathlib import Path


def verify(source, name, expected):
    """The replaced code is known by its hash: another translation has to be reviewed first."""
    begin = source.index(f'void fn_{name}(')
    body = source[begin:source.index('\n}', begin) + 2]
    if hashlib.sha256(body.encode()).hexdigest() != expected:
        raise ValueError(f'{name} changed, review the live registers and stack effects')


EXPECTED = (
    (1, '8003E534', '8a9684788b6cc3966a2e2e9525d6629d2c53410e07f2e747ec98047168d0ddd1'),
    (2, '8003F1D4', '34431797d26897f56c7658b03fa961cf2249d69eba7033d0940ee6144df58686'),
    (2, '8003F23C', '7c3bb25ba6a5e3bbf436e97a7d7a340a49796c77fdedcadf54ec4a0378e6ad80'),
    (2, '8003F2FC', '439163ebb62236f9fadfa5c024d7b32e258d304f8b463be8558026d0932f5d80'),
    (1, '8003EE28', '2d1c705117aaf903d2d0b40d6c2f838c7755fc925d34fd36d4203d33b0ae9d02'),
    (1, '8003EEC8', '2893152cef255068283942bfe1991c9790e1069da0c2ba0c760c58c4cbb48314'),
    (9, '80079874', '484906cacd72f364f7efa260ab5de51bef4f81be4bb4f4c1342365480f350829'),
    (18, '800D8910', '1bdadab4b7f354bd058c5595d6cdc1cb2aa8311efa4f2e69a958acfb2b458272'),
)


def generate(path):
    src = path.read_text()
    for shard, addr, digest in EXPECTED:
        verify(src if shard == 1 else (path.parent / f'game_{shard:03}.cpp').read_text(), addr, digest)
    start = src.index('  /*8003E5F4*/')
    end = src.index('  /*8003E6B8*/', start)
    block = """
  {
    hit_filter::Match m;
    const int mode = hit_filter::mode();
    const bool eligible = mode && hit_filter::match(l, m);
    if (eligible && mode == 1) {
      hit_filter::apply(l, m);
    } else {
""" + src[start:end] + """
      if (eligible && mode == 2) hit_filter::verify(l, m);
    }
  }
"""
    header = Path(__file__).with_suffix('.h').read_text()
    return (src[:start] + block + src[end:]).replace('#include "leaf_inline.h"', '#include "leaf_inline.h"\n' + header)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('shard', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    source = generate(args.shard)
    with args.output.open('x') as output:
        output.write(source)
