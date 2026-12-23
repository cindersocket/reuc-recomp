#include "translator/merge_small.h"
#include <algorithm>
#include <map>
#include <set>
#include <string_view>

namespace uc {
namespace {
bool word(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
bool address(std::string_view s) { return s.size() == 8 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); }); }
size_t count(std::string_view s, std::string_view what) {
    size_t n = 0;
    for (size_t at = 0; (at = s.find(what, at)) != s.npos; at += what.size()) ++n;
    return n;
}
// Calls visit(position, address) for every direct call "fn_XXXXXXXX(c)".
template <class F> void calls(std::string_view s, F visit) {
    for (size_t at = 0; (at = s.find("fn_", at)) != s.npos; at += 3)
        if ((!at || !word(s[at - 1])) && address(s.substr(at + 3, 8)) && s.substr(at + 11, 3) == "(c)") visit(at, std::string(s.substr(at + 3, 8)));
}
struct Function { size_t begin, body, body_end, end; std::string address; };   // offsets in the file: the definition, its body, the closing brace, the end
constexpr std::string_view kHead = "(ppc::Ctx& c) {\n";
std::vector<Function> functions(const std::string& text) {
    std::vector<Function> found;
    for (size_t at = 0; at < text.size();) {
        const std::string_view line = std::string_view(text).substr(at);
        if (line.starts_with("void fn_") && address(line.substr(8, 8)) && line.substr(16).starts_with(kHead)) {
            const size_t body = at + 16 + kHead.size();
            size_t close = text.compare(body, 2, "}\n") == 0 ? body : text.find("\n}\n", body);
            if (close == text.npos) break;
            if (close != body) ++close;
            found.push_back({at, body, close, close + 2, std::string(line.substr(8, 8))});
            at = close + 2;
            continue;
        }
        at = text.find('\n', at);
        if (at == text.npos) break;
        ++at;
    }
    return found;
}
size_t instructions(std::string_view body) {   // the lines that start with /*XXXXXXXX*/
    size_t n = 0;
    for (size_t at = 0; at < body.size();) {
        size_t first = at;
        while (first < body.size() && body[first] == ' ') ++first;
        if (body.substr(first, 2) == "/*" && address(body.substr(first + 2, 8)) && body.substr(first + 10, 2) == "*/") ++n;
        at = body.find('\n', at);
        if (at == body.npos) break;
        ++at;
    }
    return n;
}
size_t other_calls(std::string body) {   // everything that leaves the function besides direct calls; the trap after the last instruction does not count
    for (size_t at = 0; (at = body.find("ppc::trap(", at)) != body.npos;) {
        const size_t end = body.find(");", at);
        if (end != body.npos && std::string_view(body).substr(at, end - at).find("fell off") != body.npos) body.erase(at, end + 2 - at); else ++at;
    }
    size_t n = 0;
    for (const char* what : {"invoke_hle", "call_translated", "call_indirect", "trap(", "body_"}) n += count(body, what);
    return n;
}
}

MergeStats merge_small_functions(Output& out, size_t max_instructions) {
    std::vector<std::pair<std::string, std::string>*> files;
    for (auto& file : out.files) if (file.first.ends_with(".cpp")) files.push_back(&file);
    std::sort(files.begin(), files.end(), [](const auto* a, const auto* b) { return a->first < b->first; });

    struct Small { std::string address, body; std::vector<std::string> calls; bool merged = false; };
    std::vector<Small> small;
    std::map<std::string, size_t> index;
    for (const auto* file : files) for (const auto& f : functions(file->second)) {
        const std::string body = file->second.substr(f.body, f.body_end - f.body);
        if (body.find("poll(") != body.npos || body.find("body_") != body.npos) continue;
        std::vector<std::string> direct;
        calls(body, [&](size_t, std::string to) { direct.push_back(std::move(to)); });
        const size_t n = instructions(body), other = other_calls(body);
        if (!((n <= max_instructions && direct.empty() && !other) || (n <= 6 && direct.size() + other <= 1))) continue;
        index[f.address] = small.size();
        small.push_back({f.address, body, std::move(direct)});
    }
    // Callees before callers. What is left over calls itself in a circle and stays a function.
    std::vector<size_t> order;
    for (bool more = true; more;) {
        std::vector<size_t> ready;
        for (size_t i = 0; i < small.size(); ++i)
            if (!small[i].merged && std::all_of(small[i].calls.begin(), small[i].calls.end(), [&](const auto& a) { const auto to = index.find(a); return to == index.end() || small[to->second].merged; })) ready.push_back(i);
        for (size_t i : ready) { small[i].merged = true; order.push_back(i); }
        more = !ready.empty();
    }
    const auto merged = [&](const std::string& a) { const auto to = index.find(a); return to != index.end() && small[to->second].merged; };
    MergeStats stats{order.size(), 0};
    const auto redirect = [&](std::string body, bool count_sites) {
        calls(body, [&](size_t at, const std::string& to) { if (merged(to)) { body[at] = 'i'; body[at + 1] = 'l'; stats.sites += count_sites; } });
        return body;
    };
    std::set<std::string> outside, natives;
    for (size_t i : order) {
        const std::string& body = small[i].body;
        for (const auto& a : small[i].calls) if (!merged(a)) outside.insert(a);
        for (size_t at = 0; (at = body.find("hle_", at)) != body.npos; at += 4) if (!at || !word(body[at - 1])) {
            size_t end = at;
            while (end < body.size() && word(body[end])) ++end;
            natives.insert(body.substr(at, end - at));
        }
    }
    std::string header = "#pragma once\n";
    for (const auto& a : outside) header += "void fn_" + a + "(ppc::Ctx&);\n";
    for (const auto& a : natives) header += "void " + a + "(ppc::Ctx&);\n";
    for (size_t i : order) header += "static __attribute__((always_inline,unused)) inline void il_" + small[i].address + "(ppc::Ctx& c) {\n" + redirect(small[i].body, false) + "}\n";
    for (auto* file : files) {
        const auto found = functions(file->second);
        if (found.empty()) continue;
        std::string text;
        size_t at = 0;
        for (const auto& f : found) {
            text.append(file->second, at, f.body - at);
            text += redirect(file->second.substr(f.body, f.body_end - f.body), true);
            at = f.body_end;
        }
        text.append(file->second, at);
        // Before the first definition, or before a declaration of a shared body.
        size_t first = found.front().begin;
        for (size_t line = 0; line < first; line = text.find('\n', line) + 1) {
            const std::string_view here = std::string_view(text).substr(line, text.find('\n', line) - line);
            if ((here.starts_with("static ") || here.starts_with("__attribute__")) && here.find("body_") != here.npos) { first = line; break; }
        }
        text.insert(first, "#include \"leaf_inline.h\"\n");
        file->second = std::move(text);
    }
    out.files.emplace_back("leaf_inline.h", std::move(header));
    return stats;
}
}
