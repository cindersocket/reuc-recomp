#include "translator/emit_vita.h"
#include "ppc/insn.h"
#include "ppc/isa.h"
#include "translator/emit_shared.h"
#include "translator/vita_check.h"
#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace uc {
namespace {
using namespace vita;
std::string moves(char way, const Regs& set) {   // the macros at the end of ppc_vita.h
    std::string s;
    const auto put = [&](const char* bank, size_t i) { s += std::string(1, way) + bank + "(" + std::to_string(i) + ") "; };
    for (size_t i = 0; i < kCount; ++i) if (set[i]) {
        if (i < kF) put("r", i); else if (i < kP) put("f", i - kF); else if (i < kCr) put("p", i - kP); else if (i < kCtr) put("c", i - kCr); else put(i == kCtr ? "t" : "x", 0);
    }
    return s;
}

// ---- what one instruction reads and writes ----
bool in(const std::string& n, std::initializer_list<const char*> list) { return std::any_of(list.begin(), list.end(), [&](const char* s) { return n == s; }); }
bool starts(const std::string& n, const char* s) { return n.rfind(s, 0) == 0; }
bool ends(const std::string& n, const char* s) { const size_t k = std::string(s).size(); return n.size() >= k && n.compare(n.size() - k, k, s) == 0; }

struct Effect {
    Regs use, def;
    uint32_t as_double = 0, as_single = 0;                       // FPRs the instruction handles as a double / as a single
    std::vector<std::pair<unsigned, unsigned>> copies;           // FPR copies (to, from) that work for both
};

Effect effect(const ppc::OpInfo& op, uint32_t w) {
    using ppc::Kind;
    Effect e;
    const std::string n = op.name;
    const unsigned t = ppc::t(w), a = ppc::a(w), b = ppc::b(w), c = ppc::c(w);
    const auto ur = [&](unsigned i) { e.use.set(i); };
    const auto dr = [&](unsigned i) { e.def.set(i); };
    const auto base = [&] { if (a) ur(a); };
    const auto uf = [&](std::initializer_list<unsigned> l) { for (unsigned i : l) e.use.set(kF + i); };
    const auto up = [&](std::initializer_list<unsigned> l) { for (unsigned i : l) e.use.set(kP + i); };
    const auto single = [&](std::initializer_list<unsigned> l) { for (unsigned i : l) e.as_single |= 1u << i; };
    const auto twice = [&](std::initializer_list<unsigned> l) { for (unsigned i : l) e.as_double |= 1u << i; };
    const auto df = [&](unsigned i, bool both) { e.def.set(kF + i); if (both) e.def.set(kP + i); };
    const bool fp = n[0] == 'f' || starts(n, "ps_") || starts(n, "mtfs") || n == "mffs";
    if (op.rc && ppc::rc(w)) e.def.set(kCr + (fp ? 1 : 0));
    if (ends(n, "_") && !op.rc) e.def.set(kCr);   // andi. andis. addic. stwcx.

    switch (op.kind) {
        case Kind::NONE: case Kind::AB:
            if (starts(n, "dcbz")) { base(); ur(b); }
            return e;
        case Kind::CRF: e.use.set(kCa); e.def.set(kCa); e.def.set(kCr + ppc::crfd(w)); return e;   // mcrxr
        case Kind::MCRF:
            if (n == "mcrf") { e.use.set(kCr + ppc::crfs(w)); e.def.set(kCr + ppc::crfd(w)); } else if (n == "mcrfs") e.def.set(kCr + ppc::crfd(w));
            return e;
        case Kind::CRB:
            e.def.set(kCr + (t >> 2));
            if ((n == "crxor" || n == "creqv") && t == a && a == b && (t >> 2) == 1) return e;   // the flag before a call with variable arguments: the whole field is set
            e.use.set(kCr + (t >> 2)); e.use.set(kCr + (a >> 2)); e.use.set(kCr + (b >> 2));
            return e;
        case Kind::MTCRF:
            if (n == "mtfsf") { uf({b}); twice({b}); return e; }
            ur(t); for (unsigned i = 0; i < 8; ++i) if (ppc::crm(w) & (0x80u >> i)) e.def.set(kCr + i);
            return e;
        case Kind::SPR: {
            const uint32_t s = ppc::spr(w);
            if (n == "mtspr") { ur(t); if (s == 9) e.def.set(kCtr); else if (s == 1) e.def.set(kCa); }
            else { dr(t); if (n == "mfspr") { if (s == 9) e.use.set(kCtr); else if (s == 1) e.use.set(kCa); } }
            return e;
        }
        case Kind::CMP: case Kind::CMPS: case Kind::CMPU:
            e.def.set(kCr + ppc::crfd(w));
            if (starts(n, "fcmp") || ends(n, "0")) uf({a, b});
            else if (ends(n, "1")) up({a, b});
            else { ur(a); if (op.kind == Kind::CMP) ur(b); }
            if (starts(n, "ps_")) single({a, b});
            return e;
        case Kind::PSQ: case Kind::PSQX: {
            const bool x = op.kind == Kind::PSQX, one = x ? (w >> 10) & 1 : (w >> 15) & 1, store = starts(n, "psq_st"), update = ends(n, "u") || ends(n, "ux");
            if (update) { ur(a); dr(a); } else base();
            if (x) ur(b);
            single({t});
            if (store) { uf({t}); if (!one) up({t}); } else df(t, true);
            return e;
        }
        case Kind::RRM: ur(t); if (n == "rlwimi") ur(a); dr(a); return e;
        case Kind::RRRM: ur(t); ur(b); dr(a); return e;
        case Kind::RRU: ur(t); dr(a); return e;
        case Kind::R:
            if (n == "mtmsr") ur(t); else if (n == "mfmsr") dr(t); else if (n == "mfcr") { dr(t); e.use |= span(kCr, 0, 7); } else if (n == "mffs") { df(t, false); twice({t}); }
            return e;
        case Kind::RR:
            if (in(n, {"cntlzw", "extsb", "extsh"})) { ur(t); dr(a); return e; }
            ur(a); dr(t);
            if (n != "neg") { e.use.set(kCa); e.def.set(kCa); }
            return e;
        default: break;
    }
    if (n == "tw" || n == "twi") return e;
    // loads and stores
    static const std::set<std::string> loads{"lwz", "lbz", "lhz", "lha"}, stores{"stw", "stb", "sth"}, floats{"lfs", "lfd", "stfs", "stfd"};
    if (n == "lmw" || n == "stmw") { base(); for (unsigned i = t; i < 32; ++i) n == "lmw" ? dr(i) : ur(i); return e; }
    if (in(n, {"lwarx", "lwbrx", "lhbrx"})) { base(); ur(b); dr(t); return e; }
    if (in(n, {"stwcx_", "stwbrx", "sthbrx"})) { base(); ur(b); ur(t); return e; }
    if (n == "stfiwx") { base(); ur(b); uf({t}); twice({t}); return e; }
    for (const char* tail : {"", "u", "x", "ux"}) {
        if (!ends(n, tail)) continue;
        const std::string stem = n.substr(0, n.size() - std::string(tail).size());
        const bool load = loads.count(stem) != 0, store = stores.count(stem) != 0, real = floats.count(stem) != 0;
        if (!load && !store && !real) continue;
        if (tail[0] == 'u') ur(a); else base();
        if (op.kind == Kind::RRR) ur(b);
        if (load) dr(t); else if (store) ur(t);
        else { if (stem[0] == 'l') df(t, stem == "lfs"); else uf({t}); if (ends(stem, "s")) single({t}); else twice({t}); }
        if (tail[0] == 'u') dr(a);
        return e;
    }
    if (fp) {
        if (op.kind == Kind::RB) {   // t, b
            uf({b});
            if (starts(n, "ps_")) { up({b}); df(t, true); single({t, b}); }
            else if (n == "frsp") { df(t, true); single({t}); twice({b}); }
            else if (n == "fres" || n == "fsqrts") { df(t, true); single({t, b}); }
            else if (starts(n, "fctiw")) { df(t, false); twice({t}); }
            else if (n == "frsqrte") df(t, false);
            else { df(t, false); e.copies.push_back({t, b}); }   // fmr fneg fabs fnabs
            return e;
        }
        if (starts(n, "ps_")) {
            df(t, true);
            if (starts(n, "ps_merge")) { e.use.set((n[8] == '0' ? kF : kP) + a); e.use.set((n[9] == '0' ? kF : kP) + b); single({t, a, b}); return e; }
            if (n == "ps_sum0" || n == "ps_sum1") { uf({a}); up({b}); e.use.set((n == "ps_sum0" ? kP : kF) + c); single({t, a, b, c}); return e; }
            uf({a}); up({a}); single({t, a});
            if (op.kind != Kind::RAC) { uf({b}); up({b}); single({b}); }
            if (op.kind != Kind::RRR) {
                if (!ends(n, "1")) uf({c});
                if (!ends(n, "0")) up({c});
                single({c});
            }
            return e;
        }
        if (n == "fsel") { uf({a, b, c}); df(t, false); e.copies.push_back({t, b}); e.copies.push_back({t, c}); return e; }
        const bool s = ends(n, "s");
        const auto mark = [&](std::initializer_list<unsigned> l) { if (s) single(l); else twice(l); };
        uf({a}); mark({t, a});
        if (op.kind != Kind::RAC) { uf({b}); mark({b}); }
        if (op.kind != Kind::RRR) { uf({c}); mark({c}); }
        df(t, s);
        return e;
    }
    // integer
    if (op.kind == Kind::RRS) {   // addi addis addic addic. subfic mulli
        if (n == "addi" || n == "addis") base(); else ur(a);
        if (in(n, {"addic", "addic_", "subfic"})) e.def.set(kCa);
        dr(t); return e;
    }
    if (in(n, {"and", "andc", "or", "orc", "xor", "nor", "nand", "eqv", "slw", "srw", "sraw", "srawi"})) {
        ur(t); if (n != "srawi") ur(b); dr(a);
        if (starts(n, "sraw")) e.def.set(kCa);
        return e;
    }
    ur(a); ur(b); dr(t);   // add subf mullw ...
    if (in(n, {"adde", "subfe"})) e.use.set(kCa);
    if (in(n, {"addc", "subfc", "adde", "subfe"})) e.def.set(kCa);
    return e;
}

// ---- functions ----
// Why a register matters at some point: an instruction reads it; it may be an argument of a call whose callee is unknown (or native); or a caller may read it after the
// function returns. Only the first needs the value in the local copy. For the others the context must be right, which it is without any work as long as the function does
// not write the register itself.
struct Live {
    Regs read, argument, result;
    Regs all() const { return read | argument | result; }
    bool operator==(const Live&) const = default;
    Live& operator|=(const Live& o) { read |= o.read; argument |= o.argument; result |= o.result; return *this; }
};
struct Node {
    Effect fx;
    bool trap = false;        // no translation: stops the program
    bool drop = false;        // a save or restore of a preserved register: nothing to do, the caller keeps it in its own copy
    bool sure = true;         // a call that always happens
    Regs restored;            // by the guest restore it drops
    Regs junk;                // restored by it although the save was dropped: not matched, so the value is not the guest's
    Regs out, in;             // the moves emitted around its call or exit
    Live after;               // live after the instruction
    Regs dirty;               // before it: registers whose value in the context is out of date
    Regs entry;               // before it: preserved registers whose guest value is the one at entry again (or still), whatever the local copy holds
    Regs early;               // of those, the ones put back in the context before the jump out of the function at this instruction
};
struct Fn {
    const Function* f = nullptr;
    std::vector<uint32_t> words;
    std::vector<CrNode> flow;
    std::vector<Node> nodes;
    Callee fall_tail;
    Regs saved;               // preserved registers the function saves itself
    Regs def;                 // registers a caller can find changed
    Live live_in;             // on entry (at any entry)
    Regs returned;            // read by callers after a return
    Regs written;             // by its own instructions
    Regs end_dirty;           // out of date in the context where it falls into the next function
    Regs published, kept;     // preserved registers it stores in the context; those it saves on entry and puts back at every exit
    Regs fall_out;
    Regs end_entry, fall_early;   // Node::entry and Node::early where it falls into the next function
    uint32_t singles = 0;
    Regs loads;               // copied from the context on entry
    uint32_t wide_in = 0, wide_out = 0;   // FPRs that can hold more than single precision on entry, and when the function returns
    std::vector<uint32_t> wide;           // the same before each instruction
    bool hardware = false;
};

// _savegpr_N and its siblings: SaveGpr14 .. RestFpr31 in project/hle.cfg
struct Helper { bool ok = false, save = false, fpr = false; unsigned first = 0; };
Helper helper(const Program& p, const Callee& c) {
    Helper h;
    if (c.kind != Callee::Hle) return h;
    const auto it = p.cfg.hle.find(c.entry);
    if (it == p.cfg.hle.end()) return h;
    const std::string& n = it->second;
    if (n.size() != 9 || !(starts(n, "SaveGpr") || starts(n, "RestGpr") || starts(n, "SaveFpr") || starts(n, "RestFpr"))) return h;
    h.ok = true; h.save = n[0] == 'S'; h.fpr = n[4] == 'F'; h.first = unsigned(std::strtoul(n.c_str() + 7, nullptr, 10));
    return h;
}
Regs helper_regs(const Helper& h) { return span(h.fpr ? kF : 0, h.first, 31); }

struct Vita {
    const Program& p;
    EmitStats& st;
    VitaStats& vs;
    std::vector<Fn> fns;
    std::unordered_map<uint32_t, size_t> index;       // function entry -> fns
    std::unordered_map<uint32_t, size_t> entry_index; // any entry point -> what the check calls it
    std::unordered_map<uint32_t, Live> entry_live;    // address -> registers live on entry

