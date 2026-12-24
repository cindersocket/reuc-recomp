#pragma once
// Leaves out meshes that are outside the picture before anything else of their draw is worked out. The test may only err on the safe side: it says "outside" if every
// corner of the mesh's box is beyond one and the same side of the view, with some room, for every matrix the mesh uses. What is linear in the corners is linear inside the
// triangles too, so this also holds for triangles with corners behind the eye.
#include "gx_transforms.h"
#include "gx_vertices.h"
#include <algorithm>
#include <bit>
#include <cmath>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace gx {
struct ClipBox {
    static constexpr float kRoom = 1.04f;   // the sides are this much further out than the picture's
    std::array<float, 4> middle{0, 0, 0, 1}, half{}, most{0, 0, 0, 1}; uint64_t rows = 0; bool valid = false;   // most: the largest value; the fourth of each stands for the 1 of a position. rows: the matrices the vertices name

    void build(std::span<const Vertex> vertices) {
        valid = false; rows = 0; if (vertices.empty()) return;
        std::array<float, 3> low = vertices.front().position, high = low;
        for (const auto& v : vertices) {
            rows |= uint64_t(1) << (v.position_matrix & 63);
            for (size_t i = 0; i < 3; ++i) { if (!(std::abs(v.position[i]) < 1e8f)) return; low[i] = std::min(low[i], v.position[i]); high[i] = std::max(high[i], v.position[i]); }
        }
        for (size_t i = 0; i < 3; ++i) { middle[i] = (low[i] + high[i]) / 2; half[i] = std::max(high[i] - middle[i], middle[i] - low[i]); most[i] = std::abs(middle[i]) + half[i]; }
        valid = true;
    }
    // The sides that the whole mesh is beyond: 1 left, 2 right, 4 bottom, 8 top. 0: it may be seen, or the projection is none this knows. What is behind the eye is beyond a side too.
    unsigned outside(const Transforms& t, bool indexed) const {
        const auto& p = t.projection;
        if (!valid || p[3] != std::array<float, 4>{0, 0, -1, 0} || p[0][1] != 0 || p[0][3] != 0 || p[1][0] != 0 || p[1][3] != 0) return 0;
        // Beyond a side: a * (x or y) + b * z > 0, with w = -z. Of this sum over the mesh: its value in the middle, how far it reaches from there, and the size of its terms for the rounding.
        const std::array<float, 4> a{-p[0][0], p[0][0], -p[1][1], p[1][1]}, b{kRoom - p[0][2], kRoom + p[0][2], kRoom - p[1][2], kRoom + p[1][2]};
        unsigned sides = 15;
        for (uint64_t left = indexed ? rows : uint64_t(1) << (t.current & 63); left && sides; left &= left - 1) {
            const uint32_t row = uint32_t(std::countr_zero(left)); if (row > 61) return 0;
            const auto &x = t.position_rows[row], &y = t.position_rows[row + 1], &z = t.position_rows[row + 2];
#ifdef __ARM_NEON
            const float32x4_t va = vld1q_f32(a.data()), vb = vld1q_f32(b.data()), size_a = vabsq_f32(va), size_b = vabsq_f32(vb);
            float32x4_t at = vdupq_n_f32(0), reach = at, size = vdupq_n_f32(1);
            for (size_t i = 0; i < 4; ++i) {
                const float32x4_t xy = vcombine_f32(vdup_n_f32(x[i]), vdup_n_f32(y[i])), k = vmlaq_n_f32(vmulq_f32(va, xy), vb, z[i]);
                at = vmlaq_n_f32(at, k, middle[i]); reach = vmlaq_n_f32(reach, vabsq_f32(k), half[i]);
                size = vmlaq_n_f32(size, vmlaq_n_f32(vmulq_f32(size_a, vabsq_f32(xy)), size_b, std::abs(z[i])), most[i]);
            }
            const uint32x4_t beyond = vcgtq_f32(vsubq_f32(at, reach), vmulq_n_f32(size, 1e-4f));   // false if anything is not a number
            const uint16x4_t bits = vand_u16(vmovn_u32(beyond), vcreate_u16(0x0008000400020001ull)); const uint16x4_t two = vpadd_u16(bits, bits);
            sides &= vget_lane_u16(vpadd_u16(two, two), 0);
#else
            for (size_t side = 0; side < 4; ++side) {
                const auto& xy = side < 2 ? x : y; float at = 0, reach = 0, size = 1;
                for (size_t i = 0; i < 4; ++i) { const float k = a[side] * xy[i] + b[side] * z[i]; at += k * middle[i]; reach += std::abs(k) * half[i]; size += (std::abs(a[side] * xy[i]) + std::abs(b[side] * z[i])) * most[i]; }
                if (!(at - reach > 1e-4f * size)) sides &= ~(1u << side);
            }
#endif
        }
        return sides;
    }
};
// The same question asked of every vertex: what the box says must hold here. The room belongs to it: every corner beyond the same plane x = kRoom * w keeps the triangles beyond
// it, and nothing there is in the picture. Behind the eye (w < 0) a corner can be beyond that plane and not beyond x = w; no point of its triangles with w > 0 is.
inline bool beyond_side(std::span<const Vertex> vertices, const Transforms& t, bool indexed, unsigned sides) {
    for (const auto& v : vertices) {
        const uint32_t row = indexed ? v.position_matrix : t.current & 63; if (row > 61) return false;
        const auto dot = [](const auto& r, const auto& a) { return double(r[0]) * a[0] + double(r[1]) * a[1] + double(r[2]) * a[2] + r[3]; };
        const std::array<double, 3> eye{dot(t.position_rows[row], v.position), dot(t.position_rows[row + 1], v.position), dot(t.position_rows[row + 2], v.position)};
        const double x = dot(t.projection[0], eye), y = dot(t.projection[1], eye), w = -eye[2] * ClipBox::kRoom;
        sides &= unsigned(x < -w) | unsigned(x > w) << 1 | unsigned(y < -w) << 2 | unsigned(y > w) << 3;
    }
    return sides != 0;
}
}
