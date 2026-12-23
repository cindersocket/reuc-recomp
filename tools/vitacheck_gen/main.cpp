// Writes a C++ file with random PowerPC functions translated twice, by the normal emitter and by the Vita one (translator --target vita). tests/test_ppc_vita.cpp runs
// both on the same registers and memory and compares what they leave. Every function has a shape (the way it is entered, left, or keeps registers), printed with a failure.
// The program is also translated in a second layout: the register moves of each function must not depend on the order of the functions.
// The Vita translation also goes through the options of the real build: `likely` lines for some calls through pointers (the function that is called, or any other one), and small
// functions merged into their callers (translator/merge_small.h).
// usage: vitacheck_gen <out.cpp> [seed] [off,off,...] [parts]   parts: write exactly this many part files, for a build that must know their names   off switches one class of programs off, to see past a known fault: tail-reads tail-full (native code that reads preserved
// registers, reached by a tail jump or fall-through), cr-indirect (CR2-CR4 across calls through pointers). On switches drop assumptions of the mode: leaky-pointers,
// leaky-after-epilogue, ps1-args. wide leaves out doubles in single-only code, only-halves keeps just the psq_st and double shapes (a small
// program that can be compiled with optimisation).
#include "dol_builder.h"
#include "ppc/insn.h"
#include "ppc/isa.h"
#include "ppc_enc.h"
#include "translator/emit_vita.h"
#include "translator/merge_small.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>