    Vita(const Program& program, EmitStats& stats, VitaStats& vita) : p(program), st(stats), vs(vita) {
        for (const auto& f : p.an.functions) if (!p.cfg.hle.count(f.entry) && f.end > f.entry) { index[f.entry] = fns.size(); fns.push_back(read(f)); }
        find_hardware();
        changed_registers();
        for (auto& fn : fns) unchanged(fn);
        liveness();
        for (auto& fn : fns) { stale(fn); entry_values(fn); }
        wide_values();
        for (auto& fn : fns) float_class(fn);
    }

    static Regs hle_changes(const Program& p, uint32_t entry, uint32_t pc) {
        Regs r = kVolatile;
        const auto name = p.cfg.hle.find(entry);
        if (name == p.cfg.hle.end()) return r;
        const auto it = p.cfg.hle_writes.find(name->second);
        if (it == p.cfg.hle_writes.end()) return r;
        for (const auto& w : it->second) if (!w.site || w.site == pc) { if (w.bank == 'r') r.set(w.index); else { r.set(kF + w.index); r.set(kP + w.index); } }
        return r;
    }
    // pc: the call site
    Regs changes(const Callee& c, uint32_t pc) const {
        if (c.kind == Callee::Direct) { const auto it = index.find(c.fn); const Regs d = it == index.end() ? kVolatile : fns[it->second].def; return p.cfg.noreturn.count(c.fn) ? d & ~kPreserved : d; }
        if (const Helper h = helper(p, c); h.ok) return h.save ? Regs{} : helper_regs(h);
        return c.kind == Callee::Hle ? hle_changes(p, c.entry, pc) : c.kind == Callee::Indirect ? kVolatile : Regs{};
    }
    static uint32_t at(const Fn& fn, size_t i) { return fn.f->entry + uint32_t(i) * 4; }
    Live reads(const Callee& c) const {
        if (c.kind == Callee::Direct) { const auto it = entry_live.find(c.entry); return it == entry_live.end() ? Live{} : it->second; }
        if (const Helper h = helper(p, c); h.ok) return {(h.save ? helper_regs(h) : Regs{}) | span(0, 11, 11), {}, {}};
        return c.kind == Callee::None ? Live{} : Live{{}, kArguments, {}};
    }
    // Preserved registers that a call can change, on some path or as far as the analysis can tell. The caller reads them back, so the context must hold its values before.
    Regs maybe_kept(const Callee& c, uint32_t pc) const { return helper(p, c).ok ? Regs{} : changes(c, pc) & kPreserved; }
    // Is there native code behind this call that looks at its caller's preserved registers?
    bool full(const Callee& c, uint32_t pc) const {
        if (p.cfg.full_sync.count(pc) || (c.kind == Callee::Direct && p.cfg.full_sync.count(c.entry))) return true;
        const auto name = c.kind == Callee::Hle ? p.cfg.hle.find(c.entry) : p.cfg.hle.end();
        return name != p.cfg.hle.end() && p.cfg.hle_reads.count(name->second);
    }

