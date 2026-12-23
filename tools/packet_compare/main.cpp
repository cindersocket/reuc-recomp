// packet_compare <reference> <candidate> [relative tolerance] [absolute tolerance]
// Compares two recordings of frame packets (renderer/gx_packet_digest.h, uc_replay --packets) field by field. Everything that is not a float must be equal; floats may
// differ by either tolerance (both 0 by default). 0: equal within them, 1: not, 2: unreadable.
// packet_compare --meaning ...: compares what the graphics chip would draw instead of how the draws are cut up. Neighbouring draws with the same state count as one, each
// vertex carries its own matrix rows, and state that a draw does not use (texture coordinates, lights, colour channels, fog, indirect matrices) is left out.
#include "gx_packet_digest.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace {
struct Reader {
    std::FILE* file;
    gx::PacketRecordHead head{};
    std::vector<uint32_t> values;
    explicit Reader(const char* path) : file(std::fopen(path, "rb")) {
        char magic[8];
        if (!file || std::fread(magic, 1, 8, file) != 8 || std::memcmp(magic, gx::kPacketRecording, 8)) { std::fprintf(stderr, "%s is not a packet recording\n", path); std::exit(2); }
    }
    bool next() {
        const size_t got = std::fread(&head, 1, sizeof head, file);
        if (!got) return false;
        values.resize(got == sizeof head && head.count < (1u << 24) ? head.count : 0);
        if (got != sizeof head || values.size() != head.count || std::fread(values.data(), 4, head.count, file) != head.count) { std::fprintf(stderr, "a recording ends in the middle of a record\n"); std::exit(2); }
        return true;
    }
};
struct Field { uint64_t values = 0, different = 0, outside = 0; double absolute = 0, relative = 0; uint64_t frame = 0, draw = 0; float a = 0, b = 0; };
}