namespace {
std::mt19937 rng;
int below(int n) { return int(rng() % unsigned(n)); }
template <class T> T pick(std::initializer_list<T> l) { return *(l.begin() + below(int(l.size()))); }

std::map<std::string, const ppc::OpInfo*> ops;
uint32_t word(const char* name, uint32_t fields, bool rc = false) {
    const ppc::OpInfo* op = ops.at(name);
    return uint32_t(op->primary) << 26 | (op->sub == ppc::Sub::N ? 0u : uint32_t(op->xo) << 1) | fields | (rc ? 1u : 0u);
}
uint32_t f(int t, int a = 0, int b = 0, int c = 0) { return uint32_t(t) << 21 | uint32_t(a) << 16 | uint32_t(b) << 11 | uint32_t(c) << 6; }

// The functions keep to the calling convention, as compiled code does and as the Vita mode expects: a callee reads only its arguments (r3-r10, f1-f8), preserves r14-r31,
// f14-f31 and cr2-cr4 (but some leaves change r20 or f16 on one of their paths, like some functions of the game), and sets its results (r3, r4, f1); after a call the caller reads only those before it writes a register again.
// Registers: r28 and r29 (a leaf: r11 and r12) point into the data area, r27 (r10) is a small index, r13 a constant; the others hold anything. f0-f7 and f14-f19 hold
// single-precision values (the compiler never computes with a double as if it were a single), f8-f13 and f20-f25 doubles.
enum Level { Leaf, Middle, Root } level = Root;
// the preserved registers the current function (not a leaf) may use: all of r14-r31 and f14-f25, or what a partial prologue saves
std::vector<int> gprs, sgls, dbls;
bool cr_saved = false;   // the function saves CR2-CR4 and may use them
void all_registers() { gprs.clear(); sgls.clear(); dbls.clear(); cr_saved = false; for (int r = 14; r < 26; ++r) gprs.push_back(r); for (int r = 14; r < 20; ++r) sgls.push_back(r); for (int r = 20; r < 26; ++r) dbls.push_back(r); }
int banned = -1;         // a register the current code keeps for itself
int any() {
    for (;;) {
        int v;
        if (level == Leaf) { const int r = below(8); v = r ? r + 2 : 0; }
        else { const int r = below(11 + int(gprs.size())); v = r == 0 ? 0 : r < 11 ? r + 2 : gprs[size_t(r - 11)]; }   // 0, 3-12, preserved
        if (v != banned) return v;
    }
}
int ptr() { return level == Leaf ? pick({11, 12}) : pick({28, 29}); }
int index() { return level == Leaf ? 10 : 27; }
int sgl() { if (level == Leaf) return below(8); const int r = below(8 + int(sgls.size())); return r < 8 ? r : sgls[size_t(r - 8)]; }
int dbl() { if (level == Leaf) return below(6) + 8; const int r = below(6 + int(dbls.size())); return r < 6 ? r + 8 : dbls[size_t(r - 6)]; }
int crf() { return level == Root || cr_saved ? below(8) : pick({0, 1, 5, 6, 7}); }
int crb() { return 4 * crf() + below(4); }

bool saved_all(int from) { for (int r = from; r < 32; ++r) if (r != 27 && r != 28 && r != 29 && std::find(gprs.begin(), gprs.end(), r) == gprs.end()) return false; return true; }

uint32_t random_op() {
    const bool rc = below(4) == 0;
    const int d4 = 4 * below(60);
    switch (below(20)) {
        case 0: return word(pick({"addi", "addis", "addic", "addic_", "subfic", "mulli"}), f(any(), any()) | uint32_t(below(65536)));
        case 1: return word(pick({"ori", "oris", "xori", "xoris", "andi_", "andis_"}), f(any(), any()) | uint32_t(below(65536)));
        case 2: return word(pick({"add", "subf", "addc", "subfc", "adde", "subfe", "mullw", "mulhw", "mulhwu", "divw", "divwu"}), f(any(), any(), any()), rc);
        case 3: return word(pick({"addze", "addme", "subfze", "subfme", "neg"}), f(any(), any()), rc);
        case 4: return word(pick({"and", "andc", "or", "orc", "xor", "nor", "nand", "eqv", "slw", "srw", "sraw"}), f(any(), any(), any()), rc);
        case 5: return below(2) ? word("srawi", f(any(), any(), below(32)), rc) : word(pick({"cntlzw", "extsb", "extsh"}), f(any(), any()), rc);
        case 6: return word(pick({"rlwinm", "rlwimi", "rlwnm"}), f(any(), any(), any(), below(32)) | uint32_t(below(32)) << 1, rc);
        case 7: return word(pick({"cmpi", "cmpli"}), f(crf() << 2, any()) | uint32_t(below(65536)));
        case 8: return word(pick({"cmp", "cmpl"}), f(crf() << 2, any(), any()));
        case 9: return word(pick({"crand", "crandc", "cror", "crorc", "crxor", "crnand", "crnor", "creqv"}), f(crb(), crb(), crb()));
        case 10: return below(3) == 0 ? word("mcrf", f(crf() << 2, crf() << 2)) : (level == Root || cr_saved) && below(2) ? word("mfcr", f(any())) : word("mtcrf", f(any()) | uint32_t(below(256) & (level == Root || cr_saved ? 0xFF : 0xC7)) << 12);
        case 11: return below(2) ? word("mtspr", f(any()) | 9u << 16) : word("mfspr", f(any()) | pick({9u, 1u}) << 16);   // CTR, XER (not written: the Vita mode reads XER[SO] as 0)
        case 12: return word(pick({"lwz", "lhz", "lha", "lbz", "stw", "sth", "stb", "lwzu", "lbzu", "lhzu", "lhau", "stwu", "stbu", "sthu"}), f(any(), ptr()) | uint32_t(d4));
        case 13: return word(pick({"lwzx", "lhzx", "lhax", "lbzx", "stwx", "sthx", "stbx", "lwbrx", "lhbrx", "stwbrx", "sthbrx"}), f(any(), ptr(), index()));
        case 14: return level != Leaf && gprs.size() >= 4 && saved_all(28) && below(8) == 0 ? word("stmw", f(28, ptr()) | uint32_t(d4)) : word(pick({"lfs", "stfs", "lfsu", "stfsu"}), f(sgl(), ptr()) | uint32_t(d4));
        case 15: return below(3) == 0 ? word(pick({"lfsx", "stfsx"}), f(sgl(), ptr(), index())) : word(pick({"psq_l", "psq_st", "psq_lu", "psq_stu"}), f(sgl(), ptr()) | uint32_t(below(2)) << 15 | uint32_t(d4));
        case 16:
            switch (below(4)) {
                case 0: return word(pick({"fadds", "fsubs", "fdivs"}), f(sgl(), sgl(), sgl()));
                case 1: return word("fmuls", f(sgl(), sgl(), 0, sgl()));
                case 2: return word(pick({"fmadds", "fmsubs", "fnmadds", "fnmsubs", "fsel"}), f(sgl(), sgl(), sgl(), sgl()));
                default: return word(pick({"fmr", "fneg", "fabs", "fnabs", "fres"}), f(sgl(), 0, sgl()));
            }
        case 17:
            switch (below(4)) {
                case 0: return word(pick({"ps_add", "ps_sub", "ps_div", "ps_merge00", "ps_merge01", "ps_merge10", "ps_merge11"}), f(sgl(), sgl(), sgl()));
                case 1: return word(pick({"ps_mul", "ps_muls0", "ps_muls1"}), f(sgl(), sgl(), 0, sgl()));
                case 2: return word(pick({"ps_madd", "ps_msub", "ps_nmadd", "ps_nmsub", "ps_madds0", "ps_madds1", "ps_sum0", "ps_sum1", "ps_sel"}), f(sgl(), sgl(), sgl(), sgl()));
                default: return word(pick({"ps_neg", "ps_mr", "ps_abs", "ps_nabs", "ps_res"}), f(sgl(), 0, sgl()));
            }
        case 18:
            switch (below(6)) {
                case 0: return word(pick({"fadd", "fsub", "fdiv"}), f(dbl(), dbl(), dbl()));
                case 1: return word("fmul", f(dbl(), dbl(), 0, dbl()));
                case 2: return word(pick({"fmadd", "fmsub", "fnmadd", "fnmsub", "fsel"}), f(dbl(), dbl(), dbl(), dbl()));
                case 3: return word(pick({"fmr", "fneg", "fabs", "fnabs", "fctiwz", "fctiw"}), f(dbl(), 0, dbl()));
                case 4: return word("frsp", f(sgl(), 0, dbl()));
                default: return below(2) ? word("fmr", f(dbl(), 0, sgl())) : word(pick({"lfd", "stfd"}), f(dbl(), ptr()) | uint32_t(d4));
            }
        default: return word(pick({"fcmpu", "fcmpo", "ps_cmpu0", "ps_cmpo0", "ps_cmpu1", "ps_cmpo1"}), f(crf() << 2, sgl(), sgl()));
    }
}

void fresh(enc::Asm& a, bool entry) {   // new values: at the entry of a function for all but the arguments, after a call for the volatile registers but the results
    const auto from = [] { return -4 * (1 + below(500)); };
    const auto real = [&](int r) { a.emit(word(r >= 20 || (r >= 8 && r < 14 && below(2)) ? "lfd" : "lfs", f(r, 13) | (uint32_t(from()) & 0xFFFC))); };   // f20-f25: lfs would change a second half that stfd/lfd saves do not put back
    a.emit(enc::lwz(0, from(), 13)); a.emit(word("mtcrf", f(0) | 0xC7u << 12)); a.emit(enc::mtctr(0)); a.emit(word("addic", f(0, 0) | uint32_t(below(65536))));
    for (int r = entry ? 11 : 5; r <= 12; ++r) if (r != banned) a.emit(enc::lwz(r, from(), 13));
    real(0); for (int r = entry ? 9 : 2; r < 14; ++r) real(r);
    if (!entry && level != Leaf) return;
    if (level == Middle) { for (int r : gprs) a.emit(enc::lwz(r, from(), 13)); for (int r : sgls) real(r); for (int r : dbls) real(r); }
    const int p = level == Leaf ? 11 : 28;
    a.emit(enc::addi(p, 13, -0x6000)); a.emit(enc::addi(p + 1, 13, -0x5C00)); a.emit(enc::li(index(), 8 * below(40)));
}

// ---- the program ----
// Each function is generated by itself, with its branches to others patched when it is laid out: the same functions can then be laid out in two orders.
enum Native { NoNative, Sum, Reads, Full, Writes, Set, Callback, SaveGpr, RestGpr, SaveFpr, RestFpr };
struct Ref { int fn = -1, word = 0; };                       // a function and an instruction in it
struct Fix { size_t at; Ref to; };                           // a b, bl, bc or bcl whose displacement is set at layout time
struct Func {
    std::string shape;
    std::vector<uint32_t> code;
    std::vector<Fix> fix;
    std::vector<std::pair<size_t, int>> likely;              // calls through a pointer, and the function a `likely` line names for them
    std::vector<size_t> full_sites;                          // instructions listed as `full`
    std::string hle;                                         // a native function: its name
    int fall = -1;                                           // the function it falls into (laid out right after it)
    int near = -1;                                           // a function laid out right after it: a bc reaches only 32 KB
    uint64_t leaks = 0;                                      // preserved registers it can leave changed: bit r of r14-r31, bit 32 + f of f14-f31
    bool full = false;                                       // reaches native code that reads its caller's preserved registers
    bool odd_ps1 = false;                                    // the second half of f1 means nothing after it returns
    bool cr = false;                                         // saves CR2-CR4
    bool pointer = false;                                    // may be reached through a pointer: it takes only the first halves of its arguments
};
std::vector<Func> functions;
std::vector<Ref> pointers;                                   // the table of function pointers, in the data area
bool off_tail_reads, off_tail_full, off_cr_indirect, on_leaky_pointers, on_ps1_args, on_leaky_after_epilogue;

constexpr uint32_t kPointers = 0x100;                        // offset from r13
uint64_t gbit(int r) { return 1ull << r; }
uint64_t fbit(int r) { return 1ull << (32 + r); }

struct Callable { int fn = -1, word = 0, depth = 0, callback = -1; };   // depth: the callee recurses, r3 bounds it; callback: r5 is a pointer the native callee calls
struct Build {
    enc::Asm a{0};
    Func f;
    uint64_t saved = 0;
    bool direct_only = false, indirect_only = false;
};
Build* cur = nullptr;

int pointer_to(const Ref& r) {
    for (size_t i = 0; i < pointers.size(); ++i) if (pointers[i].fn == r.fn && pointers[i].word == r.word) return int(i);
    pointers.push_back(r);
    return int(pointers.size()) - 1;
}
bool pointable(const Callable& c) {
    const Func& g = functions[size_t(c.fn)];
    if (!g.hle.empty()) return g.hle != "NatWrites" && g.hle != "NatSet" ? true : on_leaky_pointers;
    return g.pointer && (on_leaky_pointers || !g.leaks) && !(off_cr_indirect && g.cr);
}
void arguments(enc::Asm& a, const Callable& c) {
    if (c.depth) a.emit(enc::li(3, below(c.depth)));
    if (c.callback >= 0) a.emit(enc::lwz(5, int(kPointers) + 4 * c.callback, 13));
}
void take(const Callable& c, size_t site, bool through_pointer) {   // what the caller inherits
    const Func& g = functions[size_t(c.fn)];
    cur->f.leaks |= g.leaks & ~cur->saved;
    bool full = g.full;
    if (c.callback >= 0) full = full || functions[size_t(pointers[size_t(c.callback)].fn)].full;
    cur->f.full = cur->f.full || full;
    if (full && (through_pointer || c.callback >= 0 || g.hle == "NatFull")) cur->f.full_sites.push_back(site);
}
void call(const Callable& c) {   // a call, direct or through a pointer, then the registers a compiler would not read again are set anew
    enc::Asm& a = cur->a;
    const bool indirect = !cur->direct_only && pointable(c) && (cur->indirect_only || below(3) == 0);
    arguments(a, c);
    size_t site;
    if (indirect) { a.emit(enc::lwz(12, int(kPointers) + 4 * pointer_to({c.fn, c.word}), 13)); a.emit(enc::mtctr(12)); site = a.emit(enc::bctrl); if (const int guess = below(3); guess && (guess == 2 || !c.word)) cur->f.likely.push_back({site, guess == 1 ? c.fn : below(int(functions.size()))}); }
    else { site = a.emit(enc::bl(0)); cur->f.fix.push_back({site, {c.fn, c.word}}); }
    take(c, site, indirect);
    fresh(a, false);
    if (!on_ps1_args && (indirect || functions[size_t(c.fn)].odd_ps1)) a.emit(word("ps_merge00", f(1, 1, 1)));
}
void tail(const Callable& c, bool conditional = false) {   // b or bctr (conditional: bc, direct only)
    enc::Asm& a = cur->a;
    const bool indirect = !conditional && !cur->direct_only && pointable(c) && (cur->indirect_only || below(3) == 0);
    arguments(a, c);
    size_t site;
    if (indirect) { a.emit(enc::lwz(12, int(kPointers) + 4 * pointer_to({c.fn, c.word}), 13)); a.emit(enc::mtctr(12)); site = a.emit(enc::bctr); cur->f.odd_ps1 = true; }
    else { site = a.emit(conditional ? enc::bc(pick({4, 12}), crb(), 0) : enc::b(0)); cur->f.fix.push_back({site, {c.fn, c.word}}); }
    take(c, site, indirect);
    cur->f.odd_ps1 = cur->f.odd_ps1 || functions[size_t(c.fn)].odd_ps1;
}
Callable one_of(const std::vector<Callable>& l) { return l[size_t(below(int(l.size())))]; }
void body(int length, const std::vector<Callable>& callees) {
    enc::Asm& a = cur->a;
    size_t skip = 0; int left = 0;
    for (int i = 0; i < length; ++i) {
        if (!left && below(9) == 0) { skip = a.emit(0); left = 1 + below(6); }
        else if (!callees.empty() && below(9) == 0) call(one_of(callees));
        else a.emit(random_op());
        if (left && --left == 0) a.patch_bc(skip, pick({4, 12}), crb(), a.here());
    }
    if (left) a.patch_bc(skip, 12, crb(), a.here());
}
void results(enc::Asm& a) { a.emit(word("add", f(3, 3, any()))); a.emit(word("xor", f(any(), 4, any()))); a.emit(word("ps_add", f(1, 1, sgl()))); }
void dump(enc::Asm& a) {   // everything into memory, through r28 as it is at the end
    a.emit(enc::stw(0, 2000, 28));
    a.emit(word("mfcr", f(0))); a.emit(enc::stw(0, 2004, 28));
    a.emit(word("mfspr", f(0) | 9u << 16)); a.emit(enc::stw(0, 2008, 28));
    a.emit(word("mfspr", f(0) | 1u << 16)); a.emit(enc::stw(0, 2012, 28));
    for (int r = 3; r < 30; ++r) a.emit(enc::stw(r, 2016 + 4 * r, 28));
    a.emit(enc::addi(28, 28, 2200));
    for (int r = 0; r < 26; ++r) a.emit((r < 8 || (r >= 14 && r < 20)) ? enc::psq_st(r, 8 * r, 28, 0, 0) : word("stfd", f(r, 28) | uint32_t(8 * r)));
}
void merge_arguments(enc::Asm& a) { if (cur->f.pointer && !on_ps1_args) for (int r = 1; r <= 7; ++r) a.emit(word("ps_merge00", f(r, r, r))); }   // f8 is one of the double registers: no paired ops on it

int add(const std::string& shape, Level l, const std::function<void(Build&)>& emit, bool pointer = false) {
    Build b;
    b.f.shape = shape; b.f.pointer = pointer;
    cur = &b; level = l; all_registers(); banned = -1;
    merge_arguments(b.a);
    emit(b);
    b.f.code = b.a.w;
    cur = nullptr;
    functions.push_back(std::move(b.f));
    return int(functions.size()) - 1;
}
int native(Native kind, int first = 0) {   // a native function: the text is never translated, only its name matters
    static const char* const names[] = {"", "NatSum", "NatReads", "NatFull", "NatWrites", "NatSet", "NatCall", "SaveGpr", "RestGpr", "SaveFpr", "RestFpr"};
    Func g;
    g.hle = names[kind];
    if (first) g.hle += std::to_string(first);
    g.shape = g.hle; g.code = {enc::blr};
    if (kind == Writes) g.leaks = gbit(25) | gbit(26) | fbit(22);
    if (kind == Set) g.leaks = gbit(20) | fbit(16);
    g.full = kind == Reads || kind == Full || kind == Writes;
    g.odd_ps1 = kind == Callback;
    functions.push_back(std::move(g));
    return int(functions.size()) - 1;
}

void enter(enc::Asm& a, int frame) { a.emit(enc::stwu(1, -frame, 1)); a.emit(enc::mflr(0)); a.emit(enc::stw(0, frame + 4, 1)); }
void leave(enc::Asm& a, int frame, bool back = true) { a.emit(enc::lwz(0, frame + 4, 1)); a.emit(enc::mtlr(0)); a.emit(enc::addi(1, 1, frame)); if (back) a.emit(enc::blr); }

// ---- prologues ----
// Words: stw, Multiple: stmw/lmw (both with stfd + psq_st for the floats), Helpers: _savegpr/_savefpr through r11, Manual: stw/stfd through r11, Aligned: stwux, the old stack
// pointer in r12 and r10, Indexed: psq_stx. Frames are 512 bytes: CR at 8, r14-r31 at 16 + 4r, floats from 160 (the helpers: just below the old stack pointer).
enum Style { Words, Multiple, Helpers, Manual, Aligned, Indexed };
struct Frame { Style style; int gpr = 14, fpr = 14, last = 26; bool cr = false; std::vector<int> g, fl; };
std::map<std::string, int> helpers;
int helper(Native kind, int n) {
    const std::string key = std::to_string(int(kind)) + "_" + std::to_string(n);
    const auto it = helpers.find(key);
    return it != helpers.end() ? it->second : helpers[key] = native(kind, n);
}
void to(enc::Asm& a, int fn) { cur->f.fix.push_back({a.emit(enc::bl(0)), {fn, 0}}); }
constexpr int kSize = 512;
Frame frame(Style style, bool partial, bool cr) {
    Frame s{style};
    s.cr = cr;
    if (style == Helpers) { s.gpr = partial ? 20 + below(8) : 14; s.fpr = partial ? 16 + below(8) : 14; for (int r = s.gpr; r < 32; ++r) s.g.push_back(r); for (int r = s.fpr; r < 26; ++r) s.fl.push_back(r); }
    else if (style == Aligned) { s.fpr = 14 + below(10); for (int r = 14; r < 32; ++r) s.g.push_back(r); for (int r = s.fpr; r < 26; ++r) s.fl.push_back(r); }
    else if (partial) { for (int r = 14; r < 27; ++r) if (below(3) == 0) s.g.push_back(r); for (int r : {27, 28, 29}) s.g.push_back(r); for (int r = 14; r < 26; ++r) if (below(3) == 0) s.fl.push_back(r); }
    else { for (int r = 14; r < 32; ++r) s.g.push_back(r); for (int r = 14; r < 26; ++r) s.fl.push_back(r); }
    return s;
}
void save(Build& b, const Frame& s) {
    enc::Asm& a = b.a;
    if (s.style == Aligned) {
        a.emit(enc::mr(12, 1)); a.emit(word("rlwinm", f(1, 11, 0, 27) | 31u << 1)); a.emit(word("subfic", f(11, 11) | (uint32_t(-kSize) & 0xFFFF))); a.emit(word("stwux", f(1, 1, 11)));
        a.emit(enc::mflr(0)); a.emit(enc::stw(0, 4, 12));
        for (int r : s.fl) a.emit(word("stfd", f(r, 12) | (uint32_t(-8 * (32 - r)) & 0xFFFF)));
        a.emit(enc::addi(11, 12, -8 * (32 - s.fpr))); to(a, helper(SaveGpr, 14));
    } else {
        enter(a, kSize);
        if (s.style == Helpers) { a.emit(enc::addi(11, 1, kSize)); to(a, helper(SaveFpr, s.fpr)); a.emit(enc::addi(11, 1, kSize - 8 * (32 - s.fpr))); to(a, helper(SaveGpr, s.gpr)); }
        else if (s.style == Manual) { a.emit(enc::addi(11, 1, kSize)); for (int r : s.fl) a.emit(word("stfd", f(r, 11) | (uint32_t(-8 * (32 - r)) & 0xFFFF))); for (int r : s.g) a.emit(enc::stw(r, -144 - 4 * (32 - r), 11)); }
        else {
            if (s.style == Multiple) a.emit(word("stmw", f(14, 1) | 72u)); else for (int r : s.g) a.emit(enc::stw(r, 16 + 4 * r, 1));
            for (int r : s.fl) {
                if (s.style == Indexed) { a.emit(word("stfd", f(r, 1) | uint32_t(160 + 16 * (r - 14)))); a.emit(enc::li(12, 168 + 16 * (r - 14))); a.emit(word("psq_stx", f(r, 1, 12))); }
                else { a.emit(word("stfd", f(r, 1) | uint32_t(160 + 16 * (r - 14)))); a.emit(enc::psq_st(r, 168 + 16 * (r - 14), 1, 0, 0)); }
            }
        }
    }
    if (s.cr) { a.emit(word("mfcr", f(12))); a.emit(enc::stw(12, 8, 1)); }
    for (int r : s.g) b.saved |= gbit(r);
    for (int r : s.fl) b.saved |= fbit(r);
    gprs.clear(); sgls.clear(); dbls.clear();
    for (int r : s.g) if (r < 27 || r > 29) gprs.push_back(r);
    // stfd/lfd keep only the first half of a register: a function that saves this way does not use f14-f19, which hold pairs
    const bool pairs = s.style == Words || s.style == Multiple || s.style == Indexed;
    for (int r : s.fl) if (r >= 20) dbls.push_back(r); else if (pairs) sgls.push_back(r);
    cr_saved = s.cr; b.f.cr = s.cr;
}
// the registers the function's code starts with
void start(Build& b) {
    fresh(b.a, true);
    if (cr_saved) { b.a.emit(enc::lwz(0, -4 * (1 + below(500)), 13)); b.a.emit(word("mtcrf", f(0) | 0x38u << 12)); }
}
void restore(Build& b, const Frame& s, bool back = true, int except = -1) {   // except: a register this path did not change
    enc::Asm& a = b.a;
    if (!back) cur->saved = 0;   // what follows the epilogue changes registers for the caller
    if (s.cr) { a.emit(enc::lwz(12, 8, 1)); a.emit(word("mtcrf", f(12) | 0x38u << 12)); }
    if (s.style == Aligned) {
        a.emit(enc::lwz(10, 0, 1));
        for (int r : s.fl) a.emit(word("lfd", f(r, 10) | (uint32_t(-8 * (32 - r)) & 0xFFFF)));
        a.emit(enc::addi(11, 10, -8 * (32 - s.fpr))); to(a, helper(RestGpr, 14));
        a.emit(enc::lwz(0, 4, 10)); a.emit(enc::mtlr(0)); a.emit(enc::mr(1, 10)); if (back) a.emit(enc::blr);
        return;
    }
    if (s.style == Helpers) { a.emit(enc::addi(11, 1, kSize)); to(a, helper(RestFpr, s.fpr)); a.emit(enc::addi(11, 1, kSize - 8 * (32 - s.fpr))); to(a, helper(RestGpr, s.gpr)); }
    else if (s.style == Manual) { a.emit(enc::addi(11, 1, kSize)); for (int r : s.fl) a.emit(word("lfd", f(r, 11) | (uint32_t(-8 * (32 - r)) & 0xFFFF))); for (int r : s.g) if (r != except) a.emit(enc::lwz(r, -144 - 4 * (32 - r), 11)); }
    else {
        for (int r : s.fl) {
            if (s.style == Indexed) { a.emit(enc::li(12, 168 + 16 * (r - 14))); a.emit(word("psq_lx", f(r, 1, 12))); }
            else a.emit(enc::psq_l(r, 168 + 16 * (r - 14), 1, 0, 0));
            a.emit(word("lfd", f(r, 1) | uint32_t(160 + 16 * (r - 14))));
        }
        if (s.style == Multiple) a.emit(word("lmw", f(14, 1) | 72u)); else for (int r : s.g) if (r != except) a.emit(enc::lwz(r, 16 + 4 * r, 1));
    }
    leave(a, kSize, back);
}
// a function with a frame: saves, work with calls, restores
int framed(const std::string& shape, Style style, bool partial, bool cr, const std::vector<Callable>& callees, bool pointer = true, const std::function<void(Build&, const Frame&)>& end = {}) {
    return add(shape, Middle, [&](Build& b) {
        const Frame s = frame(style, partial, cr);
        save(b, s); start(b);
        if (!gprs.empty()) b.a.emit(enc::mr(gprs[size_t(below(int(gprs.size())))], 3));
        body(10 + below(25), callees); results(b.a);
        if (end) end(b, s); else restore(b, s);
    }, pointer);
}
// a function without saves of its own around one call (the registers it must preserve it does not use)
int wrapper(const std::string& shape, const std::vector<Callable>& callees, const std::function<void(Build&)>& end, bool pointer = false) {
    return add(shape, Leaf, [&](Build& b) {
        enter(b.a, 16);
        fresh(b.a, true); body(3 + below(6), {});
        if (!callees.empty()) { call(one_of(callees)); body(2 + below(5), {}); }
        results(b.a);
        end(b);
    }, pointer);
}

std::vector<Callable> doubles;   // roots by themselves
struct Shape { std::string name; std::vector<Callable> use; int roots; bool direct_only = false, indirect_only = false; };
std::vector<Shape> shapes;
std::vector<Callable> callables(const std::vector<int>& l) { std::vector<Callable> r; for (int n : l) r.push_back({n}); return r; }
std::vector<Callable> join(std::vector<Callable> a, const std::vector<Callable>& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

// Registers with one half set on a path, and doubles that single-precision code only copies and passes on.
void halves_and_doubles(bool wide) {
    const auto at = [](int d) { return uint32_t(d) & 0xFFFF; };
    std::vector<Callable> halves;
    const char* const setters[] = {"fabs", "fneg", "fmr", "lfd", "fsel"};
    for (int i = 0; i < 15; ++i) {   // one path sets the first half only, the other both halves in a loop; psq_st stores one value
        const int set = i % 5, gqr = i / 5, t = 9 + below(4);   // GQR 1 is zero (floats), GQR 2 quantises to 16 bits (the test sets both)
        halves.push_back({add(std::string("one half or both, then psq_st W=1: ") + setters[set] + (gqr == 0 ? ", no GQR" : gqr == 1 ? ", GQR of zero" : ", quantised"), Leaf, [&](Build& b) {
            enc::Asm& a = b.a;
            a.emit(enc::li(5, 0));
            a.emit(word("rlwinm", f(3, 4, 0, 30) | 31u << 1)); a.emit(enc::addi(4, 4, 2));
            a.emit(word("andi_", f(3, 7) | 2u));
            const size_t other = a.emit(0);
            if (set == 3) a.emit(word("lfd", f(t, 13) | at(-800)));
            else if (set == 4) a.emit(word("fsel", f(t, 1, 3, 2)));
            else a.emit(word(setters[set], f(t, 0, 1)));
            const size_t over = a.emit(0);
            a.patch_bc(other, 12, 2, a.here());
            const uint32_t loop = a.here();
            a.emit(word("lfs", f(t, 13) | at(-4 * (1 + below(200))))); a.emit(enc::addi(5, 5, 1)); a.emit(word("cmp", f(0, 5, 4)));
            a.bc_to(12, 0, loop);
            a.patch_b(over, a.here());
            a.emit(enc::addi(11, 13, -0x6000 + 512)); a.emit(enc::psq_st(t, 0, 11, 1, gqr)); a.emit(enc::stw(5, 8, 11));
            a.emit(enc::blr);
        })});
    }
    shapes.push_back({"psq_st W=1 after a path with one half", halves, 15, true});
    if (!wide) return;
    // Doubles that no float holds: passed, returned and kept in f20-f21 by functions that compute with singles only.
    const auto use = [&](enc::Asm& a, const char* op, int t, int x, int y) { a.emit(word(op, f(t, x, y))); };
    const auto mul = [&](enc::Asm& a, int t, int x, int y) { a.emit(word("fmuls", f(t, x, 0, y))); };
    const auto copy = [&](enc::Asm& a, const char* op, int t, int x) { a.emit(word(op, f(t, 0, x))); };
    const auto store = [&](enc::Asm& a, int r, int slot) { a.emit(enc::addi(11, 13, -0x6000 + 1000)); a.emit(word("stfd", f(r, 11) | at(8 * slot))); };
    const int sink = add("double consumer", Leaf, [&](Build& b) { for (int r = 1; r <= 4; ++r) store(b.a, r, r); b.a.emit(enc::blr); });
    std::vector<std::vector<Callable>> kinds(5);
    for (const char* op : {"fmr", "fneg", "fabs", "fnabs"}) kinds[0].push_back({add(std::string("double returned by a single-only leaf through ") + op, Leaf, [&](Build& b) { copy(b.a, op, 1, 2); use(b.a, "fadds", 3, 2, 1); b.a.emit(enc::blr); })});
    kinds[1].push_back({add("double returned by a single-only leaf through fsel", Leaf, [&](Build& b) { b.a.emit(word("fsel", f(1, 3, 4, 2))); use(b.a, "fadds", 5, 1, 2); b.a.emit(enc::blr); })});
    kinds[2].push_back({add("double passed on by a single-only function", Leaf, [&](Build& b) {
        enter(b.a, 16); use(b.a, "fadds", 5, 1, 2); copy(b.a, "fmr", 1, 2); mul(b.a, 6, 3, 4); copy(b.a, "fmr", 3, 4); to(b.a, sink); leave(b.a, 16);
    })});
    kinds[3].push_back({add("double kept in f20 by a single-only function", Middle, [&](Build& b) {
        enc::Asm& a = b.a;
        enter(a, 64); a.emit(word("stfd", f(20, 1) | 16u)); a.emit(word("stfd", f(21, 1) | 24u));
        copy(a, "fmr", 20, 1); copy(a, "fneg", 21, 2); mul(a, 5, 20, 21); use(a, "fsubs", 6, 20, 21); to(a, sink);
        copy(a, "fmr", 1, 20); use(a, "fadds", 7, 1, 21);
        a.emit(word("lfd", f(20, 1) | 16u)); a.emit(word("lfd", f(21, 1) | 24u)); leave(a, 64);
    })});
    const int borrower = add("single-only leaf that saves f20 and f21", Middle, [&](Build& b) {
        enc::Asm& a = b.a;
        enter(a, 64); a.emit(word("stfd", f(20, 1) | 16u)); a.emit(word("stfd", f(21, 1) | 24u));
        copy(a, "fmr", 20, 1); use(a, "fadds", 21, 20, 2); copy(a, "fmr", 1, 2); use(a, "fadds", 5, 1, 21);
        a.emit(word("lfd", f(20, 1) | 16u)); a.emit(word("lfd", f(21, 1) | 24u)); leave(a, 64);
    });
    kinds[4].push_back({borrower});
    const char* const names[] = {"doubles returned through copies", "doubles returned through fsel", "doubles passed on by single-only code", "doubles kept in f20-f21 by single-only code", "doubles in f20-f21 of the caller"};
    for (int k = 0; k < 5; ++k)
        for (const Callable& c : kinds[size_t(k)]) doubles.push_back({add(names[k], Root, [&](Build& b) {
            enc::Asm& a = b.a;
            a.emit(word("lfs", f(9, 13) | at(-4 * (1 + below(200))))); a.emit(word("lfs", f(10, 13) | at(-4 * (201 + below(200))))); a.emit(word("fadds", f(10, 10, 10)));
            for (int r : {1, 2, 3, 4, 20, 21}) { a.emit(word("lfs", f(11, 13) | at(-4 * (401 + r)))); a.emit(word("fdiv", f(r, 11, r % 2 ? 9 : 10))); }
            to(a, c.fn);
            for (int r : {1, 20, 21}) store(a, r, 10 + r);
            a.emit(enc::blr);
        }), 0});
}

void program() {
    // ---- leaves, the savers of the first version, functions above them ----
    std::vector<int> leaves, leaky, savers, middles;
    for (int i = 0; i < 16; ++i) {
        const int n = add(i % 4 == 0 ? "leaf that changes r20 or f16" : "leaf", Leaf, [&](Build& b) {
            fresh(b.a, true); body(4 + below(14), {});
            if (i % 4 == 0) { b.a.emit(enc::bc(12, crb(), 12)); b.a.emit(enc::addi(20, 9, 77)); b.a.emit(word("fmr", f(16, 0, 1))); b.f.leaks = gbit(20) | fbit(16); }
            results(b.a); b.a.emit(enc::blr);
        }, i % 2 == 1);
        (i % 4 == 0 ? leaky : leaves).push_back(n);
    }
    std::vector<Callable> plain = callables(leaves), all = join(callables(leaves), callables(leaky));
    for (int i = 0; i < 16; ++i) savers.push_back(framed(i & 1 ? "saver with stw" : "saver with stmw", i & 1 ? Words : Multiple, false, false, all, i % 2 == 0));
    for (int i = 0; i < 16; ++i) middles.push_back(add(i & 1 ? "function above savers and leaky leaves" : "function above savers", Leaf, [&](Build& b) {
        enter(b.a, 16);
        fresh(b.a, true); body(4 + below(8), {});
        call({savers[size_t(below(16))]}); body(2 + below(6), {});
        if (i & 1) { call({leaky[size_t(below(4))]}); body(2 + below(6), callables(leaves)); }
        results(b.a);
        leave(b.a, 16);
    }, i % 4 == 0));
    const std::vector<Callable> lower = join(join(callables(middles), callables(savers)), all);
    shapes.push_back({"calls", lower, 12, true});
    shapes.push_back({"indirect calls", lower, 12, false, true});

    // ---- prologue styles ----
    const struct { const char* name; Style style; bool partial; } styles[] = {{"save helpers", Helpers, false}, {"save helpers, some registers", Helpers, true}, {"saves through r11", Manual, false}, {"saves through r11, some registers", Manual, true},
        {"aligned frame", Aligned, false}, {"some registers saved with stw", Words, true}, {"psq_stx saves", Indexed, false}, {"psq_stx saves, some registers", Indexed, true}};
    std::vector<int> styled;
    for (const auto& st : styles) {
        std::vector<int> l;
        for (int i = 0; i < 4; ++i) l.push_back(framed(st.name, st.style, st.partial, false, plain));
        styled.insert(styled.end(), l.begin(), l.end());
        shapes.push_back({st.name, callables(l), 3});
    }
    {   // saved, but restored only on the paths that changed it
        std::vector<int> l;
        for (int i = 0; i < 6; ++i) l.push_back(add("register restored on some paths", Middle, [&](Build& b) {
            Frame s = frame(i & 1 ? Manual : Words, true, false);
            const int late = 14 + below(12);
            if (std::find(s.g.begin(), s.g.end(), late) == s.g.end()) s.g.push_back(late);
            save(b, s); gprs.erase(std::remove(gprs.begin(), gprs.end(), late), gprs.end()); start(b);
            body(3 + below(8), plain);
            const size_t early = b.a.emit(0);
            gprs.push_back(late); b.a.emit(enc::lwz(late, -4 * (1 + below(500)), 13)); body(3 + below(8), plain); results(b.a);
            if (i < 3) { restore(b, s); b.a.patch_bc(early, pick({4, 12}), crb(), b.a.here()); gprs.pop_back(); results(b.a); restore(b, s, true, late); }   // two epilogues
            else {   // one epilogue: the changed register is restored before the paths join
                if (i & 1) b.a.emit(enc::addi(11, 1, kSize));
                b.a.emit(enc::lwz(late, i & 1 ? -144 - 4 * (32 - late) : 16 + 4 * late, i & 1 ? 11 : 1)); b.a.patch_bc(early, pick({4, 12}), crb(), b.a.here());
                gprs.pop_back(); restore(b, s, true, late);
            }
        }, true));
        shapes.push_back({"register restored on some paths", callables(l), 4});
    }

    // ---- CR2-CR4 ----
    std::vector<int> cr_low, cr_high;
    for (int i = 0; i < 6; ++i) cr_low.push_back(framed("saver of CR2-CR4", i & 1 ? Words : Manual, false, true, plain));
    for (int i = 0; i < 8; ++i) cr_high.push_back(framed("saver of CR2-CR4 above another", i & 1 ? Words : Multiple, false, true, join(callables(cr_low), plain), i % 2 == 0));
    shapes.push_back({"CR2-CR4", join(callables(cr_low), callables(cr_high)), 16});

    // ---- tail jumps ----
    const std::vector<Callable> targets = join(join(callables(leaves), callables(savers)), callables(styled));
    const auto leafy_tail = [&](const std::string& name, const std::vector<Callable>& to_, bool pointer) {
        return add(name, Leaf, [&](Build& b) {
            fresh(b.a, true); body(3 + below(8), {}); results(b.a);
            tail(one_of(to_));
        }, pointer);
    };
    const auto framed_tail = [&](const std::string& name, const std::vector<Callable>& to_, Style style) {
        return framed(name, style, false, false, plain, true, [&](Build& b, const Frame& s) {
            const Callable c = one_of(to_);
            restore(b, s, false);
            tail(c);
        });
    };
    {
        std::vector<int> l, m;
        for (int i = 0; i < 8; ++i) l.push_back(leafy_tail("tail jump from a leaf", i < 4 ? all : targets, i & 1));
        for (int i = 0; i < 4; ++i) {   // the target of the bc lies next to it
            const int target = i < 2 ? add("conditional tail target (leaf)", Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.a.emit(enc::blr); }, i & 1)
                                     : framed("conditional tail target (saver)", i & 1 ? Words : Multiple, false, false, plain);
            const int from = add("conditional tail jump", Leaf, [&](Build& b) {
                fresh(b.a, true); body(3 + below(8), {}); results(b.a);
                tail({target}, true); body(1 + below(4), {}); if (below(2)) b.a.emit(enc::blr); else tail(one_of(targets));
            }, i & 1);
            functions[size_t(from)].near = target;
            l.push_back(from); l.push_back(target);
        }
        for (int i = 0; i < 6; ++i) m.push_back(framed_tail("tail jump after the epilogue", targets, i & 1 ? Words : Helpers));
        std::vector<int> lm = l; lm.insert(lm.end(), m.begin(), m.end());
        std::vector<int> over;
        for (int i = 0; i < 6; ++i) over.push_back(framed("saver above tail jumps", i & 1 ? Words : Multiple, false, false, callables(lm)));
        shapes.push_back({"tail jumps (b)", join(callables(lm), callables(over)), 12, true});
        shapes.push_back({"tail jumps through pointers (bctr)", join(callables(lm), callables(over)), 12, false, true});
    }
    // ---- fall-through ----
    {
        std::vector<int> l;
        for (int i = 0; i < 8; ++i) {
            const int second = i < 4 ? add("function fallen into (leaf)", Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.a.emit(enc::blr); }, i & 1)
                                     : framed("function fallen into (saver)", i & 1 ? Words : Multiple, false, false, plain);
            l.push_back(add("fall-through", Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.f.fall = second; take({second}, 0, false); b.f.odd_ps1 = functions[size_t(second)].odd_ps1; }, i & 2));
            l.push_back(second);
        }
        for (int i = 0; i < 4; ++i) {
            const int second = add("function fallen into after an epilogue", Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.a.emit(enc::blr); }, i & 1);
            l.push_back(framed("fall-through after an epilogue", i & 1 ? Words : Helpers, false, false, plain, true, [&](Build& b, const Frame& s) { restore(b, s, false); b.f.fall = second; take({second}, 0, false); }));
        }
        std::vector<int> over;
        for (int i = 0; i < 6; ++i) over.push_back(framed("saver above fall-through", i & 1 ? Words : Multiple, false, false, callables(l)));
        shapes.push_back({"fall-through", join(callables(l), callables(over)), 14});
    }
    // ---- recursion, bounded by r3 ----
    {
        std::vector<Callable> rec;
        for (int i = 0; i < 6; ++i) {
            const bool mutual = i >= 3;
            const int first = int(functions.size());
            for (int k = 0; k < (mutual ? 2 : 1); ++k) add(mutual ? "mutual recursion" : "recursion", Middle, [&](Build& b) {
                Frame s = frame(i & 1 ? Words : Manual, true, false);
                if (std::find(s.g.begin(), s.g.end(), 31) == s.g.end()) s.g.push_back(31);
                const int other = mutual ? first + 1 - k : first;
                save(b, s); gprs.erase(std::remove(gprs.begin(), gprs.end(), 31), gprs.end()); banned = 3;
                b.a.emit(enc::mr(31, 3)); start(b); body(3 + below(10), plain);
                b.a.emit(enc::cmpwi(31, 0)); const size_t end = b.a.emit(0);
                b.a.emit(enc::addi(3, 31, -1)); b.f.fix.push_back({b.a.emit(enc::bl(0)), {other, 0}}); fresh(b.a, false); body(3 + below(8), plain);
                b.a.patch_bc(end, 4, 1, b.a.here()); banned = -1; results(b.a); restore(b, s);
            });
            rec.push_back({first, 0, 4});
        }
        for (int i = 0; i < 4; ++i) {   // tail recursion between two leaves
            const int first = int(functions.size());
            for (int k = 0; k < 2; ++k) add("mutual recursion by tail jumps", Leaf, [&](Build& b) {
                fresh(b.a, true); banned = 3;
                b.a.emit(enc::cmpwi(3, 0)); const size_t end = b.a.emit(0);
                b.a.emit(enc::addi(3, 3, -1)); body(2 + below(6), {}); b.f.fix.push_back({b.a.emit(enc::b(0)), {first + 1 - k, 0}});
                b.a.patch_bc(end, 4, 1, b.a.here()); body(2 + below(6), {}); b.a.emit(enc::addi(3, 3, below(100))); banned = -1; results(b.a); b.a.emit(enc::blr);
            });
            rec.push_back({first, 0, 5});
        }
        std::vector<int> over;
        for (int i = 0; i < 4; ++i) over.push_back(framed("saver above recursion", i & 1 ? Words : Multiple, false, false, rec));
        shapes.push_back({"recursion", join(rec, callables(over)), 14, true});
    }
    // ---- entries in the middle of a function ----
    {
        std::vector<Callable> entries, direct;
        const auto second_entry = [&](Build& b) { const int at = int(b.a.w.size()); merge_arguments(b.a); return at; };
        for (int i = 0; i < 6; ++i) {   // a leaf with two entries, reached by b
            int at = 0;
            const int n = add("leaf with a second entry", Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); at = second_entry(b); fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.a.emit(enc::blr); }, true);
            const int jumper = add("jump to a second entry", Leaf, [&](Build& b) { fresh(b.a, true); body(2 + below(5), {}); results(b.a); cur->direct_only = true; tail({n, at}, i & 1); if (i & 1) b.a.emit(enc::blr); });
            if (i & 1) functions[size_t(jumper)].near = n;
            entries.push_back({jumper}); entries.push_back({n}); direct.push_back({n, at});
        }
        for (int i = 0; i < 4; ++i) {   // bl into the middle: the analyzer makes it a function that the first part falls into
            int at = 0;
            const int n = add("leaf split by a call into its middle", Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); at = second_entry(b); fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.a.emit(enc::blr); });
            entries.push_back({n}); entries.push_back({n, at});
        }
        for (int i = 0; i < 6; ++i) {   // two prologues, one body
            int at = 0;
            const Style style = i & 1 ? Words : Multiple;
            const int n = add("function with two prologues", Middle, [&](Build& b) {
                const Frame s = frame(style, false, false);
                save(b, s); start(b); body(2 + below(6), plain);
                const size_t jump = b.a.emit(0);
                b.a.emit(enc::li(3, 1));   // keeps the second prologue from following a jump
                at = second_entry(b); save(b, s); start(b); body(2 + below(6), plain);
                b.a.patch_b(jump, b.a.here()); fresh(b.a, false); body(5 + below(15), plain); results(b.a); restore(b, s);
            }, true);
            const int jumper = add("jump to a second prologue", Leaf, [&](Build& b) { fresh(b.a, true); body(2 + below(5), {}); results(b.a); cur->direct_only = true; tail({n, at}); });
            entries.push_back({jumper}); entries.push_back({n});
        }
        for (int i = 0; i < 6; ++i) {   // one function ends in the epilogue of another with the same frame
            int at = 0;
            const Style style = i < 2 ? Words : i < 4 ? Multiple : Manual;
            const Frame s = [&] { level = Middle; all_registers(); return frame(style, false, false); }();
            const int n = add("function whose epilogue is shared", Middle, [&](Build& b) { save(b, s); start(b); body(5 + below(15), plain); results(b.a); at = int(b.a.w.size()); restore(b, s); }, true);
            const int jumper = add("jump into another function's epilogue", Middle, [&](Build& b) { save(b, s); start(b); body(5 + below(15), plain); results(b.a); b.f.fix.push_back({b.a.emit(enc::b(0)), {n, at}}); });
            entries.push_back({jumper}); entries.push_back({n});
        }
        std::vector<int> over;
        for (int i = 0; i < 6; ++i) over.push_back(framed("saver above second entries", i & 1 ? Words : Multiple, false, false, entries));
        shapes.push_back({"entries in the middle of a function", join(entries, callables(over)), 16, true});
        std::vector<Callable> by_pointer = direct;
        shapes.push_back({"second entries through pointers", by_pointer, 6, false, true});
    }
    // ---- native functions ----
    const int sum = native(Sum), reads = native(Reads), full = native(Full), writes = native(Writes), set = native(Set), back = native(Callback);
    std::vector<Callable> callbacks;
    {
        std::vector<int> into = leaves; into.insert(into.end(), savers.begin(), savers.end()); into.insert(into.end(), styled.begin(), styled.end());
        std::vector<int> ok;
        for (int n : into) if (pointable({n})) ok.push_back(n);
        for (int i = 0; i < 8; ++i) callbacks.push_back({back, 0, 0, pointer_to({ok[size_t(below(int(ok.size())))], 0})});
    }
    const auto native_shapes = [&](const std::string& name, int fn, const std::vector<Callable>& how, bool jumps_allowed) {
        std::vector<Callable> use = how, over_use = how;
        std::vector<int> wraps, l;
        for (int i = 0; i < 3; ++i) wraps.push_back(wrapper("caller of " + name, how, [&](Build& b) { leave(b.a, 16); }, i == 0));
        for (int i = 0; i < 3; ++i) l.push_back(framed("saver that calls " + name, i == 0 ? Words : i == 1 ? Multiple : Helpers, false, false, join(how, callables(wraps))));
        shapes.push_back({name + " called", join(join(how, callables(wraps)), callables(l)), 8});
        if (!jumps_allowed) return;
        std::vector<int> t, fl;
        const std::vector<Callable> one = {how[0]};
        for (int i = 0; i < 3; ++i) t.push_back(leafy_tail("tail jump to " + name, how, i == 0));
        const bool after = on_leaky_after_epilogue || !functions[size_t(fn)].leaks;   // a tail call of compiled code goes to a function that preserves them
        for (int i = 0; after && i < 3; ++i) t.push_back(framed_tail("tail jump to " + name + " after the epilogue", how, i == 0 ? Words : i == 1 ? Multiple : Helpers));
        if (after) t.push_back(framed_tail("tail jump after the epilogue to a caller of " + name, callables(wraps), Words));
        for (int i = 0; i < (after ? 3 : 1); ++i) {
            const int stub = native(Native(fn == sum ? Sum : fn == reads ? Reads : fn == full ? Full : fn == writes ? Writes : Set));
            fl.push_back(i == 0 ? add("fall-through into " + name, Leaf, [&](Build& b) { fresh(b.a, true); body(3 + below(8), {}); results(b.a); b.f.fall = stub; take({stub}, 0, false); })
                                : framed("fall-through into " + name + " after the epilogue", Words, false, false, plain, true, [&](Build& b, const Frame& s) { restore(b, s, false); b.f.fall = stub; take({stub}, 0, false); }));
            if (functions[size_t(stub)].hle == "NatFull") functions[size_t(stub)].full_sites.push_back(0);
        }
        t.insert(t.end(), fl.begin(), fl.end());
        std::vector<int> over;
        for (int i = 0; i < 4; ++i) over.push_back(framed("saver above jumps to " + name, i & 1 ? Words : Multiple, false, false, callables(t)));
        shapes.push_back({name + " reached by jumps and fall-through", join(callables(t), callables(over)), 10});
    };
    native_shapes("NatSum", sum, {{sum}}, true);
    native_shapes("NatReads (reads)", reads, {{reads}}, !off_tail_reads);
    native_shapes("native listed full by address", full, {{full}}, !off_tail_full);
    native_shapes("NatWrites (reads, writes)", writes, {{writes}}, !off_tail_reads);
    native_shapes("NatSet (writes)", set, {{set}}, true);
    native_shapes("native that calls back", back, callbacks, false);
    {   // native code behind calls through pointers: the sites are listed full where it reads
        std::vector<int> w;
        for (int n : {sum, reads, full}) for (int i = 0; i < 2; ++i) w.push_back(wrapper("caller of a native, reached by pointer", {{n}}, [&](Build& b) { leave(b.a, 16); }, true));
        std::vector<int> over;
        for (int i = 0; i < 4; ++i) over.push_back(framed("saver above natives through pointers", i & 1 ? Words : Multiple, false, false, join(callables(w), {{sum}, {reads}, {full}})));
        shapes.push_back({"natives through pointers", join(join(callables(w), callables(over)), {{sum}, {reads}, {full}}), 10, false, true});
    }
}
std::string stripped(const std::string& text) {   // without its include and pragma lines
    std::string s;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) if (line.empty() || line[0] != '#') s += line + "\n";
    return s;
}

