#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <png.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace pixel_art {
namespace fs = std::filesystem;
using Color = uint32_t;
using Byte = unsigned char;
inline fs::path folder;
inline uint32_t state = 23456;
inline int rng(int n) {
    state = 1664525u * state + 1013904223u;
    return int((state >> 8) % n);
}
inline Color blend(Color a, Color b, double t) {
    t = std::clamp(t, 0., 1.);
    Color out = 0;
    for (int i : {0, 8, 16})
        out |= Color(std::round((a >> i & 255) * (1 - t) + (b >> i & 255) * t)) << i;
    return out;
}
struct Canvas {
    int w, h;
    std::vector<std::array<Byte, 4>> data;
    Canvas(int w, int h) : w(w), h(h), data(w * h) {}
    void dot(int x, int y, Color c) {
        if (x >= 0 && x < w && y >= 0 && y < h)
            data[y * w + x] = {Byte(c >> 16), Byte(c >> 8), Byte(c), 255};
    }
    void box(int x, int y, int width, int height, Color c) {
        for (int j = y; j < y + height; ++j)
            for (int i = x; i < x + width; ++i)
                dot(i, j, c);
    }
    void disc(int x, int y, int r, Color c) {
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i)
                if (i * i + j * j <= r * r) dot(x + i, y + j, c);
    }
    void art(int x, int y, const std::vector<std::string>& lines,
             const std::map<char, Color>& pal) {
        for (auto& line : lines) {
            int i = x;
            for (auto ch : line) {
                if (ch != '.') dot(i, y, pal.at(ch));
                ++i;
            }
            ++y;
        }
    }
    void save(const std::string& name) {
        png_image img{};
        img.version = PNG_IMAGE_VERSION;
        img.width = w;
        img.height = h;
        img.format = PNG_FORMAT_RGBA;
        if (!png_image_write_to_file(&img, (folder / name).string().c_str(), 0, data.data(), 0,
                                     nullptr))
            throw std::runtime_error(img.message);
        png_image_free(&img);
    }
};
} // namespace pixel_art
