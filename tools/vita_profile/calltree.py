"""Exact call tree of the console's game thread from the samples of vita/profile.cpp.

Every sample holds the registers and the whole stack. It is unwound with the program's own exception tables (.ARM.exidx, .ARM.extab); a function
without an entry (the compiler leaves it out when nothing can throw) with the pushes at its start. The program must be the one that ran, not stripped.

  calltree.py PROGRAM samples.bin bench.log [--from 1200 --to 1440] [--ms MS] [--least 0.5] [--depth 40]
              [--top FUNCTION] [--callers FUNCTION] [--flat N] [--inclusive N]
"""
import argparse
import bisect
import collections
import re
import struct
import subprocess

MAGIC = 0x53504355


class Elf:
    def __init__(self, path):
        d = self.data = open(path, "rb").read()
        assert d[:4] == b"\x7fELF"
        off, = struct.unpack_from("<I", d, 32)
        size, count, names = struct.unpack_from("<HHH", d, 46)
        heads = [struct.unpack_from("<10I", d, off + i * size) for i in range(count)]
        strings = heads[names][4]
        self.sections = {}
        for h in heads:
            end = d.index(b"\0", strings + h[0])
            self.sections[d[strings + h[0]:end].decode()] = h
        symtab = self.sections[".symtab"]
        strtab = heads[symtab[6]][4]
        found = {}
        for at in range(symtab[4], symtab[4] + symtab[5], 16):
            name, value, _, info, _, section = struct.unpack_from("<IIIBBH", d, at)
            if info & 15 == 2 and section:
                found.setdefault(value & ~1, d[strtab + name:d.index(b"\0", strtab + name)].decode())
        self.functions = sorted(found.items())
        self.starts = [a for a, _ in self.functions]
        self.text = self.sections[".text"]
        table = self.sections[".ARM.exidx"]
        self.index = []
        for at in range(0, table[5], 8):
            first, second = struct.unpack_from("<II", d, table[4] + at)
            place = table[3] + at
            self.index.append((self.prel31(first, place), second, place + 4))
        self.index.sort()
        self.index_starts = [e[0] for e in self.index]

    @staticmethod
    def prel31(word, place):
        word &= 0x7FFFFFFF
        return (place + (word - 0x80000000 if word & 0x40000000 else word)) & 0xFFFFFFFE

    def word(self, address):
        for h in (self.sections[".ARM.extab"], self.sections[".ARM.exidx"], self.text):
            if h[3] <= address < h[3] + h[5]:
                return struct.unpack_from("<I", self.data, h[4] + address - h[3])[0]
        raise KeyError(hex(address))

    def half(self, address):
        return struct.unpack_from("<H", self.data, self.text[4] + address - self.text[3])[0]

    def in_text(self, address):
        return self.text[3] <= address < self.text[3] + self.text[5]

    def function(self, address):
        i = bisect.bisect_right(self.starts, address) - 1
        return self.functions[i] if i >= 0 else (0, "?")

    def is_return(self, value):
        address = value & ~1
        if not value & 1 or not self.in_text(address - 4):
            return False
        a, b = self.half(address - 4), self.half(address - 2)
        return (a & 0xF800) == 0xF000 and (b & 0xC000) == 0xC000 or (b & 0xFF87) == 0x4780

    def codes(self, address):
        """The unwind instructions of the function around address; None: no entry."""
        i = bisect.bisect_right(self.index_starts, address) - 1
        if i < 0:
            return None
        _, word, place = self.index[i]
        if word == 1:
            return None
        if word & 0x80000000:
            return [word >> 16 & 255, word >> 8 & 255, word & 255]
        at = self.prel31(word, place)
        first = self.word(at)
        if first & 0x80000000:
            kind = first >> 24 & 15
            if kind == 0:
                return [first >> 16 & 255, first >> 8 & 255, first & 255]
            more, codes = first >> 16 & 255, [first >> 8 & 255, first & 255]
        else:   # a personality routine, then the same as kind 1
            at += 4
            first = self.word(at)
            more, codes = first >> 24, [first >> 16 & 255, first >> 8 & 255, first & 255]
        for k in range(more):
            codes += struct.pack(">I", self.word(at + 4 + 4 * k))
        return codes