// The natives of the program, the same for both translations but for the call they use to get back into translated code.
const char* const kNatives = R"cpp(namespace natives {
inline void clobber(ppc::Ctx& c) {   // the volatile registers a native function need not keep: poison, so that a use of them shows
    c.r[0] = 0xBAD00000u; for (int i = 5; i <= 12; ++i) c.r[i] = 0xBAD00000u + i; c.ctr = 0xBADC0DEu; c.xer_ca = 1;
    for (int i : {0, 5, 6, 7}) c.cr[i] = uint8_t(1u << (i % 3 + 1));
    c.f[0] = c.ps1[0] = -777.0; for (int i = 2; i <= 13; ++i) c.f[i] = c.ps1[i] = -777.0 - i;
}
inline void sum(ppc::Ctx& c) {
    const uint32_t v = c.r[3] * 5 + c.r[4] * 3 + c.r[5] + c.r[10]; const double d = double(float(c.f[1] + c.f[2] * 2));
    clobber(c); c.r[3] = v; c.r[4] = v ^ 0x5A5A5A5Au; c.f[1] = c.ps1[1] = d;
}
inline uint32_t preserved(const ppc::Ctx& c) {
    uint32_t h = 2166136261u;
    for (int i = 14; i < 32; ++i) { h = (h ^ c.r[i]) * 16777619u; uint64_t b; std::memcpy(&b, &c.f[i], 8); h = (h ^ uint32_t(b) ^ uint32_t(b >> 32)) * 16777619u; }
    return h;
}
inline void reads(ppc::Ctx& c) { const uint32_t h = preserved(c); clobber(c); c.r[3] = h; c.r[4] = h >> 7; c.f[1] = c.ps1[1] = double(float(h & 4095)); }
inline void writes(ppc::Ctx& c) { const uint32_t h = preserved(c); clobber(c); c.r[25] += 3; c.r[26] ^= h; c.f[22] += 1.5; c.r[3] = h; c.r[4] = h >> 7; c.f[1] = c.ps1[1] = double(float(h & 4095)); }
inline void set(ppc::Ctx& c) { const uint32_t v = c.r[3]; clobber(c); if (v & 1) { c.r[20] = v * 7; c.f[16] = double(float(v & 1023)); } c.r[3] = v + 11; c.r[4] = v; c.f[1] = c.ps1[1] = 2.0; }
inline void back(ppc::Ctx& c, void (*call)(ppc::Ctx&, uint32_t)) { const uint32_t lr = c.lr; call(c, c.r[5]); c.lr = lr; c.r[3] += 1; }
template <int N> inline void save_gpr(ppc::Ctx& c) { for (int r = N; r < 32; ++r) ppc::op_stw(c, r, 11, -4 * (32 - r)); }
template <int N> inline void rest_gpr(ppc::Ctx& c) { for (int r = N; r < 32; ++r) ppc::op_lwz(c, r, 11, -4 * (32 - r)); }
template <int N> inline void save_fpr(ppc::Ctx& c) { for (int r = N; r < 32; ++r) ppc::op_stfd(c, r, 11, -8 * (32 - r)); }
template <int N> inline void rest_fpr(ppc::Ctx& c) { for (int r = N; r < 32; ++r) ppc::op_lfd(c, r, 11, -8 * (32 - r)); }
}
)cpp";
// Locals the Vita mode never loads hold this instead of whatever was on the stack (runtime/ppc_vita.h calls it when the generated file defines the macro).
const char* const kPoison = R"cpp(template <class T> inline void vitacheck_poison(T& l) {
    for (int i = 0; i < 32; ++i) { l.r[i] = 0x50150000u + i; l.f[i] = l.p[i] = -7.0e30 - i; l.s[i] = l.q[i] = -7.0e30f; }
    for (int i = 0; i < 8; ++i) l.lt[i] = l.gt[i] = l.eq[i] = l.so[i] = true;
    l.ca = true; l.ctr = 0x50150C7Cu;
}
#define UC_VITA_POISON(l) vitacheck_poison(l)
)cpp";
std::string native_text(const uc::Config& cfg, const char* call) {
    std::string s;
    std::set<std::string> names;
    for (const auto& [a, n] : cfg.hle) names.insert(n);
    for (const std::string& n : names) {
        std::string e;
        if (n == "NatSum") e = "::natives::sum(c);"; else if (n == "NatReads" || n == "NatFull") e = "::natives::reads(c);"; else if (n == "NatWrites") e = "::natives::writes(c);";
        else if (n == "NatSet") e = "::natives::set(c);"; else if (n == "NatCall") e = std::string("::natives::back(c, ") + call + ");";
        else e = std::string("::natives::") + (n[0] == 'S' ? "save_" : "rest_") + (n[4] == 'G' ? "gpr" : "fpr") + "<" + n.substr(7) + ">(c);";
        s += "void hle_" + n + "(ppc::Ctx& c) { " + e + " }\n";
    }
    return s;
}

