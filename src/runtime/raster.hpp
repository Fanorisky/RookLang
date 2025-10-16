#pragma once
#include "rook/castle.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace rook {
// Camera-space triangles face +Z. Clip before perspective division, then
// interpolate reciprocal depth at pixel centers. Both windings are visible.
class Raster {
    struct Point {
        double x, y, z;
    };
    std::vector<float> depth;
    static double edge(Point a, Point b, double x, double y) {
        return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
    }
    void fill(SDL_Surface& surface, Point a, Point b, Point c, uint32_t rgb) {
        double area = edge(a, b, c.x, c.y);
        if (std::abs(area) < 1e-8) return;
        if (area < 0) {
            std::swap(b, c);
            area = -area;
        }
        auto clamp = [](double n, int limit) { return int(std::clamp(n, 0.0, double(limit))); };
        int left = clamp(std::min({a.x, b.x, c.x}), surface.w);
        int top = clamp(std::min({a.y, b.y, c.y}), surface.h);
        int right = clamp(std::ceil(std::max({a.x, b.x, c.x})), surface.w);
        int bottom = clamp(std::ceil(std::max({a.y, b.y, c.y})), surface.h);
        auto* pixels = static_cast<uint8_t*>(surface.pixels);
        for (int y = top; y < bottom; ++y) {
            auto* row = pixels + y * surface.pitch;
            for (int x = left; x < right; ++x) {
                double wa = edge(b, c, x + .5, y + .5);
                double wb = edge(c, a, x + .5, y + .5);
                double wc = edge(a, b, x + .5, y + .5);
                if (wa < 0 || wb < 0 || wc < 0) continue;
                float inv = float((wa * a.z + wb * b.z + wc * c.z) / area);
                auto& previous = depth[y * surface.w + x];
                if (inv <= previous) continue;
                previous = inv;
                row[4 * x] = uint8_t(rgb >> 16);
                row[4 * x + 1] = uint8_t(rgb >> 8);
                row[4 * x + 2] = uint8_t(rgb);
                row[4 * x + 3] = 255;
            }
        }
    }

  public:
    void clear() { std::fill(depth.begin(), depth.end(), 0.f); }
    void draw(SDL_Surface& surface, const CvValue* args) {
        Point input[3];
        for (int i = 0; i < 10; ++i)
            if (!(std::abs(args[i].f) <= 1e6))
                throw std::runtime_error("invalid triangle coordinate");
        for (int i = 0; i < 3; ++i)
            input[i] = {args[3 * i].f, args[3 * i + 1].f, args[3 * i + 2].f};
        double focal = args[9].f;
        if (focal <= 0) throw std::runtime_error("focal length must be positive");
        constexpr double near = .05;
        Point clipped[4];
        int count = 0;
        for (int i = 0; i < 3; ++i) {
            Point a = input[i], b = input[(i + 1) % 3];
            if (a.z >= near) clipped[count++] = a;
            if ((a.z >= near) != (b.z >= near)) {
                double t = (near - a.z) / (b.z - a.z);
                clipped[count++] = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, near};
            }
        }
        if (count < 3) return;
        if (depth.empty()) depth.resize(surface.w * surface.h);
        for (int i = 0; i < count; ++i) {
            auto& q = clipped[i];
            q.x = surface.w * .5 + q.x * focal / q.z;
            q.y = surface.h * .5 - q.y * focal / q.z;
            q.z = 1 / q.z;
        }
        for (int i = 2; i < count; ++i)
            fill(surface, clipped[0], clipped[i - 1], clipped[i], uint32_t(args[10].i));
    }
};
} // namespace rook
