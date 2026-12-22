// packet_compare <reference> <candidate> [relative tolerance] [absolute tolerance]
// Compares two recordings of frame packets (renderer/gx_packet_digest.h, uc_replay --packets) field by field. Everything that is not a float must be equal; floats may
// differ by either tolerance (both 0 by default). 0: equal within them, 1: not, 2: unreadable.
#include "gx_packet_digest.h"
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

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: packet_compare <reference> <candidate> [relative tolerance] [absolute tolerance]\n"); return 2; }
    Reader a(argv[1]), b(argv[2]);
    const double relative = argc > 3 ? std::atof(argv[3]) : 0, absolute = argc > 4 ? std::atof(argv[4]) : 0;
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
