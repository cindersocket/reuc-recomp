#pragma once
// What the normal emitter (emit.cpp) and the Vita emitter (emit_vita.cpp) share: names, operands, and the control flow of a function.
#include "ppc/isa.h"
#include "translator/emit.h"
#include <functional>
#include <map>
#include <set>

namespace uc {

std::string hex8(uint32_t v);
std::string num(long long v);
std::string fn_name(uint32_t a);
std::string sec_name(uint32_t owner, uint32_t t);
std::string callee(const Program& p, uint32_t target);
std::string trap_str(uint32_t pc, const std::string& what);
std::string op_args(const ppc::OpInfo& op, uint32_t w);
bool is_terminator_word(uint32_t w);

struct Target { enum Class { Internal, Entry, Secondary, Outside } kind; uint32_t owner; };
Target classify(const Program& p, const Function& f, uint32_t t);

struct Callee {
    enum Kind : uint8_t { None, Direct, Hle, Indirect } kind = None;
    uint32_t entry = 0;   // address whose entry liveness the call reads
    uint32_t fn = 0;      // function whose return the call joins
};
Callee resolve_callee(const Program& p, const Function& f, uint32_t target);

struct CrNode {
    uint8_t use = 0, def = 0;
    bool fall = true;                  // execution can continue at the next instruction (also after a call returns)
    enum Taken : uint8_t { NoJump, Internal, Return, Tail, IndirectTail } taken = NoJump;
    int target = -1;                   // Internal: instruction index
    Callee call;                       // a call made by the instruction
    Callee tail;                       // Tail: the function it jumps to
    std::vector<int> table;            // jump table targets
};
std::vector<CrNode> cr_nodes(const Program& p, const Function& f);

std::set<uint32_t> function_labels(const Program& p, const Function& f);

struct StoreGroups {
    std::set<uint32_t> members;            // stores that use the _nb form
    std::map<uint32_t, std::string> note;  // first store of a group -> base register, lowest offset and length of the pages to mark
};
StoreGroups store_groups(const Program& p, const Function& f, const std::set<uint32_t>& labels, EmitStats& st);

// The files of a program: declarations, the functions (in the text `emit` gives them) in files of `shard`, and the function table.
Output emit_files(const Program& p, size_t shard, const std::string& extra_include, const std::function<std::string(const Function&)>& emit);

}  // namespace uc