    Fn read(const Function& f) {
        Fn fn;
        fn.f = &f;
        fn.flow = cr_nodes(p, f);
        fn.nodes.resize(fn.flow.size()); fn.words.resize(fn.flow.size());
        for (size_t i = 0; i < fn.nodes.size(); ++i) {
            const uint32_t pc = f.entry + uint32_t(i) * 4;
            uint32_t w = 0; p.img.word(pc, w); fn.words[i] = w;
            const ppc::OpInfo* op = ppc::decode(w);
            Node& nd = fn.nodes[i]; const CrNode& cr = fn.flow[i];
            const std::string name = op ? op->name : "";
            nd.trap = !op || ((name == "twi" || name == "tw") && ppc::t(w) == 31) || (op->sub == ppc::Sub::X9 && ppc::oe(w)) || op->kind == ppc::Kind::UNSUP;
            if (nd.trap) continue;
            using ppc::Kind;
            if (op->kind == Kind::BC || op->kind == Kind::BCLR || op->kind == Kind::BCCTR || op->kind == Kind::BR || op->kind == Kind::SC) {
                for (unsigned k = 0; k < 8; ++k) if (cr.use >> k & 1) nd.fx.use.set(kCr + k);
                const uint32_t bo = op->kind == Kind::BR || op->kind == Kind::SC ? 20 : ppc::bo(w);
                const bool counts = !(bo & 4) && op->kind != Kind::BCCTR;
                if (counts) { nd.fx.use.set(kCtr); nd.fx.def.set(kCtr); }
                if (op->kind == Kind::BCCTR) nd.fx.use.set(kCtr);
                nd.sure = !counts && (bo & 16);
            } else {
                nd.fx = effect(*op, w);
                if (name == "mfcr") { nd.fx.use &= ~span(kCr, 0, 7); for (unsigned k = 0; k < 8; ++k) if (cr.use >> k & 1) nd.fx.use.set(kCr + k); }
            }
        }
        uint32_t last = 0; p.img.word(f.end - 4, last);
        if (!is_terminator_word(last) && p.an.is_entry(f.end)) fn.fall_tail = resolve_callee(p, f, f.end);
        if (p.cfg.hardware.count(f.entry)) fn.hardware = true;
        drop_saves(fn);
        for (const auto& nd : fn.nodes) fn.written |= nd.fx.def;
        return fn;
    }

    // Functions that access hardware registers (0xCC000000-0xCDFFFFFF): those that build such an address, and those that load one from a small-data variable
    // where some function stores one. A pointer passed as an argument is not found: `hardware` in vita.cfg, and UC_VITA_AUDIT reports what is missing.
    void find_hardware() {
        std::set<uint32_t> variables;   // r13 offsets
        for (auto& fn : fns) {
            uint32_t holds = 0;         // registers with a hardware address, in program order
            for (size_t i = 0; i < fn.nodes.size(); ++i) {
                const uint32_t w = fn.words[i];
                if (fn.nodes[i].trap) continue;
                const std::string n = ppc::decode(w)->name;
                if (n == "stw" && ppc::a(w) == 13 && (holds >> ppc::t(w) & 1)) variables.insert(w & 0xFFFF);
                const bool derived = (n == "addi" || n == "ori") && (holds >> (n == "addi" ? ppc::a(w) : ppc::t(w)) & 1);
                for (unsigned r = 0; r < 32; ++r) if (fn.nodes[i].fx.def[r]) holds &= ~(1u << r);
                if (n == "addis" && ppc::a(w) == 0 && (w & 0xFE00) == 0xCC00) { holds |= 1u << ppc::t(w); fn.hardware = true; }
                if (derived) holds |= 1u << (n == "addi" ? ppc::t(w) : ppc::a(w));
            }
        }
        for (auto& fn : fns)
            for (size_t i = 0; i < fn.nodes.size(); ++i)
                if (!fn.nodes[i].trap && ppc::a(fn.words[i]) == 13 && std::string(ppc::decode(fn.words[i])->name) == "lwz" && variables.count(fn.words[i] & 0xFFFF)) fn.hardware = true;
    }

    // The prologue's saves of preserved registers and the restores that match them.
    void drop_saves(Fn& fn) {
        const std::set<uint32_t> labels = function_labels(p, *fn.f);
        std::map<std::pair<unsigned, int32_t>, size_t> slots;   // base register and offset -> what is saved there
        std::set<unsigned> indexed;                             // FPRs saved with psq_stx
        Regs written;
        bool aligned = false;                                   // the frame of a function with aligned locals: saves through r12, restores through r10
        for (size_t i = 0; i < fn.nodes.size(); ++i) {
            const ppc::OpInfo* op = fn.nodes[i].trap ? nullptr : ppc::decode(fn.words[i]);
            if (!op || !starts(op->name, "stwu") || ppc::a(fn.words[i]) != 1) continue;
            fn.saved.set(1);   // a function that pushes a frame pops it
            if (std::string(op->name) == "stwux") aligned = true;
        }
        const auto frame = [&](unsigned a) { return a == 1 || a == 11 || (aligned && a == 12); };
        const auto restores = [&](unsigned a) { return a == 1 || a == 11 || (aligned && a == 10); };
        for (size_t i = 0; i < fn.nodes.size(); ++i) {
            const uint32_t pc = fn.f->entry + uint32_t(i) * 4, w = fn.words[i];
            Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i];
            if ((i && labels.count(pc)) || nd.trap || flow.taken != CrNode::NoJump || !flow.fall) break;
            if (flow.call.kind != Callee::None) {
                const Helper h = helper(p, flow.call);
                if (!h.ok || !h.save || (written & helper_regs(h)).any()) break;
                nd.drop = true; fn.saved |= helper_regs(h);
                continue;
            }
            const std::string n = ppc::decode(w)->name;
            const unsigned t = ppc::t(w), a = ppc::a(w);
            const size_t bank = n == "stw" || n == "stmw" ? 0 : n == "stfd" ? kF : n == "psq_st" || n == "psq_stx" ? kP : kCount;
            if (bank != kCount && t >= 14 && frame(a) && !written[bank + t] && !(bank == kP && written[kF + t])) {
                nd.drop = true;
                const int32_t d = n == "psq_st" ? int32_t(w << 20) >> 20 : ppc::simm(w);
                if (n == "psq_stx") indexed.insert(t); else for (unsigned k = t; k < (n == "stmw" ? 32u : t + 1); ++k) slots[{a, d + int32_t(k - t) * 4}] = bank + k;
                for (unsigned k = t; k < (n == "stmw" ? 32u : t + 1); ++k) fn.saved.set(bank + k);
                continue;
            }
            written |= nd.fx.def;
        }
        if (fn.saved.none()) return;
        for (unsigned k = 14; k < 32; ++k) if (fn.saved[kF + k]) fn.saved.set(kP + k);   // ps1 of a register saved as a double: nobody can rely on it
        for (size_t i = 0; i < fn.nodes.size(); ++i) {
            Node& nd = fn.nodes[i]; const uint32_t w = fn.words[i];
            if (nd.trap || nd.drop) continue;
            if (const Helper h = helper(p, fn.flow[i].call); h.ok && !h.save && (helper_regs(h) & ~fn.saved).none()) { nd.drop = true; nd.restored = helper_regs(h); continue; }
            const std::string n = ppc::decode(w)->name;
            const unsigned t = ppc::t(w), a = ppc::a(w);
            const size_t bank = n == "lwz" || n == "lmw" ? 0 : n == "lfd" ? kF : n == "psq_l" ? kP : kCount;
            if (n == "psq_lx" && restores(a) && indexed.count(t)) { nd.drop = true; nd.restored.set(kP + t); }
            if (bank == kCount || t < 14 || !restores(a)) continue;
            const auto slot = slots.find({a == 10 ? 12 : a, n == "psq_l" ? int32_t(w << 20) >> 20 : ppc::simm(w)});
            if (slot == slots.end() || slot->second != bank + t) continue;
            nd.drop = true;
            for (unsigned k = t; k < (n == "lmw" ? 32u : t + 1); ++k) { nd.restored.set(bank + k); if (bank == kF) nd.restored.set(kP + k); }
        }
        uint32_t copies = 1u << 1;   // registers that hold the frame: r1 and what is moved out of it
        for (uint32_t w : fn.words) if (w >> 26 == 31 && (w >> 1 & 0x3FF) == 444 && ppc::t(w) == ppc::b(w) && (copies >> ppc::t(w) & 1)) copies |= 1u << ppc::a(w);
        for (size_t i = 0; i < fn.nodes.size(); ++i) {   // restores that stay (through a copy of the frame pointer) although their slot was never written
            Node& nd = fn.nodes[i]; const uint32_t w = fn.words[i];
            if (nd.trap || nd.drop) continue;
            const std::string n = ppc::decode(w)->name;
            const size_t bank = n == "lwz" || n == "lmw" ? 0 : n == "lfd" ? kF : n == "psq_l" ? kP : kCount;
            if (n == "psq_lx" && indexed.count(ppc::t(w))) nd.junk.set(kP + ppc::t(w));
            const unsigned a = ppc::a(w);
            if (bank == kCount || ppc::t(w) < 14 || !(copies >> a & 1)) continue;   // a load through any other pointer is data
            const int32_t d = n == "psq_l" ? int32_t(w << 20) >> 20 : ppc::simm(w);
            for (const auto& [at_, saved] : slots) if (at_.second == d && saved == bank + ppc::t(w))
                for (unsigned k = ppc::t(w); k < (n == "lmw" ? 32u : ppc::t(w) + 1); ++k) { nd.junk.set(bank + k); if (bank == kF) nd.junk.set(kP + k); }
        }
        for (auto& nd : fn.nodes) if (nd.drop) nd.fx = {};
    }

