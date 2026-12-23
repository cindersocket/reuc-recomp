#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace uc {

struct JumpTable {
    uint32_t bctr_addr;
    std::vector<uint32_t> targets;
};

struct HleWrite {
    char bank;        // 'r' or 'f'
    unsigned index;
    uint32_t site;    // the one call site this holds for; 0: all of them
};

struct Config {
    std::set<uint32_t> extra_entries, no_functions;
    std::set<uint32_t> noopt;             // functions compiled without optimisation (clang optnone): cold code whose register allocation would take tens of seconds
    std::set<uint32_t> isolate;          // functions emitted alone in a file: their register allocation takes tens of seconds, which in a shared file would hold up the whole build
    std::map<uint32_t, std::string> hle;  // guest function address -> HLE name (hle_<name> in the runtime)
    std::vector<JumpTable> jump_tables;
    // Only for the translator's Vita mode (project/vita.cfg)
    std::set<uint32_t> full_sync;         // functions, or call sites, whose native code reads its caller's preserved registers
    std::map<uint32_t, uint32_t> likely;  // indirect call instruction -> its usual target, called directly after a comparison (translator --target vita only)
    std::set<std::string> hle_reads;      // HLE names, the same
    std::set<uint32_t> hardware;          // functions that access hardware registers through a pointer they are given
    std::map<std::string, std::vector<HleWrite>> hle_writes;   // HLE name -> preserved registers it changes for its caller
    std::set<uint32_t> noreturn;          // functions that never return to their caller: what they load into preserved registers is no change for it
};

// Line format:  entry <hex> | nofunc <hex> | isolate <hex> | noopt <hex> | hle <hex> <Name> | likely <bctrl hex> <target hex> | jumptable <bctr hex> <target hex>...   ('#' starts a comment)
// Vita mode:    full <hex> | hardware <hex> | noreturn <hex> | reads <HleName> | writes <HleName> <r14..r31 or f14..f31>... [at <call site hex>]
bool parse_config(const std::string& text, Config& out, std::string& error);
bool load_config(const std::string& path, Config& out, std::string& error);

}  // namespace uc