def expand_imm(a, b):   # Thumb modified immediate
    imm = (a >> 10 & 1) << 11 | (b >> 12 & 7) << 8 | b & 255
    if imm >> 10 == 0:
        low = imm & 255
        return [low, low << 16 | low, low << 24 | low << 8, low * 0x01010101][imm >> 8 & 3]
    value, turn = 0x80 | imm & 0x7F, imm >> 7
    return (value >> turn | value << 32 - turn) & 0xFFFFFFFF


def prologue(elf, start, pc):
    """(bytes from sp to the caller's sp, offset of lr or None) at pc, from the pushes and the stack adjustment at the function's start."""
    at, size, lr, seen = start, 0, None, 0
    while at < pc and seen < 40:
        a = elf.half(at)
        wide = a >> 11 in (0x1D, 0x1E, 0x1F)
        b = elf.half(at + 2) if wide else 0
        grow = 0
        if a >> 9 == 0x5A:                                   # push
            grow = 4 * bin(a & 0x1FF).count("1")
            if a & 0x100: lr = size + 4
        elif a == 0xE92D:                                    # push.w
            grow = 4 * bin(b).count("1")
            if b & 0x4000: lr = size + 4
        elif a == 0xF84D and b & 0xFFF == 0xD04:             # push.w, one register
            grow = 4
            if b >> 12 == 14: lr = size + 4
        elif a & 0xFFBF == 0xED2D and b & 0xE00 == 0xA00:    # vpush
            grow = 4 * (b & 255)
        elif a >> 7 == 0x161:                                # sub sp, #n
            grow = 4 * (a & 127)
        elif a & 0xFBEF == 0xF1AD and b >> 8 & 15 == 13:     # sub.w sp, sp, #n
            grow = expand_imm(a, b)
        elif a & 0xFBFF == 0xF2AD and b >> 8 & 15 == 13:     # subw
            grow = (a >> 10 & 1) << 11 | (b >> 12 & 7) << 8 | b & 255
        elif a >> 12 == 0xD or a >> 11 == 0x1C or a & 0xF500 == 0xB100 or a & 0xFF80 == 0x4700:   # a branch: the start is over
            break
        elif wide and a >> 11 == 0x1E and b & 0x8000:
            break
        size += grow
        at += 4 if wide else 2
        seen += 1
    return size, None if lr is None else size - lr