    void changed_registers() {
        for (auto& fn : fns) { for (const auto& nd : fn.nodes) fn.def |= nd.fx.def; fn.def &= ~fn.saved; }   // before any caller looks: the sets only grow
        for (bool again = true; again;) {
            again = false;
            for (auto& fn : fns) {
                Regs d = fn.def;
                for (size_t i = 0; i < fn.nodes.size(); ++i) {
                    if (!fn.nodes[i].drop) d |= changes(fn.flow[i].call, at(fn, i));
                    if (fn.flow[i].taken == CrNode::Tail) d |= changes(fn.flow[i].tail, at(fn, i));
                    else if (fn.flow[i].taken == CrNode::IndirectTail) d |= kVolatile;
                }
                d |= changes(fn.fall_tail, fn.f->end);
                d &= ~fn.saved;
                if (d != fn.def) { fn.def = d; again = true; }
            }
        }
    }

    // Forward, on every path: which preserved registers have their value of the entry. A restore of the guest brings it back.
    void unchanged(Fn& fn) const {
        const size_t n = fn.nodes.size();
        std::vector<char> reached(n + 1, 0);
        bool again = true;
        const auto to = [&](size_t i, const Regs& e) {
            Regs& at_ = i < n ? fn.nodes[i].entry : fn.end_entry;
            const Regs now = reached[i] ? at_ & e : e;
            if (!reached[i] || now != at_) { reached[i] = 1; at_ = now; again = true; }
        };
        to(0, kPreserved);
        if (const auto s = p.an.secondary.find(fn.f->entry); s != p.an.secondary.end()) for (uint32_t t : s->second) if (t >= fn.f->entry && t < fn.f->end) to((t - fn.f->entry) / 4, kPreserved);
        while (again) {
            again = false;
            for (size_t i = 0; i < n; ++i) {
                if (!reached[i]) continue;
                const Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i];
                Regs e = ((nd.entry & ~nd.fx.def) | nd.restored) & ~nd.junk;
                if (!nd.drop) e &= ~changes(flow.call, at(fn, i));
                if (flow.fall) to(i + 1, e);
                if (flow.taken == CrNode::Internal) to(size_t(flow.target), e);
                for (int t : flow.table) to(size_t(t), e);
            }
        }
    }
    // Preserved registers that must be right in the context when the function jumps to this code.
    Regs tail_needs(const Callee& c, uint32_t pc) const { return kPreserved & (reads(c).all() | maybe_kept(c, pc) | (full(c, pc) ? kPreserved : Regs{})); }
    // What such a jump stores. Not a register that has its value of the entry again: the local copy can still hold the function's own.
    Regs tail_out(const Fn& fn, const Regs& dirty, const Regs& entry, const Callee& c, uint32_t pc) const {
        Node nd; nd.dirty = dirty;
        return (passed(nd, c, pc, true) | (dirty & end_live(fn))) & ~(entry & fn.saved);
    }

    // Wanted by callers when the function returns. CR2-CR4 always: a function puts them back with mtcrf, an ordinary write to the analysis, and a caller through a
    // pointer, which nothing here knows of, relies on that.
    Regs end_live(const Fn& fn) const { return (fn.returned | kResults | span(kCr, 2, 4)) & fn.def; }
    Live tail_live(const Fn& fn, const Callee& c, uint32_t pc) const { return before_call({{}, {}, end_live(fn)}, c, pc, true, full(c, pc)); }
    Live before_call(Live l, const Callee& c, uint32_t pc, bool sure, bool all_preserved = false) const {
        if (sure) {
            const Regs changed = changes(c, pc);
            l.read &= ~changed; l.result &= ~changed;
            if (!helper(p, c).ok) l.argument &= kPreserved & ~changed;   // after a call only its results can be arguments, and those are the callee's; preserved registers live on
        }
        Live r = reads(c);
        if (c.kind == Callee::Direct) { r.argument |= r.result; r.result.reset(); }   // the callee needs the context right, no more
        // A register the callee reads must be in the context, not in the local copy.
        if (!helper(p, c).ok) { r.argument |= r.read; r.read.reset(); }
        r.argument |= all_preserved ? kPreserved : maybe_kept(c, pc);
        l |= r;
        return l;
    }

    void liveness() {
        std::vector<std::vector<Live>> before(fns.size());
        for (size_t k = 0; k < fns.size(); ++k) before[k].resize(fns[k].nodes.size());
        const auto caller_reads = [&](const Callee& c, const Regs& live) {
            const auto it = index.find(c.fn);
            if (c.kind != Callee::Direct || it == index.end()) return false;
            Regs& to = fns[it->second].returned; const Regs old = to;
            to |= live & fns[it->second].def; return to != old;
        };
        const auto enter = [&](Fn& fn, uint32_t address, const Live& live) { Live& to = entry_live[address]; const Live old = to; to |= live; fn.live_in |= live; return !(to == old); };
        for (bool changed = true; changed;) {
            changed = false;
            for (size_t k = 0; k < fns.size(); ++k) {
                Fn& fn = fns[k]; auto& live = before[k];
                const size_t n = fn.nodes.size();
                const Live at_end = fn.fall_tail.kind == Callee::None ? Live{} : tail_live(fn, fn.fall_tail, fn.f->end);
                for (bool again = true; again;) {
                    again = false;
                    for (size_t i = n; i-- > 0;) {
                        Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i];
                        Live o;
                        if (flow.fall) o |= i + 1 < n ? live[i + 1] : at_end;
                        switch (flow.taken) {
                            case CrNode::Internal: o |= live[size_t(flow.target)]; break;
                            case CrNode::Return: o |= Live{{}, {}, end_live(fn)}; break;
                            case CrNode::Tail: o |= tail_live(fn, flow.tail, at(fn, i)); break;
                            case CrNode::IndirectTail: o |= tail_live(fn, {Callee::Indirect, 0, 0}, at(fn, i)); break;
                            default: break;
                        }
                        for (int t : flow.table) o |= live[size_t(t)];
                        nd.after = o;
                        if (flow.call.kind != Callee::None && !nd.drop) o = before_call(o, flow.call, at(fn, i), nd.sure, full(flow.call, at(fn, i)));
                        o.read = nd.fx.use | (o.read & ~nd.fx.def); o.argument &= ~nd.fx.def; o.result &= ~nd.fx.def;
                        if (!(o == live[i])) { live[i] = o; again = true; }
                    }
                }
                if (n) {
                    // Code it jumps to may need the value of the entry of a register the function has used for itself.
                    Live kept;
                    for (size_t i = 0; i < n; ++i) {
                        const auto jump = fn.flow[i].taken;
                        if (jump == CrNode::Tail || jump == CrNode::IndirectTail) kept.argument |= fn.nodes[i].entry & fn.saved & tail_needs(jump == CrNode::Tail ? fn.flow[i].tail : Callee{Callee::Indirect, 0, 0}, at(fn, i));
                    }
                    if (fn.fall_tail.kind != Callee::None) kept.argument |= fn.end_entry & fn.saved & tail_needs(fn.fall_tail, fn.f->end);
                    live[0] |= kept;
                    if (const auto s = p.an.secondary.find(fn.f->entry); s != p.an.secondary.end()) for (uint32_t t : s->second) if (t >= fn.f->entry && t < fn.f->end) live[(t - fn.f->entry) / 4] |= kept;
                    changed |= enter(fn, fn.f->entry, live[0]);
                    if (const auto s = p.an.secondary.find(fn.f->entry); s != p.an.secondary.end())
                        for (uint32_t t : s->second) if (t >= fn.f->entry && t < fn.f->end) changed |= enter(fn, t, live[(t - fn.f->entry) / 4]);
                }
                for (size_t i = 0; i < n; ++i) {
                    const Live& after = fn.nodes[i].after;
                    if (!fn.nodes[i].drop) changed |= caller_reads(fn.flow[i].call, after.read | after.result | (after.argument & kPassedOn));
                    if (fn.flow[i].taken == CrNode::Tail) changed |= caller_reads(fn.flow[i].tail, fn.returned | kResults);
                }
                changed |= caller_reads(fn.fall_tail, fn.returned | kResults);
            }
        }
    }

    // What the local copy needs at a point where the context holds the current values. The context can be out of date only for registers the function writes.
    Regs loaded(const Fn& fn, const Live& live) const { return live.read | ((live.argument | live.result) & fn.written); }
    // Registers to write to the context before a call or a jump out of the function.
    Regs passed(const Node& nd, const Callee& c, uint32_t pc, bool tail = false) const {
        if (helper(p, c).ok) return nd.dirty & reads(c).all();
        if (tail && c.kind == Callee::Hle) return nd.dirty;   // native code that continues this function: it can use any register
        return nd.dirty & (reads(c).all() | maybe_kept(c, pc) | (c.kind == Callee::Direct ? Regs{} : span(kCr, 1, 1) | span(kP, 1, 8)) | (full(c, pc) ? kPreserved : Regs{}));
    }
    // Registers to read back after a call.
    Regs back(const Fn& fn, const Node& nd, const Callee& c, uint32_t pc) const {
        Live after = nd.after;
        if (!helper(p, c).ok) after.argument &= kPassedOn;
        return loaded(fn, after) & (c.kind == Callee::Indirect ? kResults : changes(c, pc));
    }

    void stale(Fn& fn) {
        const size_t n = fn.nodes.size();
        for (bool again = true; again;) {
            again = false;
            const auto flow_to = [&](size_t i, const Regs& d) { Regs& to = i < n ? fn.nodes[i].dirty : fn.end_dirty; const Regs old = to; to |= d; if (to != old) again = true; };
            for (size_t i = 0; i < n; ++i) {
                Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i];
                Regs d = nd.dirty | nd.fx.def;
                if (flow.call.kind != Callee::None && !nd.drop) {
                    Regs after = d & ~passed(nd, flow.call, at(fn, i));
                    after &= ~changes(flow.call, at(fn, i)) & ~back(fn, nd, flow.call, at(fn, i));
                    d = nd.sure ? after : d | after;
                }
                d &= ~kThrough;
                if (flow.fall) flow_to(i + 1, d);
                if (flow.taken == CrNode::Internal) flow_to(size_t(flow.target), d);
                for (int t : flow.table) flow_to(size_t(t), d);
            }
        }
    }

    // What is copied in on entry: what the function reads, and what it stores in the context at a point that some path reaches without having written the local copy
    // (the moves are the same on every path). Anything else the context holds better than the copy could, a preserved register with all its bits.
    void entry_values(Fn& fn) const {
        const size_t n = fn.nodes.size();
        std::vector<Regs> unset(n);
        std::vector<char> reached(n, 0);
        Regs stored;
        bool again = true;
        const auto to = [&](size_t i, const Regs& r) { if (i < n && (!reached[i] || (unset[i] | r) != unset[i])) { reached[i] = 1; unset[i] |= r; again = true; } };
        to(0, ~Regs{});
        if (const auto s = p.an.secondary.find(fn.f->entry); s != p.an.secondary.end()) for (uint32_t t : s->second) if (t >= fn.f->entry && t < fn.f->end) to((t - fn.f->entry) / 4, ~Regs{});
        while (again) {
            again = false;
            for (size_t i = 0; i < n; ++i) {
                if (!reached[i]) continue;
                const Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i];
                const uint32_t pc = at(fn, i);
                Regs u = unset[i] & ~nd.fx.def;
                if (flow.call.kind != Callee::None && !nd.drop) {
                    stored |= passed(nd, flow.call, pc) & u;
                    if (nd.sure) u &= ~back(fn, nd, flow.call, pc);
                }
                if (flow.taken == CrNode::Return) stored |= (nd.dirty | (nd.fx.def & ~kThrough)) & end_live(fn) & u;
                if (flow.taken == CrNode::Tail || flow.taken == CrNode::IndirectTail) {
                    const Callee c = flow.taken == CrNode::Tail ? flow.tail : Callee{Callee::Indirect, 0, 0};
                    stored |= tail_out(fn, nd.dirty, nd.entry, c, pc) & u;
                }
                if (flow.fall) {
                    if (i + 1 < n) to(i + 1, u);
                    else if (fn.fall_tail.kind != Callee::None) stored |= tail_out(fn, fn.end_dirty, fn.end_entry, fn.fall_tail, fn.f->end) & u;
                }
                if (flow.taken == CrNode::Internal) to(size_t(flow.target), u);
                for (int t : flow.table) to(size_t(t), u);
            }
        }
        fn.loads = fn.live_in.read | stored;
    }

    // Where values that are not rounded to single precision go: from the instructions that compute with doubles, through copies, arguments and results. A function that takes
    // such an argument must keep it as a double even if it only uses it with single-precision instructions (they round their result, not their operands).
    static uint32_t fprs(const Regs& r) { uint32_t m = 0; for (unsigned i = 0; i < 32; ++i) if (r[kF + i]) m |= 1u << i; return m; }
    uint32_t wide_after(const Callee& c, uint32_t pc, uint32_t before, uint32_t indirect_out) const {
        if (c.kind == Callee::None || helper(p, c).ok) return before;
        const uint32_t changed = fprs(changes(c, pc));
        uint32_t out = ~0u;   // a native function: unknown
        if (c.kind == Callee::Indirect) out = indirect_out;
        else if (c.kind == Callee::Direct) { const auto it = index.find(c.fn); if (it != index.end()) out = fns[it->second].wide_out; }
        return (before & ~changed) | (out & changed);
    }
    void wide_values() {
        std::set<size_t> called;   // directly; the others are reached through pointers
        const auto note = [&](const Callee& c) { if (c.kind == Callee::Direct) if (const auto it = index.find(c.fn); it != index.end()) called.insert(it->second); };
        for (auto& fn : fns) { fn.wide.assign(fn.nodes.size(), 0); for (const auto& f : fn.flow) { note(f.call); note(f.tail); } note(fn.fall_tail); }
        uint32_t indirect_in = 0, indirect_out = 0;
        bool changed = true;
        const auto grow = [&](uint32_t& to, uint32_t m) { if ((to | m) != to) { to |= m; changed = true; } };
        const auto enter = [&](const Callee& c, uint32_t m) {
            if (c.kind == Callee::Indirect) grow(indirect_in, m & fprs(kArguments));
            else if (c.kind == Callee::Direct) if (const auto it = index.find(c.fn); it != index.end()) grow(fns[it->second].wide_in, m);
        };
        while (changed) {
            changed = false;
            for (size_t k = 0; k < fns.size(); ++k) {
                Fn& fn = fns[k]; const size_t n = fn.nodes.size();
                if (!called.count(k)) { grow(fn.wide_in, indirect_in); grow(indirect_out, fn.wide_out); }
                if (!n) continue;
                grow(fn.wide[0], fn.wide_in);
                if (const auto s = p.an.secondary.find(fn.f->entry); s != p.an.secondary.end()) for (uint32_t t : s->second) if (t >= fn.f->entry && t < fn.f->end) grow(fn.wide[(t - fn.f->entry) / 4], fn.wide_in);
                for (size_t i = 0; i < n; ++i) {
                    const Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i];
                    uint32_t w = fn.wide[i];
                    if (flow.call.kind != Callee::None && !nd.drop) { enter(flow.call, w); const uint32_t a = wide_after(flow.call, at(fn, i), w, indirect_out); w = nd.sure ? a : w | a; }
                    else for (unsigned r = 0; r < 32; ++r) {
                        if (!nd.fx.def[kF + r]) continue;
                        bool is_wide = !nd.fx.def[kP + r];   // the instructions that round set both halves
                        if (is_wide && !nd.fx.copies.empty()) { is_wide = false; for (const auto& [to, from] : nd.fx.copies) if (to == r) is_wide |= fn.wide[i] >> from & 1; }
                        w = is_wide ? w | 1u << r : w & ~(1u << r);
                    }
                    if (flow.fall) { if (i + 1 < n) grow(fn.wide[i + 1], w); else if (fn.fall_tail.kind != Callee::None) { enter(fn.fall_tail, w); grow(fn.wide_out, wide_after(fn.fall_tail, fn.f->end, w, indirect_out)); } }
                    if (flow.taken == CrNode::Internal) grow(fn.wide[size_t(flow.target)], w);
                    if (flow.taken == CrNode::Return) grow(fn.wide_out, w);
                    if (flow.taken == CrNode::Tail || flow.taken == CrNode::IndirectTail) { const Callee c = flow.taken == CrNode::Tail ? flow.tail : Callee{Callee::Indirect, 0, 0}; enter(c, w); grow(fn.wide_out, wide_after(c, at(fn, i), w, indirect_out)); }
                    for (int t : flow.table) grow(fn.wide[size_t(t)], w);
                }
            }
        }
    }

    // A register is kept as a pair of 32-bit floats when nothing in the function handles it as a double. A copy whose source is a double needs a double;
    // a register that is only copied or compared is a single when the copy is used as one, else a double.
    void float_class(Fn& fn) {
        uint32_t twice = 0, single = 0;
        std::vector<std::pair<unsigned, unsigned>> copies;
        for (const auto& nd : fn.nodes) { twice |= nd.fx.as_double; single |= nd.fx.as_single; copies.insert(copies.end(), nd.fx.copies.begin(), nd.fx.copies.end()); }
        for (size_t i = 0; i < fn.nodes.size(); ++i) {   // a wide value that is loaded into the local copy, or computed
            const Node& nd = fn.nodes[i]; const uint32_t after = i + 1 < fn.nodes.size() ? fn.wide[i + 1] : 0;
            if (fn.flow[i].call.kind != Callee::None && !nd.drop) twice |= after & fprs(back(fn, nd, fn.flow[i].call, at(fn, i)));
            else if (nd.fx.copies.empty()) twice |= after & fprs(nd.fx.def & ~(nd.fx.def >> (kP - kF)));
        }
        twice |= fn.wide_in & fprs(fn.loads);
        for (unsigned i = 14; i < 32; ++i) if (fn.loads[kF + i] || fn.loads[kP + i]) twice |= 1u << i;   // a caller's preserved register can hold anything
        const auto settle = [&] { for (bool again = true; again;) { again = false; for (const auto& [to, from] : copies) if ((twice >> from & 1) && !(twice >> to & 1)) { twice |= 1u << to; again = true; } } };
        settle();
        for (bool again = true; again;) {
            again = false;
            for (const auto& [to, from] : copies) {
                const uint32_t both = 1u << to | 1u << from;
                if ((single & both) && (single & both) != both) { single |= both; again = true; }
            }
        }
        twice |= ~single;
        settle();
        fn.singles = ~twice;
    }

    // ---- text ----
    static constexpr const char* kEarly = "@early";    // and a number: the registers put back before a jump out of the function
    std::vector<Regs*> earlies;                        // of the function being written
    static constexpr const char* kRestore = "@kept@";   // replaced once the whole function is written
    std::set<uint32_t> likely_used;   // `likely` lines that found their call
    // Any function through the table; the usual one of a `likely` line directly, which the C++ compiler can also merge into this one.
    std::string indirect_call(uint32_t pc, const std::string& address) {
        const std::string any = "uc::call_translated(c, " + address + ");";
        const auto usual = p.cfg.likely.find(pc);
        if (usual == p.cfg.likely.end() || !p.an.is_entry(usual->second)) return any;
        likely_used.insert(pc);
        return "if (" + address + " == 0x" + hex8(usual->second) + "u) [[likely]] { " + callee(p, usual->second) + "(c); } else { " + any + " }";
    }
    std::string call_text(Fn& fn, size_t i, const Callee& c, const std::string& invoke) {
        Node& nd = fn.nodes[i];
        const uint32_t pc = at(fn, i);
        nd.out = passed(nd, c, pc); nd.in = back(fn, nd, c, pc);
        fn.published |= nd.out;
        if (c.kind == Callee::Indirect && (nd.after.read & kVolatile & ~kResults).any()) ++vs.odd_indirect_results;
        vs.call_stores += nd.out.count(); vs.call_loads += nd.in.count();
        return moves('O', nd.out) + "c.lr = 0x" + hex8(pc + 4) + "u; " + invoke + " " + moves('I', nd.in);
    }
    std::string leave_text(Fn& fn, Node& nd, const Regs& dirty) {
        nd.out = dirty & end_live(fn);
        fn.published |= nd.out; vs.exit_stores += nd.out.count();
        return moves('O', nd.out) + kRestore + "return;";
    }
    std::string tail_text(Fn& fn, const Node& nd, Regs& out, Regs& early, const Callee& c, uint32_t pc, const std::string& invoke) {
        out = tail_out(fn, nd.dirty, nd.entry, c, pc);
        early = nd.entry & fn.saved & tail_needs(c, pc);
        earlies.push_back(&early);
        fn.published |= out; vs.exit_stores += out.count();
        return moves('O', out) + kEarly + num(unsigned(earlies.size() - 1)) + "@" + invoke + " " + kRestore + "return;";
    }
    std::string branch_text(Fn& fn, size_t i, uint32_t target, bool lk) {
        const uint32_t pc = fn.f->entry + uint32_t(i) * 4;
        const Target tk = classify(p, *fn.f, target);
        if (tk.kind == Target::Internal && !lk) return std::string(target <= pc ? "ppcv::poll(l); " : "") + "goto L_" + hex8(target) + ";";
        if (tk.kind == Target::Outside || (tk.kind == Target::Internal && target != fn.f->entry)) { ++st.traps_midfunc; return trap_str(pc, "branch target " + hex8(target) + " is not inside any translated function"); }
        const std::string invoke = (tk.kind == Target::Secondary ? sec_name(tk.owner, target) : callee(p, target)) + "(c);";
        return lk ? call_text(fn, i, fn.flow[i].call, invoke) : tail_text(fn, fn.nodes[i], fn.nodes[i].out, fn.nodes[i].early, fn.flow[i].tail, pc, invoke);
    }
    static std::string condition(uint32_t bo, uint32_t bi, std::string& pre) {
        std::string e;
        if (!(bo & 4)) { pre = "--l.ctr; "; e = (bo & 2) ? "l.ctr == 0" : "l.ctr != 0"; }
        if (!(bo & 16)) e += std::string(e.empty() ? "" : " && ") + ((bo & 8) ? "" : "!") + "ppcv::bit(l, " + num(bi) + ")";
        return e;
    }
    static std::string guarded(const std::string& cond, const std::string& pre, const std::string& act) { return cond.empty() ? pre + act : "{ " + pre + "if (" + cond + ") { " + act + " } }"; }

    std::string insn_text(Fn& fn, size_t i, const StoreGroups& groups) {
        using ppc::Kind;
        const uint32_t pc = fn.f->entry + uint32_t(i) * 4, w = fn.words[i];
        Node& nd = fn.nodes[i];
        ++st.instructions;
        const ppc::OpInfo* op = ppc::decode(w);
        if (!op) { ++st.invalid; return trap_str(pc, "illegal or data word " + hex8(w)); }
        const std::string name = op->name;
        if (nd.trap) {
            if (op->kind == Kind::UNSUP) { ++st.unsupported; return trap_str(pc, "unsupported instruction " + name); }
            if (op->sub == ppc::Sub::X9 && ppc::oe(w)) { ++st.oe_traps; return trap_str(pc, "OE (overflow-enabled) form of " + name + " is not implemented"); }
            return trap_str(pc, "unconditional trap");
        }
        if (nd.drop) { ++(starts(name, "st") || starts(name, "psq_st") || (op->kind == Kind::BR && helper(p, fn.flow[i].call).save) ? vs.dropped_saves : vs.dropped_restores); return "/* kept by the caller */"; }
        std::string pre;
        switch (op->kind) {
            case Kind::SC: return "uc::hle_sc(c, 0x" + hex8(pc) + "u);";
            case Kind::BR: return branch_text(fn, i, ppc::aa(w) ? uint32_t(ppc::li(w)) : pc + uint32_t(ppc::li(w)), ppc::lk(w));
            case Kind::BC: {
                const std::string cond = condition(ppc::bo(w), ppc::bi(w), pre);
                return guarded(cond, pre, branch_text(fn, i, ppc::aa(w) ? uint32_t(ppc::bd(w)) : pc + uint32_t(ppc::bd(w)), ppc::lk(w)));
            }
            case Kind::BCLR: {
                const std::string cond = condition(ppc::bo(w), ppc::bi(w), pre);
                return guarded(cond, pre, ppc::lk(w) ? "{ const uint32_t t_ = c.lr; " + call_text(fn, i, fn.flow[i].call, indirect_call(pc, "t_")) + "}" : leave_text(fn, nd, nd.dirty | (nd.fx.def & ~kThrough)));
            }
            case Kind::BCCTR: {
                const std::string cond = condition(ppc::bo(w) | 4, ppc::bi(w), pre);
                if (ppc::lk(w)) return guarded(cond, pre, call_text(fn, i, fn.flow[i].call, indirect_call(pc, "l.ctr")));
                for (const auto& jt : p.an.jump_tables) {
                    if (jt.bctr_addr != pc) continue;
                    std::set<uint32_t> seen;
                    std::string s = "switch (l.ctr) { ";
                    for (uint32_t t : jt.targets) if (seen.insert(t).second) s += "case 0x" + hex8(t) + "u: goto L_" + hex8(t) + "; ";
                    return s + "default: " + trap_str(pc, "jump table index out of range") + " }";
                }
                if (std::find(p.an.unresolved_bctr.begin(), p.an.unresolved_bctr.end(), pc) != p.an.unresolved_bctr.end()) ++st.unresolved_bctr; else ++st.indirect_tail;
                return guarded(cond, pre, tail_text(fn, nd, nd.out, nd.early, {Callee::Indirect, 0, 0}, pc, "uc::call_translated(c, l.ctr);"));
            }
            default: break;
        }
        std::string text;
        if (name == "mfcr") {
            unsigned fields = 0; for (unsigned k = 0; k < 8; ++k) if (nd.fx.use[kCr + k]) fields |= 1u << k;
            text = "ppcv::op_mfcr<" + num(fields) + ">(l, " + num(ppc::t(w)) + ");";
        } else if (name == "lmw" || name == "stmw") {
            text = "ppcv::op_" + name + "<" + num(ppc::t(w)) + ">(l, " + num(ppc::a(w)) + ", " + num(ppc::simm(w)) + ");";
        } else if (op->kind == Kind::CRB && !nd.fx.use.any()) {   // see effect()
            text = "ppcv::field(l, 1, " + std::string(name == "creqv" ? num(8 >> (ppc::t(w) & 3)) : "0") + ");";
        } else {
            std::string a = op_args(*op, w);
            if (op->rc) a += (a.empty() ? "" : ", ") + std::string(ppc::rc(w) ? "true" : "false");
            text = "ppcv::op_" + name + (groups.members.count(pc) ? "_nb" : "") + "(l" + (a.empty() ? "" : ", " + a) + ");";
            if (const auto note = groups.note.find(pc); note != groups.note.end()) text = "ppcv::note_stores(l, " + note->second + "); " + text;
        }
        const Regs through = nd.fx.def & kThrough;
        return through.any() ? text + " " + moves('O', through) : text;
    }

    std::string function_text(Fn& fn) {
        const Function& f = *fn.f;
        const std::set<uint32_t> labels = function_labels(p, f);
        const StoreGroups groups = store_groups(p, f, labels, st);
        const auto secondary = p.an.secondary.find(f.entry);
        const bool has_secondary = secondary != p.an.secondary.end();
        std::ostringstream o;
        earlies.clear();
        const char* const cold = p.cfg.noopt.count(f.entry) ? "UC_VITA_COLD " : "";
        o << (has_secondary ? "static " : "") << cold << "void " << (has_secondary ? "body_" + hex8(f.entry) : fn_name(f.entry)) << "(ppc::Ctx& c" << (has_secondary ? ", uint32_t at" : "") << ") {\n  UC_ENTER(0x" << hex8(f.entry) << "u);\n";
        char mask[16]; std::snprintf(mask, sizeof mask, "0x%08Xu", fn.singles);
        o << "  ppcv::L<" << mask << ", " << (fn.hardware ? "true" : "false") << "> l(c); " << moves('I', fn.loads) << "\n";
        vs.entry_loads += fn.loads.count(); vs.hardware_functions += fn.hardware;
        const std::string head = o.str();
        o.str("");
        if (has_secondary) {
            o << "  switch (at) { ";
            for (uint32_t t : secondary->second) o << "case 0x" << hex8(t) << "u: goto L_" << hex8(t) << "; ";
            o << "default: break; }\n";
        }
        for (size_t i = 0; i < fn.nodes.size(); ++i) {
            const uint32_t pc = f.entry + uint32_t(i) * 4;
            if (labels.count(pc)) o << "L_" << hex8(pc) << ":;\n";
            o << "  /*" << hex8(pc) << "*/ { " << insn_text(fn, i, groups) << " }\n";
        }
        if (fn.fall_tail.kind != Callee::None) {
            ++st.fallthrough_tail;
            Node end; end.dirty = fn.end_dirty; end.entry = fn.end_entry;
            o << "  " << tail_text(fn, end, fn.fall_out, fn.fall_early, fn.fall_tail, f.end, callee(p, f.end) + "(c);") << "\n}\n";
        } else o << "  " << trap_str(f.end, "fell off the end of function " + hex8(f.entry)) << "\n}\n";
        if (has_secondary) {
            o << "void " << fn_name(f.entry) << "(ppc::Ctx& c) { body_" << hex8(f.entry) << "(c, 0); }\n";
            for (uint32_t t : secondary->second) { o << "void " << sec_name(f.entry, t) << "(ppc::Ctx& c) { body_" << hex8(f.entry) << "(c, 0x" << hex8(t) << "u); }\n"; ++st.secondary_entries; }
        }
        ++st.functions;
        return head + keep(fn, o.str());
    }

    // A function leaves the preserved registers it does not declare as changed exactly as the context held them: what it stores there for a callee, and what a
    // callee can change there, it takes back before it is left.
    std::string keep(Fn& fn, std::string body) {
        Regs touched = fn.published;
        for (size_t i = 0; i < fn.nodes.size(); ++i) {
            if (!fn.nodes[i].drop) touched |= changes(fn.flow[i].call, at(fn, i));
            if (fn.flow[i].taken == CrNode::Tail) touched |= changes(fn.flow[i].tail, at(fn, i));
        }
        touched |= changes(fn.fall_tail, fn.f->end);
        touched &= kPreserved & ~fn.def;
        std::string save, restore;
        const auto one = [&](const std::string& type, const std::string& name, const std::string& from) {
            save += "  const " + type + " " + name + " = " + from + ";\n";
            restore += from + " = " + name + "; ";
            ++vs.kept_registers;
        };
        for (unsigned i = 14; i < 32; ++i) {
            if (touched[i]) { fn.kept.set(i); one("uint32_t", "kr" + num(i), "c.r[" + num(i) + "]"); }
            if (touched[kF + i] || touched[kP + i]) { fn.kept.set(kF + i); fn.kept.set(kP + i); one("double", "kf" + num(i), "c.f[" + num(i) + "]"); one("double", "kp" + num(i), "c.ps1[" + num(i) + "]"); }
        }
        for (unsigned i = 2; i <= 4; ++i) if (touched[kCr + i]) { fn.kept.set(kCr + i); one("uint8_t", "kc" + num(i), "c.cr[" + num(i) + "]"); }
        for (size_t at_ = 0; (at_ = body.find(kEarly, at_)) != std::string::npos;) {
            const size_t number = at_ + std::string(kEarly).size(), end = body.find('@', number);
            Regs& early = *earlies[std::stoul(body.substr(number, end - number))];
            early &= fn.kept;   // the context still holds the others
            std::string text;
            for (unsigned i = 14; i < 32; ++i) {
                if (early[i]) text += "c.r[" + num(i) + "] = kr" + num(i) + "; ";
                if (early[kF + i]) text += "c.f[" + num(i) + "] = kf" + num(i) + "; ";
                if (early[kP + i]) text += "c.ps1[" + num(i) + "] = kp" + num(i) + "; ";
            }
            for (unsigned i = 2; i <= 4; ++i) if (early[kCr + i]) text += "c.cr[" + num(i) + "] = kc" + num(i) + "; ";
            body.replace(at_, end + 1 - at_, text); at_ += text.size();
        }
        const std::string mark = kRestore;
        for (size_t at_ = 0; (at_ = body.find(mark, at_)) != std::string::npos; at_ += restore.size()) { body.replace(at_, mark.size(), restore); if (!restore.empty()) ++vs.restore_points; }
        return save + body;
    }

    // Functions whose address the program holds anywhere: in its data, or built by lis with addi or ori. Too many is harmless here.
    std::set<uint32_t> taken_addresses() const {
        std::set<uint32_t> taken;
        for (const auto& s : p.img.dol->sections) for (uint32_t a = s.address; a + 4 <= s.address + s.size; a += 4) { uint32_t w; if (p.img.word(a, w) && index.count(w)) taken.insert(w); }
        for (const auto& fn : fns) {
            uint32_t high[32] = {}; uint32_t holds = 0;
            for (uint32_t w : fn.words) {
                const unsigned op = w >> 26, t = ppc::t(w), a = ppc::a(w);
                if (op == 15 && a == 0) { high[t] = w << 16; holds |= 1u << t; continue; }
                const unsigned from = op == 24 ? t : a;
                if ((op == 14 || op == 24) && (holds >> from & 1)) { const uint32_t v = op == 14 ? high[from] + uint32_t(int16_t(w)) : high[from] | (w & 0xFFFF); if (index.count(v)) taken.insert(v); }
            }
        }
        return taken;
    }

    CheckCall check_call(const Callee& c, uint32_t pc) const {
        CheckCall r;
        if (c.kind == Callee::None) return r;
        r.changes = changes(c, pc);
        if (const Helper h = helper(p, c); h.ok) { r.kind = CheckCall::Helper; r.needs = (h.save ? helper_regs(h) : Regs{}) | span(0, 11, 11); }
        else if (const auto it = c.kind == Callee::Direct ? entry_index.find(c.entry) : entry_index.end(); it != entry_index.end()) { r.kind = CheckCall::Function; r.fn = it->second; }
        else { r.kind = c.kind == Callee::Indirect ? CheckCall::Indirect : CheckCall::Native; r.needs = kArguments | (full(c, pc) ? kPreserved : Regs{}); }
        return r;
    }

    CheckResult check_moves() {
        const std::set<uint32_t> taken = taken_addresses();
        std::vector<CheckFn> out(fns.size());
        std::vector<std::pair<size_t, size_t>> more;   // function, node: each other entry point is checked as a function of its own
        for (size_t k = 0; k < fns.size(); ++k) {
            const uint32_t entry = fns[k].f->entry;
            entry_index[entry] = k;
            if (const auto s = p.an.secondary.find(entry); s != p.an.secondary.end())
                for (uint32_t t : s->second) if (t >= entry && t < fns[k].f->end) { entry_index[t] = fns.size() + more.size(); more.push_back({k, (t - entry) / 4}); }
        }
        for (size_t k = 0; k < fns.size(); ++k) {
            const Fn& fn = fns[k]; CheckFn& f = out[k];
            const uint32_t entry = fn.f->entry;
            f.entry = entry; f.address_taken = taken.count(entry); f.noreturn = p.cfg.noreturn.count(entry); f.def = fn.def; f.wanted = end_live(fn); f.kept = fn.kept; f.loads = fn.loads;
            f.nodes.resize(fn.nodes.size());
            for (size_t i = 0; i < fn.nodes.size(); ++i) {
                const Node& nd = fn.nodes[i]; const CrNode& flow = fn.flow[i]; CheckNode& n = f.nodes[i];
                const uint32_t pc = at(fn, i);
                n.use = nd.fx.use; n.def = nd.fx.def; n.restored = nd.restored; n.junk = nd.junk; n.out = nd.out; n.in = nd.in; n.early = nd.early; n.sure = nd.sure;
                n.fall = flow.fall && !nd.trap; n.returns = flow.taken == CrNode::Return;
                if (!nd.drop) n.call = check_call(flow.call, pc);
                if (flow.taken == CrNode::Tail) n.tail = check_call(flow.tail, pc);
                if (flow.taken == CrNode::IndirectTail) n.tail = check_call({Callee::Indirect, 0, 0}, pc);
                if (flow.taken == CrNode::Internal) n.next.push_back(size_t(flow.target));
                for (int t : flow.table) n.next.push_back(size_t(t));
            }
            f.fall_tail = check_call(fn.fall_tail, fn.f->end); f.fall_out = fn.fall_out; f.fall_early = fn.fall_early;
        }
        for (const auto& [k, node] : more) { CheckFn f = out[k]; f.first = node; f.address_taken = taken.count(at(fns[k], node)); out.push_back(std::move(f)); }
        return check(out);
    }
};
}  // namespace

Output emit_program_vita(const Program& p, size_t shard, EmitStats& st, VitaStats& vs) {
    Vita vita(p, st, vs);
    Output out = emit_files(p, shard, "#include \"ppc_vita.h\"\n", [&](const Function& f) { return vita.function_text(vita.fns[vita.index.at(f.entry)]); });
    CheckResult checked = vita.check_moves();
    vs.errors = std::move(checked.errors); vs.reads_undefined = checked.reads_undefined;
    for (const auto& [site, target] : p.cfg.likely) if (!vita.likely_used.count(site))
        vs.errors.push_back("likely " + hex8(site) + " " + hex8(target) + (p.an.is_entry(target) ? ": no indirect call at this address" : ": the target is not a function"));
    return out;
}
}  // namespace uc
