#include "font_signs.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace uc {
namespace {
constexpr float kPi = 3.14159265f, kBorder = 2.f;   // measured in the pixels of the original cell, 26 x 32
struct Point { float x, y; };
struct Line { std::vector<Point> points; float width; };
struct Sign { std::vector<Line> lines; std::vector<Point> filled, face; };   // face: black behind the lines, a button's own area

std::vector<Point> arc(Point centre, float rx, float ry, float from, float to) {   // degrees, clockwise from the right
    std::vector<Point> out;
    for (int i = 0; i <= 48; ++i) { const float a = (from + (to - from) * float(i) / 48) * kPi / 180; out.push_back({centre.x + rx * std::cos(a), centre.y + ry * std::sin(a)}); }
    return out;
}
std::vector<Point> box(float left, float top, float right, float bottom, float r) {
    std::vector<Point> out;
    const Point corners[] = {{right - r, bottom - r}, {left + r, bottom - r}, {left + r, top + r}, {right - r, top + r}};
    for (int k = 0; k < 4; ++k) { const auto part = arc(corners[k], r, r, float(k) * 90, float(k + 1) * 90); out.insert(out.end(), part.begin(), part.end()); }
    out.push_back(out.front());
    return out;
}
constexpr Point kMiddle{13, 15.5f};
constexpr float kFrame = 1.7f, kStroke = 2.3f;
std::vector<Point> ring() { return arc(kMiddle, 9.9f, 9.9f, 0, 360); }
std::vector<Point> key() { return box(3.4f, 5.6f, 22.6f, 25.4f, 4); }
Sign button(const std::vector<Point>& frame, std::vector<Line> lines) { lines.push_back({frame, kFrame}); return {std::move(lines), {}, frame}; }

Sign sign(uint32_t code) {
    switch (code) {
    case 0x391: return button(ring(), {{{{9.1f, 20.2f}, {13, 10.3f}, {16.9f, 20.2f}}, kStroke}, {{{10.6f, 17.1f}, {15.4f, 17.1f}}, 2}});   // A
    case 0x392: {   // B
        auto upper = arc({13.6f, 13}, 2.7f, 2.5f, -90, 90), lower = arc({13.8f, 18}, 3, 2.5f, -90, 90);
        std::vector<Point> bow{{10.2f, 10.5f}}; bow.insert(bow.end(), upper.begin(), upper.end()); bow.push_back({10.2f, 15.5f}); bow.insert(bow.end(), lower.begin(), lower.end()); bow.push_back({10.2f, 20.5f}); bow.push_back({10.2f, 10.5f});
        return button(key(), {{bow, 2.1f}});
    }
    case 0x393: return button(ring(), {{arc({13.6f, 15.5f}, 4.6f, 5, 48, 312), kStroke}});   // C
    case 0x394: {   // the control pad: four arrow heads around a dot
        Sign out{{{{{12.9f, 15.5f}, {13.1f, 15.5f}}, 4}}, {}, {}};
        for (int k = 0; k < 4; ++k) {
            const float c = std::cos(float(k) * kPi / 2), s = std::sin(float(k) * kPi / 2);
            const auto turn = [&](float along, float aside) { return Point{kMiddle.x + along * c - aside * s, kMiddle.y + along * s + aside * c}; };
            out.lines.push_back({{turn(6.3f, -3.4f), turn(9.7f, 0), turn(6.3f, 3.4f)}, 2.4f});
        }
        return out;
    }
    case 0x396: return button(key(), {{{{9.4f, 11}, {16.6f, 11}, {9.4f, 20}, {16.6f, 20}}, kStroke}});   // Z
    case 0x398: return button(ring(), {{arc(kMiddle, 2.6f, 2.6f, 0, 360), 5.2f}});   // the stick from above
    case 0x39E: return button(ring(), {{{{8.8f, 15.5f}, {17.2f, 15.5f}}, 2.8f}});   // minus
    case 0x3A3: return {{{arc({7.6f, 10.6f}, 3.3f, 3.9f, 0, 360), 2.1f}, {arc({18.4f, 20.4f}, 3.3f, 3.9f, 0, 360), 2.1f}, {{{18.6f, 6.6f}, {7.4f, 24.4f}}, 2.1f}}, {}, {}};   // percent
    case 0x3A4: return {{{{{3.6f, 15.5f}, {21.6f, 15.5f}}, 2.8f}, {{{15.4f, 9.2f}, {22, 15.5f}, {15.4f, 21.8f}}, 2.8f}}, {}, {}};   // arrow
    case 0x3A9: {   // infinity: Bernoulli's lemniscate
        Line loop{{}, 2.5f};
        for (int i = 0; i <= 96; ++i) { const float t = float(i) * kPi / 48, d = 1 + std::sin(t) * std::sin(t); loop.points.push_back({13 + 9.6f * std::cos(t) / d, 15.5f + 13.2f * std::sin(t) * std::cos(t) / d}); }
        return {{loop}, {}, {}};
    }
    case 0x2605: {   // star
        Sign out;
        for (int i = 0; i < 10; ++i) { const float a = float(i) * kPi / 5 - kPi / 2, r = i % 2 ? 4.3f : 9.6f; out.filled.push_back({13 + r * std::cos(a), 16.2f + r * std::sin(a)}); }
        auto edge = out.filled; edge.push_back(edge.front());
        out.lines.push_back({edge, 1.2f});   // rounds the points
        return out;
    }
    default: return {};
    }
}
bool within(Point p, const std::vector<Point>& outline) {
    bool inside = false;
    for (size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const Point a = outline[i], b = outline[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
    }
    return inside;
}
float distance(Point p, const Sign& sign) {   // to the sign's edge, negative inside
    float best = 1e9f;
    for (const auto& line : sign.lines) for (size_t i = 0; i + 1 < line.points.size(); ++i) {
        const Point a = line.points[i], b = line.points[i + 1]; const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
        const float t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.f, 1.f) : 0;
        best = std::min(best, std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy) - line.width / 2);
    }
    return within(p, sign.filled) ? std::min(best, -1.f) : best;
}
} // namespace

bool has_font_sign(uint32_t code) { return !sign(code).lines.empty(); }

void draw_font_sign(uint32_t code, uint8_t* rgba, int width, int height, size_t stride) {
    const Sign shape = sign(code);
    const float sx = 26.f / float(width), sy = 32.f / float(height), pixel = std::max(sx, sy);
    const auto cover = [&](float d) { return std::clamp(.5f - d / pixel, 0.f, 1.f); };
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        const Point p{(float(x) + .5f) * sx, (float(y) + .5f) * sy};
        const float d = distance(p, shape), white = cover(d), alpha = within(p, shape.face) ? 1.f : cover(d - kBorder);
        uint8_t* out = rgba + (size_t(y) * stride + size_t(x)) * 4;
        out[0] = out[1] = out[2] = uint8_t(std::lround(alpha > 0 ? white / alpha * 255 : 0));
        out[3] = uint8_t(std::lround(alpha * 255));
    }
}
} // namespace uc
