// renderer/front_map.h against a std::map: the same random operations on both.
#include "check.h"
#include "front_map.h"
#include <map>
#include <random>

int main() {
    std::mt19937 random(7); gx::FrontMap<uintptr_t, int, 5> map; std::map<uintptr_t, int> plain; size_t part = 0;
    for (int step = 0; step < 1000000; ++step) {
        const uintptr_t key = (random() % 700) * 64; const auto known = plain.find(key);
        switch (random() % 8) {
        case 0: case 1: case 2: map[key] = plain[key] = int(random() % 9); break;
        case 3: {
            const bool gone = known == plain.end() || known->second < 5;
            CHECK(map.erase_one(key, [](uintptr_t, int value) { return value < 5; }) == gone); if (gone) plain.erase(key); break;
        }
        case 4: if (step % 50 == 0) {   // all 8 parts, with nothing added in between, have asked for every entry once
            size_t asked = 0; const size_t before = plain.size();
            for (size_t i = 0; i < 8; ++i) map.erase_part(part++ % 8, 8, [&](uintptr_t k, int value) { ++asked; CHECK(plain.at(k) == value); return value == 1; });
            CHECK(asked == before); std::erase_if(plain, [](const auto& entry) { return entry.second == 1; });
        } break;
        case 5: if (step % 50 == 0) { map.erase_if([](uintptr_t, int value) { return value == 2; }); std::erase_if(plain, [](const auto& entry) { return entry.second == 2; }); } break;
        default: { const int* found = map.find(key); CHECK((found != nullptr) == (known != plain.end())); if (found) CHECK(*found == known->second); }
        }
        CHECK(map.size() == plain.size());
    }
}
