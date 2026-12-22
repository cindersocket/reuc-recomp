// Writes a C++ file with random PowerPC functions translated twice, by the normal emitter and by the Vita one (translator --target vita). tests/test_ppc_vita.cpp runs
// both on the same registers and memory and compares what they leave. usage: vitacheck_gen <out.cpp> [seed]
#include "dol_builder.h"
#include "ppc/insn.h"
#include "ppc/isa.h"
#include "ppc_enc.h"
#include "translator/emit_vita.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <random>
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
int any() { if (level == Leaf) { const int r = below(8); return r ? r + 2 : 0; } const int r = below(23); return r == 0 ? 0 : r < 11 ? r + 2 : r + 3; }   // 0, 3-9; 0, 3-12, 14-25
int ptr() { return level == Leaf ? pick({11, 12}) : pick({28, 29}); }
int index() { return level == Leaf ? 10 : 27; }
int sgl() { const int r = below(level == Leaf ? 8 : 14); return r < 8 ? r : r + 6; }
int dbl() { const int r = below(level == Leaf ? 6 : 12); return r < 6 ? r + 8 : r + 14; }
int crf() { return level == Root ? below(8) : pick({0, 1, 5, 6, 7}); }
int crb() { return 4 * crf() + below(4); }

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
        case 10: return below(3) == 0 ? word("mcrf", f(crf() << 2, crf() << 2)) : level == Root && below(2) ? word("mfcr", f(any())) : word("mtcrf", f(any()) | uint32_t(below(256) & (level == Root ? 0xFF : 0xC7)) << 12);
        case 11: return below(2) ? word("mtspr", f(any()) | 9u << 16) : word("mfspr", f(any()) | pick({9u, 1u}) << 16);   // CTR, XER (not written: the Vita mode reads XER[SO] as 0)
        case 12: return word(pick({"lwz", "lhz", "lha", "lbz", "stw", "sth", "stb", "lwzu", "lbzu", "lhzu", "lhau", "stwu", "stbu", "sthu"}), f(any(), ptr()) | uint32_t(d4));
        case 13: return word(pick({"lwzx", "lhzx", "lhax", "lbzx", "stwx", "sthx", "stbx", "lwbrx", "lhbrx", "stwbrx", "sthbrx"}), f(any(), ptr(), index()));
        case 14: return level != Leaf && below(8) == 0 ? word("stmw", f(28, ptr()) | uint32_t(d4)) : word(pick({"lfs", "stfs", "lfsu", "stfsu"}), f(sgl(), ptr()) | uint32_t(d4));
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
    const auto real = [&](int r) { a.emit(word(r >= 8 && r < 14 && below(2) ? "lfd" : "lfs", f(r, 13) | (uint32_t(from()) & 0xFFFC))); };
    a.emit(enc::lwz(0, from(), 13)); a.emit(word("mtcrf", f(0) | 0xC7u << 12)); a.emit(enc::mtctr(0)); a.emit(word("addic", f(0, 0) | uint32_t(below(65536))));
    for (int r = entry ? 11 : 5; r <= 12; ++r) a.emit(enc::lwz(r, from(), 13));
    real(0); for (int r = entry ? 9 : 2; r < 14; ++r) real(r);
    if (!entry && level != Leaf) return;
    if (level == Middle) { for (int r = 14; r < 32; ++r) a.emit(enc::lwz(r, from(), 13)); for (int r = 14; r < 26; ++r) real(r); }
    const int p = level == Leaf ? 11 : 28;
    a.emit(enc::addi(p, 13, -0x6000)); a.emit(enc::addi(p + 1, 13, -0x5C00)); a.emit(enc::li(index(), 8 * below(40)));
}
std::vector<std::pair<size_t, uint32_t>> calls;   // instruction, number of the function it calls
void call(enc::Asm& a, uint32_t f) { calls.push_back({a.emit(0), f}); }
uint32_t one_of(const std::vector<uint32_t>& l) { return l[size_t(below(int(l.size())))]; }
void body(enc::Asm& a, int length, const std::vector<uint32_t>& callees) {
    size_t skip = 0; int left = 0;
    for (int i = 0; i < length; ++i) {
        if (!left && below(9) == 0) { skip = a.emit(0); left = 1 + below(6); }
        else if (!callees.empty() && below(9) == 0) { call(a, one_of(callees)); fresh(a, false); }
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
std::string inside(const uc::Output& out) {   // the declarations and functions without their include lines and the table
    std::string s;
    for (const auto& [name, text] : out.files) {
        if (name == "game_table.cpp") continue;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) if (line.empty() || line[0] != '#') s += line + "\n";
    }
    return s;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: vitacheck_gen <out.cpp> [seed]\n"); return 2; }
    rng.seed(argc > 2 ? unsigned(std::strtoul(argv[2], nullptr, 10)) : 1u);
    size_t count = 0;
    const auto* const* list = ppc::all_ops(count);
    for (size_t i = 0; i < count; ++i) ops[list[i]->name] = list[i];

    enc::Asm a;
    // Functions are numbered here and laid out in random order: the analysis must not depend on callees coming before or after their callers.
    std::vector<std::function<void()>> functions;
    std::vector<uint32_t> leaves, savers, middles, roots;
    const auto add = [&](std::vector<uint32_t>& kind, Level l, std::function<void()> emit) { kind.push_back(uint32_t(functions.size())); functions.push_back([l, emit] { level = l; emit(); }); };
    const auto leave = [&](int frame) { a.emit(enc::lwz(0, frame + 4, 1)); a.emit(enc::mtlr(0)); a.emit(enc::addi(1, 1, frame)); a.emit(enc::blr); };
    const auto enter = [&](int frame) { a.emit(enc::stwu(1, -frame, 1)); a.emit(enc::mflr(0)); a.emit(enc::stw(0, frame + 4, 1)); };
    for (int i = 0; i < 16; ++i) add(leaves, Leaf, [&, i] {
        fresh(a, true); body(a, 4 + below(14), {});
        if (i % 4 == 0) { a.emit(enc::bc(12, crb(), 12)); a.emit(enc::addi(20, 9, 77)); a.emit(word("fmr", f(16, 0, 1))); }
        results(a); a.emit(enc::blr);
    });
    for (int i = 0; i < 16; ++i) add(savers, Middle, [&, i] {   // functions with a frame that save what they must preserve, in the compiler's ways
        const bool words = i & 1;
        enter(512);
        if (words) for (int r = 14; r < 32; ++r) a.emit(enc::stw(r, 16 + 4 * r, 1)); else a.emit(word("stmw", f(14, 1) | 72u));
        for (int r = 14; r < 26; ++r) { a.emit(word("stfd", f(r, 1) | uint32_t(160 + 16 * (r - 14)))); a.emit(enc::psq_st(r, 168 + 16 * (r - 14), 1, 0, 0)); }
        fresh(a, true); a.emit(enc::mr(14 + below(6), 3));
        body(a, 10 + below(25), leaves); results(a);
        for (int r = 14; r < 26; ++r) { a.emit(enc::psq_l(r, 168 + 16 * (r - 14), 1, 0, 0)); a.emit(word("lfd", f(r, 1) | uint32_t(160 + 16 * (r - 14)))); }
        if (words) for (int r = 14; r < 32; ++r) a.emit(enc::lwz(r, 16 + 4 * r, 1)); else a.emit(word("lmw", f(14, 1) | 72u));
        leave(512);
    });
    for (int i = 0; i < 16; ++i) add(middles, Leaf, [&, i] {   // functions that use no preserved register themselves, above a callee that does; half of them also call one that changes some for the caller
        enter(16);
        fresh(a, true); body(a, 4 + below(8), {});
        call(a, one_of(savers)); fresh(a, false); body(a, 2 + below(6), {});
        if (i & 1) { call(a, leaves[size_t(4 * below(4))]); fresh(a, false); body(a, 2 + below(6), leaves); }
        results(a);
        leave(16);
    });
    middles.insert(middles.end(), savers.begin(), savers.end());
    std::vector<uint32_t> callees = middles; callees.insert(callees.end(), leaves.begin(), leaves.end());
    for (int i = 0; i < 250; ++i) add(roots, Root, [&] { a.emit(random_op()); dump(a); a.emit(enc::blr); });   // one instruction each: names the operation when it is wrong
    for (int i = 0; i < 48; ++i) add(roots, Root, [&, i] { body(a, 8 + below(40), i < 16 ? std::vector<uint32_t>{} : callees); dump(a); a.emit(enc::blr); });

    uc::Config cfg;
    std::vector<uint32_t> order(functions.size()), address(functions.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = uint32_t(i);
    for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(below(int(i)))]);
    for (uint32_t n : order) { address[n] = a.here(); cfg.extra_entries.insert(a.here()); functions[n](); }
    for (const auto& [at, n] : calls) a.patch_bl(at, address[n]);
    for (uint32_t& r : roots) r = address[r];

    const auto dol = make_dol(a.w);
    const auto parsed = uc::parse_dol(dol);
    uc::Program p;
    p.img = uc::Image{dol, &parsed.image}; p.cfg = cfg; p.an = uc::analyze(p.img, cfg);
    uc::EmitStats st; uc::VitaStats vs;
    std::ofstream out(argv[1], std::ios::binary);
    out << "// made by tools/vitacheck_gen\n#include \"dispatch.h\"\n#include \"ppc_vita.h\"\nnamespace normal {\n" << inside(uc::emit_program(p, 1000, st)) << "}\nnamespace vita {\n" << inside(uc::emit_program_vita(p, 1000, st, vs)) << "}\n"
        << "struct VitaCheck { uint32_t address; void (*normal)(ppc::Ctx&); void (*vita)(ppc::Ctx&); };\nextern const VitaCheck vita_checks[] = {\n";
    char line[128];
    for (uint32_t r : roots) { std::snprintf(line, sizeof line, "  {0x%08Xu, normal::fn_%08X, vita::fn_%08X},\n", r, r, r); out << line; }
    out << "};\nextern const size_t vita_check_count = " << roots.size() << ";\n";
    out.close();
    for (const auto& e : vs.errors) std::fprintf(stderr, "vita check: %s\n", e.c_str());
    if (!vs.errors.empty()) return 1;
    if (!out) { std::fprintf(stderr, "cannot write %s\n", argv[1]); return 1; }
    return 0;
}