namespace {
using F = gx::PacketField;
struct Record { F field; bool words; std::vector<uint32_t> values; bool operator==(const Record&) const = default; };
struct Shape { uint32_t kind = 0; std::vector<Record> state; std::vector<uint32_t> corners; };   // corners: kCorner values each
struct Batch { std::vector<Record> records; std::vector<Shape> shapes; };
constexpr size_t kFloats = 28, kCorner = kFloats + 12 + 9 + 4;   // attributes, position rows, normal rows, colours and texture matrix ids
uint32_t kind(uint32_t primitive) { return primitive < 0xA8 ? 0 : primitive < 0xB8 ? 1 : 2; }

void drop_unused(std::vector<Record>& state) {
    const auto find = [&](F field) -> std::vector<uint32_t>* { for (auto& r : state) if (r.field == field) return &r.values; return nullptr; };
    std::vector<std::vector<uint32_t>*> stages; std::vector<uint32_t> material;
    for (auto& r : state) if (r.field == F::material) stages.push_back(&r.values);
    const auto &ind = *find(F::ind_cmd), indirect = *find(F::indirect);
    uint32_t coords = 0, maps = 0; bool warped = false;
    for (size_t i = 1; i < stages.size(); ++i) {
        const uint32_t order = (*stages[i])[2];
        if (order & 64) { coords |= 1u << ((order >> 3) & 7); maps |= 1u << (order & 7); }
        if (ind[i - 1]) { warped = true; const uint32_t ref = indirect[9] >> ((ind[i - 1] & 3) * 6); maps |= 1u << (ref & 7); coords |= 1u << ((ref >> 3) & 7); }
    }
    auto &gens = *find(F::tex_gens), &posts = *find(F::tex_posts), &rows = *find(F::tex_rows), &post_rows = *find(F::post_rows), &wrap = *find(F::texture_wrap);
    for (size_t i = 0; i < 8; ++i) {
        if (!(coords >> i & 1)) { gens[i] = posts[i] = 0; for (size_t k = 0; k < 12; ++k) rows[i * 12 + k] = post_rows[i * 12 + k] = 0; }
        if (!(maps >> i & 1)) wrap[i] = 0;
        if (!(gens[i] & 2)) for (size_t k = 8; k < 12; ++k) rows[i * 12 + k] = 0;   // two rows make s and t
    }
    size_t map = 0; for (auto& r : state) if (r.field == F::texture) { if (!(maps >> map & 1)) r.values = {0, 0}; ++map; }
    auto &pixel = *find(F::pixel), &channels = *find(F::channels), &lights = *find(F::lights), &fog = *find(F::fog);
    if (!(pixel[2] & 256)) pixel[2] = 0;   // destination alpha off
    for (size_t i = 1; i < stages.size(); ++i) {   // the constant is read by colour inputs 14 and alpha inputs 6
        const uint32_t colour = (*stages[i])[0], alpha = (*stages[i])[1]; uint32_t keep = 0;
        for (uint32_t k = 0; k < 4; ++k) { if (((colour >> (k * 4)) & 15) == 14) keep |= 31; if (((alpha >> (4 + k * 3)) & 7) == 6) keep |= 31 << 5; }
        (*stages[i])[3] &= keep;
    }
    uint32_t used = 0;
    for (size_t i = 0; i < 4; ++i) { if (i % 2 >= pixel[3]) channels[i] = 0; if (channels[i] & 2) used |= ((channels[i] >> 2) & 15) | ((channels[i] >> 11) & 15) << 4; else channels[i] &= 0x41; }
    const size_t size = lights.size() / 8; for (size_t i = 0; i < 8; ++i) if (!(used >> i & 1)) std::fill_n(lights.begin() + ptrdiff_t(i * size), size, 0u);
    size_t colours = 0; for (auto& r : state) if (r.field == F::colors) { for (size_t i = pixel[3]; i < 2; ++i) std::fill_n(r.values.begin() + ptrdiff_t(i * 4), 4, 0u);
        if (colours++) for (size_t i = 0; i < 2; ++i) for (size_t k = 0; k < 4; ++k) if (!(channels[(k == 3 ? 2 : 0) + i] & 2)) r.values[i * 4 + k] = 0; }   // ambient light of an unlit channel
    if (!((fog[3] >> 21) & 7)) std::fill(fog.begin(), fog.end(), 0u);
    if (!warped) { std::fill(find(F::indirect)->begin(), find(F::indirect)->end(), 0u); (*stages[0])[1] = 0; }
}
bool read_batch(Reader& in, Batch& batch, bool& pending) {
    if (!pending && !in.next()) return false;
    batch = {}; pending = false;
    std::vector<uint32_t> rows, normals; std::vector<uint64_t> flags; uint32_t current = 0; bool open = false;
    const auto finish = [&] {   // the rows come in the order of the matrices used
        if (!open) return;
        Shape& s = batch.shapes.back(); uint64_t mask = 0;
        for (size_t c = 0; c < s.corners.size(); c += kCorner) mask |= uint64_t(1) << (current != ~0u ? current : s.corners[c + kCorner - 2] & 63);
        std::array<size_t, 64> at{}; size_t next = 0;
        for (uint32_t row = 0; row < 64; ++row) if (mask >> row & 1) { at[row] = next; next += std::min(3u, 64 - row); }
        for (size_t c = 0; c < s.corners.size(); c += kCorner) {
            const uint32_t row = current != ~0u ? current : s.corners[c + kCorner - 2] & 63;
            for (size_t k = 0; k < std::min(3u, 64 - row); ++k) { std::copy_n(&rows[(at[row] + k) * 4], 4, &s.corners[c + kFloats + k * 4]); std::copy_n(&normals[(at[row] + k) * 3], 3, &s.corners[c + kFloats + 12 + k * 3]); }
            s.corners[c + kCorner - 2] = 0;
            const bool lit = std::any_of(&s.corners[c + 3], &s.corners[c + 6], [](uint32_t v) { return v & 0x7FFFFFFF; });
            if (!lit) std::fill_n(&s.corners[c + kFloats + 12], 9, 0u);   // no normal
        }
        drop_unused(s.state); open = false;
        if (batch.shapes.size() > 1) { Shape& before = batch.shapes[batch.shapes.size() - 2]; if (before.kind == s.kind && before.state == s.state) { before.corners.insert(before.corners.end(), s.corners.begin(), s.corners.end()); batch.shapes.pop_back(); } }
    };
    bool first = true, indexed_seen = false;
    do {
        const F field = F(in.head.field); auto& v = in.values;
        if (field == F::packet) { if (!first) { finish(); pending = true; return true; } first = false; v[0] = 0; batch.records.push_back({field, true, v}); continue; }
        if (field == F::draw) { finish(); batch.shapes.push_back({kind(v[0]), {}, {}}); open = true; indexed_seen = false; rows.clear(); normals.clear(); continue; }
        if (!open || field == F::copy) { finish(); batch.records.push_back({field, bool(in.head.words), v}); continue; }
        Shape& s = batch.shapes.back();
        if (field == F::vertex_float) { s.corners.insert(s.corners.end(), v.begin(), v.end()); s.corners.resize(s.corners.size() + kCorner - kFloats); continue; }
        if (field == F::vertex_byte) { uint32_t* c = &s.corners[s.corners.size() - 4]; c[0] = v[0]; c[1] = v[1]; c[2] = v[2]; c[3] = v[3] ^ v[4] * 31; continue; }
        if (field == F::position_row) { if (!indexed_seen) { indexed_seen = true; current = v[0] ? ~0u : v[1]; } else { rows.insert(rows.end(), v.begin(), v.end()); normals.resize(rows.size() / 4 * 3); } continue; }
        if (field == F::normal_row) { if (!in.head.words) std::copy(v.begin(), v.end(), normals.end() - 3); continue; }
        if (field == F::fixed && in.head.words && v.size() == 4 && s.state.size() && s.state.back().field != F::fixed) v[1] = 0;
        s.state.push_back({field, bool(in.head.words), v});
    } while (in.next());
    finish();
    return true;
}
int compare_meaning(Reader& a, Reader& b, double relative, double absolute) {
    struct Difference { uint64_t values = 0, outside = 0; double worst = 0; uint64_t batch = 0, shape = 0, at = 0; uint32_t a = 0, b = 0; };
    std::array<Difference, size_t(F::count) + 1> found{}; uint64_t batches = 0, shapes = 0, corners = 0, missing = 0;
    Batch x, y; bool px = false, py = false;
    const auto check = [&](size_t slot, bool words, const uint32_t* p, const uint32_t* q, size_t count, uint64_t shape) {
        Difference& d = found[slot];
        for (size_t i = 0; i < count; ++i) if (p[i] != q[i]) {
            float f, g; std::memcpy(&f, p + i, 4); std::memcpy(&g, q + i, 4); const double gap = std::fabs(double(f) - g);
            ++d.values; const bool fine = !words && (gap <= absolute || gap <= relative * std::max(std::fabs(double(f)), std::fabs(double(g))));
            if (!words) d.worst = std::max(d.worst, gap);
            if (!fine && !d.outside++) { d.batch = batches; d.shape = shape; d.at = i; d.a = p[i]; d.b = q[i]; }
        }
    };
    const auto records = [&](const std::vector<Record>& p, const std::vector<Record>& q, uint64_t shape) {
        if (p.size() != q.size()) { if (!missing++) std::printf("batch %llu, shape %llu: %zu and %zu records\n", (unsigned long long)batches, (unsigned long long)shape, p.size(), q.size()); return; }
        for (size_t i = 0; i < p.size(); ++i) if (p[i].field != q[i].field || p[i].values.size() != q[i].values.size()) { if (!missing++) std::printf("batch %llu, shape %llu: %s and %s\n", (unsigned long long)batches, (unsigned long long)shape, gx::packet_field_name(p[i].field), gx::packet_field_name(q[i].field)); }
            else check(size_t(p[i].field), p[i].words, p[i].values.data(), q[i].values.data(), p[i].values.size(), shape);
    };
    for (;;) {
        const bool more = read_batch(a, x, px);
        if (more != read_batch(b, y, py)) { std::printf("one recording ends first, after %llu batches\n", (unsigned long long)batches); ++missing; break; }
        if (!more) break;
        records(x.records, y.records, 0);
        if (x.shapes.size() != y.shapes.size() && !missing++) std::printf("batch %llu: %zu and %zu shapes\n", (unsigned long long)batches, x.shapes.size(), y.shapes.size());
        for (size_t i = 0; i < std::min(x.shapes.size(), y.shapes.size()); ++i) {
            const Shape &s = x.shapes[i], &t = y.shapes[i]; ++shapes; corners += s.corners.size() / kCorner;
            if (s.kind != t.kind || s.corners.size() != t.corners.size()) { if (!missing++) std::printf("batch %llu, shape %llu: %zu and %zu corners\n", (unsigned long long)batches, (unsigned long long)i, s.corners.size() / kCorner, t.corners.size() / kCorner); continue; }
            records(s.state, t.state, i);
            for (size_t c = 0; c < s.corners.size(); c += kCorner) { check(size_t(F::vertex_float), false, &s.corners[c], &t.corners[c], kCorner - 4, i); check(size_t(F::vertex_byte), true, &s.corners[c + kCorner - 4], &t.corners[c + kCorner - 4], 4, i); }
        }
        ++batches;
    }
    std::printf("%llu batches, %llu shapes, %llu corners compared\n", (unsigned long long)batches, (unsigned long long)shapes, (unsigned long long)corners);
    bool bad = missing != 0;
    for (size_t i = 0; i < size_t(F::count); ++i) if (const auto& d = found[i]; d.values) {
        std::printf("%-22s %llu values differ, at most %.3g; outside the tolerance %llu", gx::packet_field_name(F(i)), (unsigned long long)d.values, d.worst, (unsigned long long)d.outside);
        if (d.outside) { bad = true; std::printf(", first in batch %llu, shape %llu, value %llu (%08X and %08X)", (unsigned long long)d.batch, (unsigned long long)d.shape, (unsigned long long)d.at, d.a, d.b); }
        std::printf("\n");
    }
    std::printf(bad ? "DIFFERENT\n" : "EQUAL\n");
    return bad;
}
}

