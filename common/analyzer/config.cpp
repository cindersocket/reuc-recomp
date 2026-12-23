#include "analyzer/config.h"
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace uc {

static bool hex32(const std::string& s, uint32_t& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    unsigned long long x = std::strtoull(s.c_str(), &end, 16);
    if (*end || x > 0xFFFFFFFFull) return false;
    v = uint32_t(x);
    return true;
}

bool parse_config(const std::string& text, Config& out, std::string& error) {
    std::istringstream in(text);
    std::string line;
    int n = 0;
    auto fail = [&](const std::string& m) { error = "line " + std::to_string(n) + ": " + m; return false; };
    while (std::getline(in, line)) {
        ++n;
        if (auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::istringstream ts(line);
        std::vector<std::string> tok;
        for (std::string t; ts >> t;) tok.push_back(t);
        if (tok.empty()) continue;
        uint32_t a = 0;
        if (tok[0] == "entry" || tok[0] == "nofunc" || tok[0] == "isolate" || tok[0] == "noopt") {
            if (tok.size() != 2 || !hex32(tok[1], a)) return fail("expected: " + tok[0] + " <hex address>");
            (tok[0] == "entry" ? out.extra_entries : tok[0] == "nofunc" ? out.no_functions : tok[0] == "isolate" ? out.isolate : out.noopt).insert(a);
        } else if (tok[0] == "hle") {
            if (tok.size() != 3 || !hex32(tok[1], a)) return fail("expected: hle <hex address> <Name>");
            for (char ch : tok[2]) if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_') return fail("invalid HLE name '" + tok[2] + "'");
            out.hle[a] = tok[2];
        } else if (tok[0] == "likely") {
            uint32_t target = 0;
            if (tok.size() != 3 || !hex32(tok[1], a) || !hex32(tok[2], target)) return fail("expected: likely <hex address of an indirect call> <hex address of a function>");
            if (!out.likely.emplace(a, target).second) return fail("likely " + tok[1] + ": given twice");
        } else if (tok[0] == "guest") {   // takes an earlier `hle` line back: the function runs translated
            if (tok.size() != 2 || !hex32(tok[1], a)) return fail("expected: guest <hex address>");
            if (!out.hle.erase(a)) return fail("guest " + tok[1] + ": no hle line for this address");
        } else if (tok[0] == "full" || tok[0] == "hardware" || tok[0] == "noreturn") {
            if (tok.size() != 2 || !hex32(tok[1], a)) return fail("expected: " + tok[0] + " <hex address>");
            (tok[0] == "full" ? out.full_sync : tok[0] == "hardware" ? out.hardware : out.noreturn).insert(a);
        } else if (tok[0] == "reads") {
            if (tok.size() != 2) return fail("expected: reads <HleName>");
            out.hle_reads.insert(tok[1]);
        } else if (tok[0] == "writes") {
            uint32_t site = 0;
            if (tok.size() >= 5 && tok[tok.size() - 2] == "at") { if (!hex32(tok.back(), site) || !site) return fail("bad call site '" + tok.back() + "'"); tok.resize(tok.size() - 2); }
            if (tok.size() < 3) return fail("expected: writes <HleName> <register>... [at <hex address>]");
            for (size_t i = 2; i < tok.size(); ++i) {
                const unsigned index = tok[i].size() == 3 && std::isdigit(static_cast<unsigned char>(tok[i][1])) && std::isdigit(static_cast<unsigned char>(tok[i][2])) ? unsigned(tok[i][1] - '0') * 10 + unsigned(tok[i][2] - '0') : 0;
                if ((tok[i][0] != 'r' && tok[i][0] != 'f') || index < 14 || index > 31) return fail("bad preserved register '" + tok[i] + "'");
                out.hle_writes[tok[1]].push_back({tok[i][0], index, site});
            }
        } else if (tok[0] == "jumptable") {
            JumpTable jt;
            if (tok.size() < 3 || !hex32(tok[1], jt.bctr_addr)) return fail("expected: jumptable <bctr address> <target>...");
            for (size_t i = 2; i < tok.size(); ++i) {
                if (!hex32(tok[i], a)) return fail("bad target address '" + tok[i] + "'");
                jt.targets.push_back(a);
            }
            out.jump_tables.push_back(jt);
        } else {
            return fail("unknown directive '" + tok[0] + "'");
        }
    }
    return true;
}

bool load_config(const std::string& path, Config& out, std::string& error) {
    std::ifstream f(path);
    if (!f) { error = "cannot open " + path; return false; }
    std::stringstream ss; ss << f.rdbuf();
    return parse_config(ss.str(), out, error);
}

}  // namespace uc
