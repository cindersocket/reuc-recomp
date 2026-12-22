// Follows every register through the emitted moves, independently of the liveness analysis that chose them. Each copy (the local one and the context) is either
// right, undefined (a volatile register after a call that may have changed it: the ABI promises nothing) or wrong. An error is a wrong value that is read, stored,
// needed by a callee or left for a caller, and a preserved register that a function leaves changed without declaring it.
// Not covered: what native code really reads and writes (project/vita.cfg states it), values that reach a callee through a function pointer, the sets of changed
// registers of indirect calls beyond the check of functions whose address is taken, LR and the special registers, and the float/pair representation of a register.
#include "translator/vita_check.h"
#include <cstdio>
#include <deque>
#include <set>

namespace uc::vita {
namespace {
struct State {
    bool reached = false;
    Regs lbad, lu, cbad, cu;   // local copy / context: wrong, undefined
    Regs le, ce;               // ... is bit for bit what the context held on entry
    Regs gm;                   // the guest value is no longer the one at entry
    Regs md;                   // written on every path since entry
};
bool join(State& a, const State& b) {
    if (!b.reached) return false;
    if (!a.reached) { a = b; return true; }
    State n = a;
    n.lbad |= b.lbad; n.lu |= b.lu; n.cbad |= b.cbad; n.cu |= b.cu; n.le &= b.le; n.ce &= b.ce; n.gm |= b.gm; n.md &= b.md;
    const bool changed = n.lbad != a.lbad || n.lu != a.lu || n.cbad != a.cbad || n.cu != a.cu || n.le != a.le || n.ce != a.ce || n.gm != a.gm || n.md != a.md;
    a = n;
    return changed;
}
enum Fault { Reads, Stores, Needs, Returns, Changes, Unrestored, kFaults };
const char* const kFaultName[kFaults] = {"reads a wrong local copy", "stores a wrong local copy", "callee needs a register the context lacks", "context wrong at return", "preserved register left changed", "preserved register changed without a restore"};
// gives: right in the context after the function; needs: must be right in it before; sets: written on every path; takes: read before the function writes them
struct Summary { Regs gives, needs, sets, takes; };
struct Site { uint32_t pc; int kind; Regs regs; };
std::string names(const Regs& r) {
    std::string s;
    for (size_t i = 0; i < kCount; ++i) if (r[i]) s += i < kF ? " r" + std::to_string(i) : i < kP ? " f" + std::to_string(i - kF) : i < kCr ? " ps1:f" + std::to_string(i - kP) : i < kCtr ? " cr" + std::to_string(i - kCr) : i == kCtr ? " ctr" : " ca";
    return s;
}
struct Found {
    Regs any[kFaults], gives, sets, takes;
    std::vector<Site> sites;
    size_t undefined = 0;
};

struct Run {
    const std::vector<CheckFn>& fns;
    const std::vector<Summary>& sum;
    const CheckFn& f;
    const Summary& own;
    Found& found;
    bool report;
    uint32_t pc = 0;
    void fault(Fault k, const Regs& r) {
        if (r.none()) return;
        found.any[k] |= r;
        if (report) found.sites.push_back({pc, k, r});
    }
    void store(State& s, const Regs& out) {
        fault(Stores, out & s.lbad);
        s.cbad = (s.cbad & ~out) | (out & s.lbad); s.cu = (s.cu & ~out) | (out & s.lu); s.ce = (s.ce & ~out) | (out & s.le);
    }
    void call(State& s, const CheckCall& c, const Regs& out) {
        if (c.kind == CheckCall::Function) found.takes |= sum[c.fn].takes & ~s.md;
        store(s, out);
        fault(Needs, s.cbad & (c.kind == CheckCall::Function ? sum[c.fn].needs : c.needs));
        const Regs gives = c.kind == CheckCall::Function ? sum[c.fn].gives : c.kind == CheckCall::Indirect ? kResults : ~Regs{};
        // r3, r4 and f1 can hold a result only if the callee writes them on every path; otherwise they are as spent as the other volatile registers
        const Regs sets = c.kind == CheckCall::Function ? sum[c.fn].sets : c.kind == CheckCall::Indirect ? span(0, 3, 3) | span(kF, 1, 1) : kResults;
        const Regs loose = c.changes & kVolatile & ~(kResults & sets), hard = c.changes & ~loose;
        s.lbad = (s.lbad & ~loose) | hard; s.lu = (s.lu & ~hard) | loose;
        s.cbad = (s.cbad & ~c.changes) | (hard & ~gives); s.cu = (s.cu & ~c.changes) | (loose & ~gives);
        s.ce &= ~c.changes; s.gm |= c.changes;
        if (c.kind == CheckCall::Helper) return;
        s.md |= sets;
        const Regs spent = kVolatile & ~(kResults & sets);   // after a call the ABI promises nothing in them, whether the callee writes them or not
        s.lu |= s.lbad & spent; s.lbad &= ~spent; s.cu |= s.cbad & spent; s.cbad &= ~spent;
    }
    // Leaving the function: through a return (tail null) or by handing over to other code.
    void leave(State s, const CheckCall* tail, const Regs& out, const Regs& early = {}) {
        const Regs guarded = kPreserved & ~f.def;
        if (tail) {
            // Only what was saved on entry can be put back, and it is right only where the guest value is the one at entry.
            fault(Unrestored, early & ~f.kept);
            s.cbad = (s.cbad & ~early) | (early & s.gm); s.cu &= ~early; s.ce |= early;
        }
        if (tail) call(s, *tail, out);   // the code it goes on in may hold the restores
        else { store(s, out); fault(Unrestored, guarded & s.gm); }
        s.ce |= f.kept; s.cbad = (s.cbad & ~f.kept) | (f.kept & s.gm & (tail ? tail->changes : Regs{})); s.cu &= ~f.kept;
        // A result register that some path leaves unset, and that the function never reads, is not a result: the wish of a caller to have it is moot.
        fault(Returns, f.wanted & s.cbad & ~(kResults & ~own.sets & ~own.takes));
        fault(Changes, guarded & ~s.ce);
        found.gives &= ~s.cbad;
        found.sets &= s.md;
    }
    void node(const CheckNode& n, State& s) {
        found.takes |= n.use & ~s.md;
        fault(Reads, n.use & s.lbad);
        if (report && (n.use & s.lu & ~s.lbad).any()) ++found.undefined;
        s.md |= n.def;
        s.lbad &= ~n.def; s.lu &= ~n.def; s.le &= ~n.def; s.cu &= ~n.def; s.cbad |= n.def; s.gm |= n.def;
        const Regs through = n.def & kThrough;
        s.cbad &= ~through; s.ce &= ~through;
        s.lbad = (s.lbad & ~n.restored) | (n.restored & ~s.le); s.cbad = (s.cbad & ~n.restored) | (n.restored & ~s.ce);
        s.lu &= ~n.restored; s.cu &= ~n.restored; s.gm &= ~n.restored;
        s.lbad |= n.junk; s.cbad = (s.cbad & ~n.junk) | (n.junk & ~s.ce); s.lu &= ~n.junk; s.cu &= ~n.junk; s.gm &= ~n.junk; s.le &= ~n.junk;
        if (n.call.kind != CheckCall::None) {
            const State skipped = s;
            call(s, n.call, n.out);
            s.lbad = (s.lbad & ~n.in) | (n.in & s.cbad); s.lu = (s.lu & ~n.in) | (n.in & s.cu); s.le = (s.le & ~n.in) | (n.in & s.ce);
            if (!n.sure) join(s, skipped);
        }
    }
    // entry_bad: start as if the caller had prepared nothing in the context, which tells what the function needs from it.
    void function(bool entry_bad) {
        found.gives = ~Regs{}; found.sets = ~Regs{};
        const size_t size = f.nodes.size();
        std::vector<State> in(size);
        State first;
        first.reached = true; first.ce = ~Regs{};
        const Regs no_parameter = kVolatile & ~kArguments;   // the ABI passes nothing in them: a copy that was not loaded holds as good a value as any
        first.lbad = ~no_parameter; first.lu = no_parameter; first.cu = no_parameter;
        if (entry_bad) first.cbad = ~kThrough;
        first.lbad = (first.lbad & ~f.loads) | (f.loads & first.cbad); first.lu &= ~f.loads; first.le = f.loads;
        std::vector<char> queued(size, 0);
        std::deque<size_t> work;
        const auto to = [&](size_t i, const State& s) { if (i < size && join(in[i], s) && !queued[i]) { queued[i] = 1; work.push_back(i); } };
        to(f.first, first);
        const bool keep_report = report;
        report = false;   // until the states are stable
        const Found before = found;
        while (!work.empty()) {
            const size_t i = work.front(); work.pop_front(); queued[i] = 0;
            State s = in[i];
            node(f.nodes[i], s);
            if (f.nodes[i].fall) to(i + 1, s);
            for (size_t t : f.nodes[i].next) to(t, s);
        }
        found = before;
        found.takes = {};
        report = keep_report;
        for (size_t i = 0; i < size; ++i) {
            if (!in[i].reached) continue;
            const CheckNode& n = f.nodes[i];
            pc = f.entry + uint32_t(i) * 4;
            State s = in[i];
            node(n, s);
            if (n.returns) leave(s, nullptr, n.out);
            if (n.tail.kind != CheckCall::None) leave(s, &n.tail, n.out, n.early);
            if (i + 1 == size && n.fall && f.fall_tail.kind != CheckCall::None) leave(s, &f.fall_tail, f.fall_out, f.fall_early);
        }
        // takes: what any reached instruction read before it was written
    }
};
}  // namespace

CheckResult check(const std::vector<CheckFn>& fns) {
    std::vector<Summary> sum(fns.size(), {~Regs{}, {}, ~Regs{}, {}});
    std::vector<std::vector<size_t>> callers(fns.size());
    for (size_t k = 0; k < fns.size(); ++k) {
        const auto add = [&](const CheckCall& c) { if (c.kind == CheckCall::Function) callers[c.fn].push_back(k); };
        for (const auto& n : fns[k].nodes) { add(n.call); add(n.tail); }
        add(fns[k].fall_tail);
    }
    const auto settle = [&](auto&& update) {
        std::deque<size_t> work;
        std::vector<char> queued(fns.size(), 1);
        for (size_t k = 0; k < fns.size(); ++k) work.push_back(k);
        while (!work.empty()) {
            const size_t k = work.front(); work.pop_front(); queued[k] = 0;
            if (update(k)) for (size_t c : callers[k]) if (!queued[c]) { queued[c] = 1; work.push_back(c); }
        }
    };
    // What depends on the control flow alone first, then what rests on it.
    settle([&](size_t k) {
        Found found;
        Run{fns, sum, fns[k], sum[k], found, false}.function(false);
        const Regs sets = sum[k].sets & found.sets, takes = sum[k].takes | found.takes;
        const bool changed = sets != sum[k].sets || takes != sum[k].takes;
        sum[k].sets = sets; sum[k].takes = takes;
        return changed;
    });
    settle([&](size_t k) {
        Found right, bad;
        Run{fns, sum, fns[k], sum[k], right, false}.function(false);
        Run{fns, sum, fns[k], sum[k], bad, false}.function(true);
        const Regs gives = sum[k].gives & right.gives;
        Regs needs = sum[k].needs;
        for (int i = 0; i < kFaults; ++i) needs |= bad.any[i] & ~right.any[i];
        // Where the ABI passes nothing (the second halves among them, which a call through a pointer is given to be safe), only a function that reads one needs it.
        needs &= ~(kVolatile & ~kArguments & ~sum[k].takes);
        const bool changed = gives != sum[k].gives || needs != sum[k].needs;
        sum[k].gives = gives; sum[k].needs = needs;
        return changed;
    });
    CheckResult r;
    std::set<std::string> seen;   // the entries of a function share its code
    const auto error = [&](uint32_t at, uint32_t in, const std::string& what) { char b[32]; std::snprintf(b, sizeof b, "%08X in %08X: ", at, in); if (seen.insert(b + what).second) r.errors.push_back(b + what); };
    for (size_t k = 0; k < fns.size(); ++k) {
        const CheckFn& f = fns[k];
        Found found;
        Run{fns, sum, f, sum[k], found, true}.function(false);
        r.reads_undefined += found.undefined;
        for (const auto& s : found.sites) error(s.pc, f.entry, kFaultName[s.kind] + (":" + names(s.regs)));
        if (f.address_taken && !f.noreturn && (f.def & kPreserved).any()) error(f.entry, f.entry, "address is taken and the function changes preserved registers, which indirect calls assume no function does");
    }
    return r;
}
}  // namespace uc::vita