int main(int argc, char** argv) {
    const bool meaning = argc > 1 && !std::strcmp(argv[1], "--meaning");
    if (meaning) { ++argv; --argc; }
    if (argc < 3) { std::fprintf(stderr, "usage: packet_compare <reference> <candidate> [relative tolerance] [absolute tolerance]\n"); return 2; }
    Reader a(argv[1]), b(argv[2]);
    const double relative = argc > 3 ? std::atof(argv[3]) : 0, absolute = argc > 4 ? std::atof(argv[4]) : 0;
    if (meaning) return compare_meaning(a, b, relative, absolute);
    std::array<Field, size_t(gx::PacketField::count)> fields{};
    uint64_t frame = 0, draw = 0, packets = 0, draws = 0;
    bool presented = false, bad = false;
    for (;;) {
        const bool more = a.next();
        if (more != b.next()) { std::printf("%s ends first: frame %llu, draw %llu\n", more ? argv[2] : argv[1], (unsigned long long)frame, (unsigned long long)draw); bad = true; break; }
        if (!more) break;
        const auto field = gx::PacketField(a.head.field);
        if (std::memcmp(&a.head, &b.head, sizeof a.head) || a.head.field >= fields.size()) {
            std::printf("different records in frame %llu, draw %llu: %s x%u and %s x%u\n", (unsigned long long)frame, (unsigned long long)draw, gx::packet_field_name(field), a.head.count,
                        gx::packet_field_name(gx::PacketField(b.head.field)), b.head.count);
            bad = true; break;
        }
        if (field == gx::PacketField::packet) { frame += presented; if (presented) draw = 0; presented = a.values.size() > 1 && a.values[1]; ++packets; }
        if (field == gx::PacketField::draw) { ++draw; ++draws; }
        Field& f = fields[a.head.field];
        f.values += a.head.count;
        for (uint32_t i = 0; i < a.head.count; ++i) {
            if (a.values[i] == b.values[i]) continue;
            ++f.different;
            bool outside = a.head.words;
            float x = 0, y = 0;
            if (!a.head.words) {
                std::memcpy(&x, &a.values[i], 4); std::memcpy(&y, &b.values[i], 4);
                if (std::isnan(x) && std::isnan(y)) continue;
                const double d = std::fabs(double(x) - y), r = d / std::max({std::fabs(double(x)), std::fabs(double(y)), 1e-30});
                outside = !(d <= absolute || r <= relative);   // also when one is not a number
                f.absolute = std::max(f.absolute, d); if (d > absolute) f.relative = std::max(f.relative, r);
            }
            if (outside && !f.outside++) { f.frame = frame; f.draw = draw; f.a = x; f.b = y; }
        }
    }
    std::printf("%llu packets, %llu draws compared\n", (unsigned long long)packets, (unsigned long long)draws);
    for (size_t i = 0; i < fields.size(); ++i) if (const Field& f = fields[i]; f.different) {
        std::printf("%-22s %llu of %llu values differ, at most %.3g (relative %.3g); outside the tolerance %llu", gx::packet_field_name(gx::PacketField(i)), (unsigned long long)f.different,
                    (unsigned long long)f.values, f.absolute, f.relative, (unsigned long long)f.outside);
        if (f.outside) { std::printf(", first in frame %llu, draw %llu (%.9g and %.9g)", (unsigned long long)f.frame, (unsigned long long)f.draw, f.a, f.b); bad = true; }
        std::printf("\n");
    }
    std::printf(bad ? "DIFFERENT\n" : "EQUAL\n");
    return bad;
}
