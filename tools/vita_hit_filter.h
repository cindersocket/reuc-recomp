// The four getters in 8003E534 return constant pairs. For mask bit 16 the
// leaf accepts them all. Keep the writes that survive in guest stack memory.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#if !defined(UC_GX_STREAM) || defined(UC_TRACE) || defined(UC_TRACE_MEM)
#error The collision filter needs an untraced Vita stream translation
#endif

namespace hit_filter {
inline int mode() {
    static const int value = [] {
        const char* arg = std::getenv("UC_VITA_HIT_FILTER");
        return arg ? std::atoi(arg) : 1;
    }();
    return value;
}

struct Match {
    uint32_t method, kind, flags, owner, polls;
};

template<class Local>
inline bool match(Local& l, Match& m) {
    auto& c = l.g;
    // Defer slow polls, startup, invalid handles and unusual queries to the original.
    if ((c.poll_count & 2047u) >= 2032u || !l.r[6] || l.r[5] >= 4092 ||
        (l.r[4] && l.r[0] >= 4092) || !ppcv::rd8(l, l.r[13], l.r[13] - 27751)) return false;
    const auto sp = l.r[31];
    const auto aliases = [sp](uint32_t p) { return p - (sp - 19) < 67; };
    auto read = [&](uint32_t p) { return ppcv::rd32(l, p, p); };
    constexpr uint32_t slots = 0x804421BCu + 8;
    const auto a = slots + 8 * l.r[5];
    const auto b = slots + 8 * l.r[0];
    if (sp - (slots - 47) < 4092 * 8 + 63 || read(a) != l.r[6]) return false;
    if (l.r[4]) {
        if (read(b) != l.r[4]) return false;
        m.owner = read(b + 4);
        if (read(a + 4) == m.owner) return false;
    }
    const auto mask = l.r[26] + 8;
    if (aliases(mask) || read(mask) != 0x10000 || aliases(l.r[27])) return false;
    const auto object = read(l.r[27]) - 8;
    if (aliases(object + 16)) return false;
    const auto entry = read(object + 16) + 8;
    if (aliases(entry)) return false;
    m.method = read(entry);
    switch (m.method) {
    case 0x8003EE28: m.kind = 1; m.flags = 0x00400000; break;
    case 0x800D8910: m.kind = 8; m.flags = 0xE0000002; break;
    case 0x80079874: m.kind = 4; m.flags = 0xC8000001; break;
    case 0x8003EEC8: m.kind = 1; m.flags = 0; break;
    default: return false;
    }
    m.polls = c.poll_count + 16;
    return true;
}

template<class Local>
inline void apply(Local& l, const Match& m) {
    auto& c = l.g;
    const auto sp = l.r[31];
    auto save = [&](int offset, uint32_t v) { ppcv::wr32<1>(l, sp, sp + offset, v); };
    save(-16, sp);
    save(4, l.r[4] ? 0x8003E66C : 0x8003E648);
    save(-8, m.kind);
    save(-4, m.flags);
    save(40, m.kind);
    save(44, m.flags);
    if (l.r[4]) l.r[25] = m.owner;
    l.r[12] = l.ctr = m.method;
    Of(1) Op(1)
    c.lr = 0x8003E6B0;
    c.poll_count = m.polls;
    c.r[0] = 0;
    c.r[3] = l.r[3] = 0;
    c.r[4] = l.r[4] = c.r[5] = 0x10000;
    c.r[6] = m.flags & 0xFFFF0000;
    c.r[7] = 16;
    c.cr[0] = 4 | c.xer_so;
    l.r[0] = 1;
}

template<class Local>
inline void verify(Local& l, const Match& m) {
    auto& c = l.g;
    const auto sp = l.r[31];
    auto word = [&](int offset) { return ppcv::rd32(l, sp, sp + offset); };
    const bool second = word(32) != 0;
    if (word(-16) != sp || word(4) != (second ? 0x8003E66Cu : 0x8003E648u) ||
        word(-8) != m.kind || word(-4) != m.flags || word(40) != m.kind || word(44) != m.flags ||
        (second && l.r[25] != m.owner) || l.r[12] != m.method || l.ctr != m.method ||
        c.lr != 0x8003E6B0 || c.poll_count != m.polls || c.r[0] ||
        c.r[3] || l.r[3] || c.r[4] != 0x10000 || l.r[4] != 0x10000 || c.r[5] != 0x10000 ||
        c.r[6] != (m.flags & 0xFFFF0000) || c.r[7] != 16 || c.cr[0] != (4 | c.xer_so) || l.r[0] != 1) {
        std::fprintf(stderr, "[hit-filter] mismatch at %08x, stack %08x\n", m.method, sp);
        std::abort();
    }
    static std::atomic<unsigned> count{};
    const unsigned n = ++count;
    if (n == 1 || n % 100000 == 0) std::fprintf(stderr, "[hit-filter] %u verified\n", n);
}
} // namespace hit_filter