class Unwinder:
    def __init__(self, elf, slide):
        self.elf, self.slide = elf, slide
        self.how = collections.Counter()
        self.kept = {}

    def codes(self, address):
        start = self.elf.function(address)[0]
        if start not in self.kept:
            self.kept[start] = self.elf.codes(address)
        return self.kept[start]

    def run(self, registers, stack):
        """Functions from the innermost outwards, and whether the end of the stack was reached."""
        elf, r = self.elf, list(registers)
        base = r[13]

        def load(address):
            i = (address - base) >> 2
            if address & 3 or not 0 <= i < len(stack):
                raise IndexError
            return stack[i]
        chain, first = [], True
        for _ in range(400):
            pc = (r[15] & ~1) - self.slide
            if not elf.in_text(pc):
                if first:            # in the system: called from lr
                    chain.append("<system>")
                    if not elf.is_return(r[14] - self.slide):
                        return self.scan(chain, r, stack, base)
                    r[15] = r[14]; first = False
                    continue
                return chain, True   # the system started this thread
            look = pc if first else pc - 2
            start, name = elf.function(look)
            chain.append(name)
            sp, lr = r[13], r[14]
            codes = self.codes(look)
            try:
                size, saved = prologue(elf, start, look if first else 1 << 32)
                full, _ = prologue(elf, start, 1 << 32) if first else (size, saved)
                if codes is None or first and size < full:   # no entry, or stopped inside the prologue
                    self.how["prologue"] += 1
                    r[15] = load(sp + saved) if saved is not None else lr
                    if saved is None and not first:
                        return chain, False
                    r[13] = sp + size
                    if codes is None and saved is not None:
                        self.restore(r, start, sp, size, load)
                else:
                    self.how["table"] += 1
                    r[15] = 0
                    self.execute(codes, r, load)
                    if not r[15]:
                        r[15] = r[14]
            except IndexError:
                return chain, False
            if first and not elf.is_return(r[15] - self.slide) and elf.is_return(lr - self.slide):
                r[15], r[13] = lr, sp     # in an epilogue or a leaf
                self.how["lr"] += 1
            if r[15] == 0:
                return chain, True
            if elf.in_text((r[15] & ~1) - self.slide) and not elf.is_return(r[15] - self.slide):
                return chain, False
            first = False
        return chain, False

    def restore(self, r, start, sp, size, load):
        """r4-r11 of a push at the start of a function without a table entry: a later frame may need its r7 or r11."""
        a, b = self.elf.half(start), self.elf.half(start + 2)
        mask = b if a == 0xE92D else (a & 255) if a >> 9 == 0x5A else 0
        count = bin(b).count("1") if a == 0xE92D else bin(a & 0x1FF).count("1") if a >> 9 == 0x5A else 0
        at = sp + size - 4 * count
        for k in range(13):
            if mask >> k & 1:
                r[k] = load(at); at += 4

    def scan(self, chain, r, stack, base):
        """Stopped in the system without a usable lr: the first return address on the stack."""
        for i, w in enumerate(stack[:64]):
            if self.elf.is_return(w - self.slide):
                self.how["scan"] += 1
                r[15], r[13] = w, base + 4 * i + 4
                rest, whole = self.run([*r[:13], r[13], 0, w], stack[i + 1:])
                return chain + rest, whole
        return chain, False

    @staticmethod
    def execute(codes, r, load):
        sp, i = r[13], 0
        new_sp = None
        while i < len(codes):
            c = codes[i]; i += 1
            if c < 0x40: sp += (c << 2) + 4
            elif c < 0x80: sp -= ((c & 63) << 2) + 4
            elif c < 0x90:
                mask = (c & 15) << 8 | codes[i]; i += 1
                if not mask: raise IndexError
                for k in range(12):
                    if mask >> k & 1:
                        value = load(sp); sp += 4
                        if k + 4 == 13: new_sp = value
                        r[k + 4] = value
            elif c < 0xA0: sp = r[c & 15]
            elif c < 0xB0:
                for k in range(4, 5 + (c & 7)): r[k] = load(sp); sp += 4
                if c & 8: r[14] = load(sp); sp += 4
            elif c == 0xB0: break
            elif c == 0xB1:
                mask = codes[i]; i += 1
                for k in range(4):
                    if mask >> k & 1: r[k] = load(sp); sp += 4
            elif c == 0xB2:
                value = shift = 0
                while True:
                    value |= (codes[i] & 127) << shift; shift += 7; i += 1
                    if not codes[i - 1] & 128: break
                sp += 0x204 + (value << 2)
            elif c == 0xB3: sp += 8 * ((codes[i] & 15) + 1) + 4; i += 1
            elif 0xB8 <= c < 0xC0: sp += 8 * ((c & 7) + 1) + 4
            elif c in (0xC8, 0xC9): sp += 8 * ((codes[i] & 15) + 1); i += 1
            elif 0xD0 <= c < 0xD8: sp += 8 * ((c & 7) + 1)
            else: raise IndexError
        r[13] = sp if new_sp is None else new_sp


def samples(path):
    data = open(path, "rb").read()
    at = 0
    while at + 16 <= len(data):
        magic, words, retrace, _ = struct.unpack_from("<4I", data, at)
        if magic != MAGIC: raise SystemExit("not a sample at byte %d" % at)
        if at + 16 + words * 4 > len(data): break
        body = struct.unpack_from("<%dI" % words, data, at + 16)
        yield retrace, list(body[2:18]), body[24:]
        at += 16 + words * 4


