#pragma once
// The register sets of the translator's Vita mode, and the check of the moves it emitted between the context and the local copies (emit_vita.cpp).
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace uc::vita {
// r0-r31, ps0 of f0-f31, ps1 of f0-f31, cr0-cr7, CTR, XER[CA]. LR and the other special registers always live in the context.
constexpr size_t kF = 32, kP = 64, kCr = 96, kCtr = 104, kCa = 105, kCount = 106;
using Regs = std::bitset<kCount>;
inline Regs span(size_t bank, unsigned first, unsigned last) { Regs s; for (unsigned i = first; i <= last; ++i) s.set(bank + i); return s; }
inline const Regs kArguments = span(0, 3, 10) | span(kF, 1, 8);
inline const Regs kResults = span(0, 3, 4) | span(kF, 1, 1);
// What a function must leave as it found it. The game never computes a value into cr2-cr4: only the SDK's context loads write them.
inline const Regs kPreserved = span(0, 14, 31) | span(kF, 14, 31) | span(kP, 14, 31) | span(kCr, 2, 4);
inline const Regs kPassedOn = kResults | span(kP, 1, 1) | kPreserved;   // registers that still hold a value for a later call after a call: its results (with the second half of f1) and the preserved ones
inline const Regs kVolatile = span(0, 0, 0) | span(0, 3, 12) | span(kF, 0, 13) | span(kP, 0, 13) | span(kCr, 0, 1) | span(kCr, 5, 7) | span(0, kCtr, kCa);
inline const Regs kThrough = span(0, 1, 2) | span(0, 13, 13);   // written to the context at once: the stack pointer (interrupt handlers and native code use it) and the two constants

// ---- the check ----
struct CheckCall {
    enum Kind { None, Function, Native, Indirect, Helper } kind = None;   // Helper: _savegpr_N and its siblings, which the ABI's rules for a call do not cover
    size_t fn = 0;          // Function
    Regs changes;           // registers the guest code behind the call can change
    Regs needs;             // Native, Indirect: registers whose context value it can read
};
struct CheckNode {
    Regs use, def;          // by the instruction itself
    Regs restored;          // by a restore that is not emitted: the guest value is the one at entry again
    Regs junk;              // by a restore that is emitted although its save is not: the local copy gets whatever the slot holds
    CheckCall call, tail;   // a call at this instruction; a branch that leaves the function
    bool sure = true;       // the call always happens
    bool fall = true, returns = false;
    std::vector<size_t> next;   // branch targets inside the function
    Regs out, in;           // the moves emitted around the call or the exit
    Regs early;             // put back in the context, from what was saved on entry, before the tail
};
struct CheckFn {
    uint32_t entry = 0;
    bool address_taken = false;
    bool noreturn = false;
    Regs def;               // what callers are told the function can change
    Regs loads;             // copied from the context on entry
    Regs wanted;            // the context must hold these when it returns
    Regs kept;              // saved on entry, put back at every exit
    size_t first = 0;       // the node where it is entered
    std::vector<CheckNode> nodes;
    CheckCall fall_tail;
    Regs fall_out, fall_early;
};

struct CheckResult {
    std::vector<std::string> errors;   // any of these must stop the translation
    size_t reads_undefined = 0;        // instructions that read a volatile register a call may have changed (the guest code's own doing)
};
CheckResult check(const std::vector<CheckFn>& fns);
}  // namespace uc::vita