// ---- layout ----
struct Laid { std::vector<uint32_t> code, address; uc::Config cfg; };
Laid layout(const std::vector<uint32_t>& order) {
    Laid l;
    l.address.assign(functions.size(), 0);
    enc::Asm a;
    for (uint32_t n : order) { l.address[n] = a.here(); for (uint32_t w : functions[n].code) a.emit(w); }
    for (size_t n = 0; n < functions.size(); ++n) {
        const Func& g = functions[n];
        for (const Fix& x : g.fix) {
            const size_t at = (l.address[n] - a.base) / 4 + x.at;
            const uint32_t target = l.address[size_t(x.to.fn)] + 4 * uint32_t(x.to.word), w = a.w[at];
            const int32_t d = int32_t(target - a.addr(at));
            if ((w >> 26) == 16) { if (d < -0x8000 || d > 0x7FFF) { std::fprintf(stderr, "bc out of range\n"); std::exit(1); } a.w[at] = (w & 0xFFFF0003u) | (uint32_t(d) & 0xFFFC); }
            else a.w[at] = (w & 0xFC000003u) | (uint32_t(d) & 0x03FFFFFC);
        }
        if (g.hle.empty()) l.cfg.extra_entries.insert(l.address[n]); else l.cfg.hle[l.address[n]] = g.hle;
        for (const auto& [at, to] : g.likely) l.cfg.likely[l.address[n] + 4 * uint32_t(at)] = l.address[size_t(to)];
        for (size_t at : g.full_sites) l.cfg.full_sync.insert(l.address[n] + 4 * uint32_t(at));
    }
    for (size_t n = 0; n < functions.size(); ++n) if (functions[n].fall >= 0) {
        const Func& next = functions[size_t(functions[n].fall)];
        if (l.address[size_t(functions[n].fall)] != l.address[n] + 4 * uint32_t(functions[n].code.size())) { std::fprintf(stderr, "fall-through not adjacent\n"); std::exit(1); }
        if (next.hle == "NatFull") l.cfg.full_sync.insert(l.address[size_t(functions[n].fall)]);
    }
    l.cfg.hle_reads = {"NatReads", "NatWrites"};
    l.cfg.hle_writes["NatWrites"] = {{'r', 25}, {'r', 26}, {'f', 22}};
    l.cfg.hle_writes["NatSet"] = {{'r', 20}, {'f', 16}};
    l.code = a.w;
    return l;
}
std::vector<uint32_t> shuffled() {   // chains of functions that fall into each other stay together
    std::set<int> fallen;
    const auto after = [](const Func& g) { return g.fall >= 0 ? g.fall : g.near; };
    for (const Func& g : functions) if (after(g) >= 0) fallen.insert(after(g));
    std::vector<int> heads;
    for (size_t i = 0; i < functions.size(); ++i) if (!fallen.count(int(i))) heads.push_back(int(i));
    for (size_t i = heads.size(); i > 1; --i) std::swap(heads[i - 1], heads[size_t(below(int(i)))]);
    std::vector<uint32_t> order;
    for (int h : heads) for (int n = h; n >= 0; n = after(functions[size_t(n)])) order.push_back(uint32_t(n));
    return order;
}
// The text of each Vita function with addresses written as "function+instruction", which two layouts of one program share.
std::map<int, std::string> per_function(const uc::Output& out, const Laid& l) {
    std::map<uint32_t, int> at;
    for (size_t n = 0; n < functions.size(); ++n) at[l.address[n]] = int(n);
    const uint32_t first = at.begin()->first, end = first + 4 * uint32_t(l.code.size());
    std::map<int, std::string> r;
    for (const auto& [name, text] : out.files) {
        if (name.rfind("game_", 0) != 0 || name == "game_table.cpp" || name == "game_decl.h") continue;
        std::string s;
        int owner = -1;
        for (size_t i = 0; i < text.size();) {
            char* stop = nullptr;
            const unsigned long v = i + 8 <= text.size() ? std::strtoul(text.substr(i, 8).c_str(), &stop, 16) : 0;
            if (v >= first && v <= end && text.compare(i, 2, "80") == 0) {
                auto it = at.upper_bound(uint32_t(v));
                --it;
                if (owner < 0) owner = it->second;
                // the address just past this function belongs to whatever the layout put there
                if (uint32_t(v) == l.address[size_t(owner)] + 4 * uint32_t(functions[size_t(owner)].code.size()) && s.size() >= 12 && s.compare(s.size() - 12, 12, "ppc::trap(0x") == 0) s += "<end>";
                else s += "<" + std::to_string(it->second) + "+" + std::to_string((v - it->first) / 4) + ">";
                i += 8;
            } else s += text[i++];
        }
        r[owner] += s;
    }
    return r;
}
// Lays the program out twice, checks that the order of the functions changes nothing, and writes the files.
int write(const std::vector<int>& roots, const char* path, int parts) {
    // Two layouts: the analysis must not depend on callees coming before or after their callers.
    const Laid one = layout(shuffled()), two = layout(shuffled());
    uc::EmitStats st; uc::VitaStats vs;
    std::vector<uint8_t> dol;
    uc::DolImage parsed;
    const auto translate = [&](const Laid& l, uc::Program& p) {
        dol = make_dol(l.code);
        parsed = uc::parse_dol(dol).image;
        p.img = uc::Image{dol, &parsed}; p.cfg = l.cfg; p.an = uc::analyze(p.img, l.cfg);
    };
    {
        uc::Program p1, p2;
        uc::EmitStats s1, s2; uc::VitaStats v1, v2;
        translate(one, p1); const auto a = per_function(uc::emit_program_vita(p1, 1, s1, v1), one);
        translate(two, p2); const auto b = per_function(uc::emit_program_vita(p2, 1, s2, v2), two);
        for (const auto& [n, text] : a) {
            const auto it = b.find(n);
            if (it != b.end() && it->second == text) continue;
            std::istringstream x(text), y(it == b.end() ? std::string() : it->second);
            std::string p, q;
            while (std::getline(x, p)) { std::getline(y, q); if (p != q) break; }
            std::fprintf(stderr, "function order changes the translation of function %d (%s):\n  %s\n  %s\n", n, functions[size_t(n)].shape.c_str(), p.c_str(), q.c_str());
            return 1;
        }
    }
    uc::Program p;
    translate(one, p);

    // Several files, which compile side by side: <out> has the natives and the tables, <out without .cpp>.partNN.cpp the functions.
    const std::string preamble = std::string("// made by tools/vitacheck_gen\n#include \"dispatch.h\"\n#include <cstring>\n") + kPoison + "#include \"ppc_vita.h\"\n";
    std::string stem = path;
    if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".cpp") == 0) stem.resize(stem.size() - 4);
    uc::Output outputs[2] = {uc::emit_program(p, 60, st), uc::emit_program_vita(p, 60, st, vs)};
    const uc::MergeStats merged = uc::merge_small_functions(outputs[1], 40);
    std::string decls[2], tables[2];
    int part = 0;
    for (int mode = 0; mode < 2; ++mode) {
        const std::string space = mode ? "namespace vita {\n" : "namespace normal {\n";
        for (const auto& [name, text] : outputs[mode].files) {
            if (name == "game_decl.h") decls[mode] = stripped(text) + decls[mode];
            else if (name == "leaf_inline.h") decls[mode] += stripped(text);
            else if (name == "game_table.cpp") tables[mode] = stripped(text);
        }
        for (const auto& [name, text] : outputs[mode].files) {
            if (name == "game_decl.h" || name == "game_table.cpp" || name == "leaf_inline.h") continue;
            std::string body = stripped(text);
            // this build has UC_VITA_CODE, where call_indirect is for native code: the normal translation means the plain call
            if (!mode) for (size_t at = 0; (at = body.find("uc::call_indirect(", at)) != std::string::npos;) body.replace(at, 18, "uc::call_translated(");
            char tail[24]; std::snprintf(tail, sizeof tail, ".part%02d.cpp", part++);
            std::ofstream o(stem + tail, std::ios::binary);
            o << preamble << space << decls[mode] << body << "}\n";
            if (!o) { std::fprintf(stderr, "cannot write a part of %s\n", path); return 1; }
        }
    }
    if (parts && part > parts) { std::fprintf(stderr, "%d parts are needed\n", part); return 1; }
    for (; part < parts; ++part) { char tail[24]; std::snprintf(tail, sizeof tail, ".part%02d.cpp", part); std::ofstream(stem + tail) << "// empty\n"; }
    std::ofstream out(path, std::ios::binary);
    out << preamble << kNatives;
    out << "namespace normal {\n" << decls[0] << tables[0] << native_text(one.cfg, "uc::call_translated") << "}\n";
    out << "namespace vita {\n" << decls[1] << tables[1] << native_text(one.cfg, "uc::call_indirect") << "}\n";
    out << "struct VitaCheck { uint32_t address; void (*normal)(ppc::Ctx&); void (*vita)(ppc::Ctx&); const char* shape; };\nextern const VitaCheck vita_checks[] = {\n";
    char line[256];
    for (int r : roots) {
        const uint32_t a = one.address[size_t(r)];
        std::snprintf(line, sizeof line, "  {0x%08Xu, normal::fn_%08X, vita::fn_%08X, \"%s\"},\n", a, a, a, functions[size_t(r)].shape.c_str()); out << line;
    }
    out << "};\nextern const size_t vita_check_count = " << roots.size() << ";\n";
    out << "struct VitaTable { const uc::FnEntry* functions; size_t count; uint32_t begin, end; };\nextern const VitaTable vita_tables[] = {\n"
           "  {normal::uc_functions, normal::uc_function_count, normal::uc_text_begin, normal::uc_text_end},\n  {vita::uc_functions, vita::uc_function_count, vita::uc_text_begin, vita::uc_text_end}};\n";
    out << "extern const uint32_t vita_pointers[] = {";
    for (const Ref& r : pointers) out << one.address[size_t(r.fn)] + 4 * uint32_t(r.word) << "u, ";
    out << "0u};\nextern const size_t vita_pointer_count = " << pointers.size() << ";\n";
    out.close();
    size_t errors = 0, declared = 0;
    for (const auto& e : vs.errors) {   // with the shape of the function the error names
        const size_t in = e.find(" in ");
        const uint32_t at = in == std::string::npos ? 0u : uint32_t(std::strtoul(e.c_str() + in + 4, nullptr, 16));
        const char* shape = "";
        for (size_t n = 0; n < functions.size(); ++n) if (one.address[n] <= at && at < one.address[n] + 4 * uint32_t(functions[n].code.size())) shape = functions[n].shape.c_str();
        // NatSet and NatWrites declare a whole register and write its first half, which is all their callers save: the comparison at run time covers them.
        const std::string s = shape;
        if ((s.find("NatSet") != s.npos && e.ends_with("without a restore: ps1:f16")) || (s.find("NatWrites") != s.npos && e.ends_with("without a restore: ps1:f22"))) { ++declared; continue; }
        ++errors;
        std::fprintf(stderr, "vita check: (%s) %s\n", shape, e.c_str());
    }
    if (!out) { std::fprintf(stderr, "cannot write %s\n", path); return 1; }
    std::map<std::string, int> counts, root_counts;
    for (const Func& g : functions) ++counts[g.shape];
    for (const auto& [name, n] : counts) std::printf("shape %4d  %s\n", n, name.c_str());
    std::printf("functions %zu  roots %zu  pointers %zu  secondary-entries %zu  fallthrough-tails %zu  indirect-tails %zu  full-sites %zu  dropped-saves %zu  dropped-restores %zu  likely %zu  merged-functions %zu  merged-calls %zu  declared-only %zu\n",
                functions.size(), roots.size(), pointers.size(), st.secondary_entries / 2, st.fallthrough_tail / 2, st.indirect_tail / 2, one.cfg.full_sync.size(), vs.dropped_saves, vs.dropped_restores, one.cfg.likely.size(), merged.functions, merged.sites, declared);
    return errors ? 1 : 0;   // the counts are printed for a rejected translation too
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: vitacheck_gen <out.cpp> [seed] [off,...]\n"); return 2; }
    rng.seed(argc > 2 ? unsigned(std::strtoul(argv[2], nullptr, 10)) : 1u);
    const std::string offs = std::string(",") + (argc > 3 ? argv[3] : "") + ",";
    const auto has = [&](const char* s) { return offs.find(std::string(",") + s + ",") != std::string::npos; };
    off_tail_reads = has("tail-reads"); off_tail_full = has("tail-full"); off_cr_indirect = has("cr-indirect"); on_leaky_pointers = has("leaky-pointers"); on_ps1_args = has("ps1-args"); on_leaky_after_epilogue = has("leaky-after-epilogue");
    size_t count = 0;
    const auto* const* list = ppc::all_ops(count);
    for (size_t i = 0; i < count; ++i) ops[list[i]->name] = list[i];

    halves_and_doubles(!has("wide"));
    if (!has("only-halves")) program();
    std::vector<int> roots;
    for (const Callable& c : doubles) roots.push_back(c.fn);
    if (!has("only-halves")) for (int i = 0; i < 250; ++i) roots.push_back(add("one instruction", Root, [&](Build& b) { b.a.emit(random_op()); dump(b.a); b.a.emit(enc::blr); }));   // names the operation when it is wrong
    if (!has("only-halves")) for (int i = 0; i < 16; ++i) roots.push_back(add("straight code", Root, [&](Build& b) { body(8 + below(40), {}); dump(b.a); b.a.emit(enc::blr); }));
    for (const Shape& s : shapes) for (int i = 0; i < s.roots; ++i) roots.push_back(add(s.name, Root, [&](Build& b) {
        b.direct_only = s.direct_only; b.indirect_only = s.indirect_only;
        body(3 + below(10), s.use); call(one_of(s.use)); body(1 + below(8), s.use); call(one_of(s.use)); body(below(8), s.use); dump(b.a); b.a.emit(enc::blr);
    }));

    return write(roots, argv[1], argc > 4 ? std::atoi(argv[4]) : 0);
}