class Node:
    def __init__(self): self.count = self.own = 0; self.below = {}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("program"); p.add_argument("samples"); p.add_argument("log")
    p.add_argument("--from", type=int, default=0, dest="first"); p.add_argument("--to", type=int, default=1 << 30)
    p.add_argument("--ms", type=float); p.add_argument("--least", type=float, default=.5); p.add_argument("--depth", type=int, default=60)
    p.add_argument("--top"); p.add_argument("--callers"); p.add_argument("--flat", type=int, default=0); p.add_argument("--inclusive", type=int, default=0)
    p.add_argument("--cxxfilt", default="arm-vita-eabi-c++filt")
    o = p.parse_args()
    elf = Elf(o.program)
    log = open(o.log, errors="replace").read()
    live = int(re.search(r"function vita_profile_start at (\w+)", log)[1], 16) & ~1
    slide = live - next(a for a, n in elf.functions if "vita_profile_start" in n)
    unwinder = Unwinder(elf, slide)
    chains, whole, waiting = [], 0, 0
    for retrace, registers, stack in samples(o.samples):
        if not o.first <= retrace <= o.to: continue
        chain, complete = unwinder.run(registers, stack)
        chains.append(chain); whole += complete
    every = sorted({n for c in chains for n in c})
    out = subprocess.run([o.cxxfilt], input="\n".join(every), capture_output=True, text=True, check=True).stdout.split("\n")
    short = {a: re.sub(r"^(void|bool|int) ", "", re.sub(r"\(anonymous namespace\)::", "", b)).split("(")[0][:60] for a, b in zip(every, out)}
    chains = [[short[n] for n in c] for c in chains]
    work = [c for c in chains if not any("handoff" in n or "idle" in n for n in c)]
    print("%d samples, %d of them working; unwound to the end %.1f%%; steps: %s" % (len(chains), len(work), 100 * whole / max(1, len(chains)), dict(unwinder.how)))
    ms = (o.ms or 100) / len(work)
    unit = "ms a frame" if o.ms else "% of the working time"

    def table(title, counts, n):
        print("\n%s (%s)" % (title, unit))
        for name, count in counts.most_common(n): print("%6.2f  %s" % (count * ms, name))
    if o.flat: table("OWN TIME", collections.Counter(c[0] for c in work), o.flat)
    if o.inclusive: table("WITH EVERYTHING BELOW", collections.Counter(n for c in work for n in set(c)), o.inclusive)
    if o.callers:
        table("CALLERS OF " + o.callers, collections.Counter(" < ".join(c[c.index(o.callers) + 1:][:4]) for c in work if o.callers in c), 30)
        return
    tree = Node()
    for c in work:
        c = c[::-1]
        if o.top:
            if o.top not in c: c = ["(outside %s)" % o.top] + c
            else: c = c[c.index(o.top):]
        c = [n for i, n in enumerate(c) if i == len(c) - 1 or not re.match(r"uc::(call_|invoke_hle|pacing_call)", n)]
        node = tree; node.count += 1
        for name in c: node = node.below.setdefault(name, Node()); node.count += 1
        node.own += 1

    def show(node, name, depth):
        if node.count * ms < o.least or depth > o.depth: return
        below = sorted(node.below.items(), key=lambda k: -k[1].count)
        while len(below) and not node.own and below[0][1].count == node.count:
            name += " > " + below[0][0].replace("fn_", ""); node = below[0][1]
            below = sorted(node.below.items(), key=lambda k: -k[1].count)
        print("%s%5.1f  %s%s" % ("  " * depth, node.count * ms, name, "   (own %.1f)" % (node.own * ms) if node.own * ms >= .3 else ""))
        for n, k in below: show(k, n, depth + 1)
    print("\nCALL TREE (%s, from %.1f)" % (unit, o.least)); show(tree, "game thread", 0)


if __name__ == "__main__":
    main()
