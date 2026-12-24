#pragma once
#include <cstdint>
#include "ppc_rt.h"

namespace collision {
// A verifier keeps the original guest memory intact until the callbacks run.
struct TreeCheck {
    uint32_t address, size, kind;
    float radius2;
    uint8_t expected[48];
};

uint32_t tree_misses(ppc::Ctx&, uint32_t query, uint32_t mesh, uint32_t node,
                     uint32_t indices, uint32_t vertices, uint32_t left,
                     unsigned kinds = 1, TreeCheck* check = nullptr);
}
