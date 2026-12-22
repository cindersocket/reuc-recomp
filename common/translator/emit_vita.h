#pragma once
#include "translator/emit.h"

namespace uc {
// The opt-in Vita mode (translator --target vita): the same functions, names and table as emit_program, but a function keeps its guest registers in a local copy
// (runtime/ppc_vita.h) and exchanges only what is needed with ppc::Ctx around calls. The design and its assumptions: docs/spikes/V1-vita-cpu-and-translator.md.
struct VitaStats {
    size_t entry_loads = 0, call_stores = 0, call_loads = 0, exit_stores = 0;   // register moves in the code (static counts)
    size_t dropped_saves = 0, dropped_restores = 0;                             // of preserved registers
    size_t hardware_functions = 0;
    size_t odd_indirect_results = 0;   // indirect calls after which a volatile register other than r3, r4, f1 is read
    size_t kept_registers = 0, restore_points = 0;   // preserved registers saved on entry; exits that put them back
    size_t reads_undefined = 0;        // instructions that read a volatile register a call may have changed
    std::vector<std::string> errors;   // what the check of the emitted moves found (translator/vita_check.h): the output must not be used
};
Output emit_program_vita(const Program& p, size_t funcs_per_shard, EmitStats& st, VitaStats& vs);
}
