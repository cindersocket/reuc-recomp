#pragma once
#include "translator/emit.h"

namespace uc {
struct MergeStats { size_t functions = 0, sites = 0; };
// Opt-in, after emit_program_vita (translator --merge-small N): a translated function of up to N instructions (6 at least) without calls and loops, or a wrapper of up to 6
// instructions around one call, becomes an inline function at its direct call sites. The function itself stays for calls through the table. The code of a merged
// function does not change, its UC_ENTER included, so the game computes the same. Adds leaf_inline.h to the output.
MergeStats merge_small_functions(Output& out, size_t max_instructions);
}
