// Rebuild the original Moonkeep pixel art and pickup sound. No external assets.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <png.h>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using Color = uint32_t;
using Byte = unsigned char;
fs::path folder;
uint32_t state = 23456;
int rng(int n) {
    state = 1664525u * state + 1013904223u;
    return int((state >> 8) % n);
}
Color blend(Color a, Color b, double t) {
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
void sky() {
    Canvas a(384, 216);
    const int mx = 277, my = 67;
    for (int j = 0; j < 216; ++j)
        for (int i = 0; i < 384; ++i) {
            double y = j / 3 * 3;
            Color c = y < 105 ? blend(0x121535, 0x4956a5, y / 105)
                              : blend(0x4956a5, 0xe488ac, (y - 105) / 77);
            double d = std::hypot(i - mx, j - my);
            double halo = std::max(0., 1 - d / 105);
            c = blend(c, 0x62dbff, std::floor(halo * halo * 18) / 22);
            a.dot(i, j, c);
        }
    for (int i = 0; i < 156; ++i) {
        int x = rng(384), y = rng(125);
        if (i % 15 == 0) {
            a.box(x - 1, y, 3, 1, 0x92cdee);
            a.box(x, y - 2, 1, 5, 0x92cdee);
        }
        a.dot(x, y, (i % 3) ? 0xbad4ff : 0x818ed4);
    }
    a.disc(mx, my, 37, 0x75c8ef);
    a.disc(mx, my, 36, 0xb1f3fa);
    a.disc(mx, my, 35, 0xfffce3);
    a.disc(mx - 2, my - 3, 32, 0xe1faf1);
    for (auto [x, y, r] : std::vector<std::array<int, 3>>{{-17, -6, 7},
                                                          {4, 19, 4},
                                                          {7, 11, 3},
                                                          {-8, -13, 4},
                                                          {-14, 10, 3},
                                                          {19, -16, 5},
                                                          {12, -21, 2}}) {
        a.disc(mx + x, my + y, r, 0xd1f4f0);
        a.disc(mx + x - 1, my + y - 1, r - 1, 0xc8efef);
    }
    for (int i = 0; i < 22; ++i) {
        int x = rng(400) - 20, y = 65 + rng(80);
        if (x > 153 && x < 314 && y < 90) continue;
        Color c = y < 96 ? 0x596bb7 : 0x8a7bca;
        for (int k = 0; k < 5; ++k) {
            int size = rng(10) + 3;
            int at = x + k * size;
            a.box(at, y - size / 2, size * 2, size / 2 + 1, c);
            a.box(at + 1, y - size / 2 - 1, size * 2 - 2, 1, 0xa69ddd);
        }
        a.box(x - 14, y + 3, 70, 1, c);
    }
    for (int i = 0; i < 384; ++i) {
        int y = int(134 + 10 * std::sin(i * .05) + 4 * std::cos(i * .14)) + rng(2);
        a.box(i, y, 1, 216 - y, 0x7168af);
    }
    a.save("sky.png");
}
void tower(Canvas& a, int cx, int y, int w, int h, bool spire, bool light) {
    Color stone = light ? 0x423f80 : 0x36376d;
    Color edge = light ? 0x7965aa : 0x5e548d;
    Color shade = light ? 0x35366f : 0x282958;
    int x = cx - w / 2;
    a.box(x, y, w, h, stone);
    a.box(x + w * 2 / 3, y, w / 3 + 1, h, shade);
    a.box(x, y, 2, h, edge);
    a.box(x - 2, y - 4, w + 4, 6, stone);
    a.box(x - 1, y + 2, w + 2, 2, shade);
    if (spire) {
        for (int j = 0; j < w * 2; ++j) {
            double t = double(j) / (w * 2);
            int r = int((w / 2 + 3) * std::pow(t, 1.6));
            a.box(cx - r, y - 4 - w * 2 + j, r * 2 + 1, 1, shade);
            a.dot(cx - r, y - 4 - w * 2 + j, edge);
        }
        int top = y - w * 2 - 4;
        a.box(cx, top - 9, 1, 11, shade);
        a.box(cx + 1, top - 8, 8, 4, 0xd3608d);
        a.box(cx + 7, top - 7, 6, 3, 0xff8d98);
        a.dot(cx, top - 10, 0xffeaab);
    } else
        for (int i = x - 2; i < x + w + 2; i += 5)
            a.box(i, y - 7, 3, 4, stone);
    for (int i = x + 4; i < x + w - 2; i += 5)
        for (int j = y + 8; j < y + h - 6; j += 12) {
            auto c = rng(6) == 0 ? 0xffc37d : shade;
            a.box(i, j, 2, 5, c);
            a.dot(i, j - 1, c);
        }
}
void city() {
    Canvas a(480, 216);
    for (int i = 0; i < 480; ++i) {
        int y = 146 + int(11 * std::sin(i * .05)) + rng(5);
        a.box(i, y, 1, 216 - y, 0x545394);
    }
    for (int i = 0; i < 44; ++i) {
        int x = rng(480), y = 119 + rng(50);
        if (x > 95 && x < 235 && y < 135) y += 20;
        tower(a, x, y, 7 + rng(10), 80, rng(4) == 0, true);
    }
    tower(a, 317, 105, 40, 90, false, false);
    tower(a, 310, 76, 18, 80, true, true);
    tower(a, 329, 88, 13, 63, true, true);
    tower(a, 342, 105, 15, 58, true, false);
    tower(a, 296, 95, 16, 65, true, false);
    tower(a, 281, 117, 16, 70, false, false);
    tower(a, 62, 96, 14, 69, true, true);
    tower(a, 44, 122, 16, 52, false, false);
    for (int i = 0; i < 480; ++i) {
        int y = 165 + int(10 * std::sin(i * .042)) + rng(3);
        a.box(i, y, 1, 216 - y, 0x252854);
        if (rng(12) == 0) {
            int h = 10 + rng(25);
            for (int j = 0; j < h; ++j) {
                int r = j / 6 + rng(2);
                a.box(i - r, y - h + j, 1 + 2 * r, 1, 0x252854);
            }
        }
    }
    a.save("city.png");
}
void tiles() {
    Canvas a(128, 16);
    for (int t = 0; t < 8; ++t) {
        int x = t * 16;
        a.box(x, 0, 16, 16, 0x171935);
        for (int y = 0; y < 16; y += 8)
            for (int i = -8; i < 16; i += 8) {
                int l = i + (y == 8 ? 4 : 0);
                Color c = t < 4 ? (rng(2) ? 0x353358 : 0x2b2a50) : (rng(2) ? 0x242443 : 0x21203b);
                for (int u = l; u < l + 7; ++u)
                    if (u >= 0 && u < 16) {
                        a.box(x + u, y, 1, 7, c);
                        a.dot(x + u, y, blend(c, 0x7773a8, .31));
                        if (rng(3) == 0) a.dot(x + u, y + 2 + rng(4), 0x1b1b39);
                    }
            }
        if (t < 4) {
            a.box(x, 0, 16, 6, 0x171b42);
            for (int u = x; u < x + 16; ++u) {
                int dy = rng(2);
                a.box(u, 0, 1, 4 + rng(4), 0x185461);
                a.box(u, 0, 1, 3 + dy, 0x269485);
                a.box(u, 0, 1, 1 + dy, 0x56d4a4);
                if (rng(3) == 0) a.dot(u, 0, 0xbbf3b3);
                if (rng(9) == 0) a.box(u, 3, 1, 4 + rng(6), 0x29887c);
            }
        }
    }
    a.save("tiles.png");
}
void sprites() {
    Canvas a(96, 72);
    const std::map<char, Color> pal{{'#', 0x10152f}, {'a', 0x495382}, {'b', 0x9fbae2},
                                    {'c', 0xe1edf6}, {'w', 0xfffff7}, {'r', 0xb53454},
                                    {'s', 0xf35b52}, {'p', 0xffaf79}, {'g', 0xf7b64e},
                                    {'y', 0xfff39c}, {'t', 0x4bfcf0}};
    for (int f = 0; f < 4; ++f) {
        int x = f * 24, y = (f % 2);
        a.art(x + 5, y,
              {".####..###..####.", ".#ww#.#ww#.#ww#..", ".#wc###wc###wc#..", ".#wwwwwwwwwwwc#..",
               ".#bccbbbbbbbbba#.", "..#cwa#########..", "..#cw###t##t##...", "..#bc###t##t##...",
               "..#accaaaaaaa#...", ".#pssssssssssr#..", ".#rssrrrrrrrrr#..", "..#bccwwwwwcb#...",
               "..#bcwwwwwwcb#...", ".#bcwwwwcwwccb#..", ".#accccbbbbbbb#..", ".##############.."},
              pal);
        for (int n = 0; n < 2; ++n) {
            int foot = x + 8 + n * 7;
            a.box(foot, 15 + y, 4, 4, 0x13162c);
            a.box(foot, 15 + y, 3, 2, 0x6d78a1);
            int offset = (n == 0 ? -1 : 1) * (f == 0 ? 2 : f == 2 ? -2 : 0);
            a.box(foot + offset - 1, 18 + y, 7, 3, 0x10152f);
            a.box(foot + offset, 18 + y, 5, 2, 0xcddbea);
        }
        for (int i = 0; i < 8; ++i) {
            int at = 8 + int(std::round(std::sin((i + f * 2) * .6) * 1.5));
            a.box(x + i, at, 1, 4, 0xb53454);
            a.box(x + i, at, 1, 2, 0xf35b52);
            a.dot(x + i, at, 0xff9767);
        }
        int cx = x + 12;
        int radius = f == 0 ? 6 : f == 2 ? 2 : 4;
        for (int j = -7; j <= 7; ++j) {
            int r = radius * (7 - std::abs(j)) / 7;
            a.box(cx - r - 1, 36 + j, r * 2 + 3, 1, 0xf47747);
            a.box(cx - r, 36 + j, r * 2 + 1, 1, 0xffcc55);
            a.box(cx - r, 36 + j, r + 1, 1, 0xfff4aa);
            if (j >= -3 && j <= 2) a.dot(cx, 36 + j, 0xffffff);
        }
        int top = 48;
        for (int j = 0; j < 24; ++j) {
            int r = j < 11 ? int(std::sqrt(121 - (11 - j) * (11 - j))) : 11;
            int w = std::max(r - 3, 0);
            a.box(cx - r, top + j, r * 2 + 1, 1, 0x151832);
            if (j != 0) a.box(cx - r + 1, top + j, r * 2 - 1, 1, 0x7577a0);
            if (j >= 3) {
                a.box(cx - w, top + j, 2 * w + 1, 1, 0x323256);
                if (j % 4 == 0) a.box(cx - w + 1, top + j, 2 * w - 1, 1, 0x212541);
            }
            if (j % 5 == 0 && j > 7) a.box(cx - r, top + j, 3, 1, 0x323256);
        }
        a.disc(cx, 62, 3, 0xe19a4f);
        a.disc(cx, 62, 2, 0xffea8d);
    }
    a.save("sprites.png");
}
void sound() {
    std::ofstream out(folder / "chime.wav", std::ios::binary);
    auto u16 = [&](unsigned n) {
        out.put(char(n));
        out.put(char(n >> 8));
    };
    auto u32 = [&](unsigned n) {
        u16(n);
        u16(n >> 16);
    };
    int rate = 22050, n = rate / 4;
    out << "RIFF";
    u32(36 + n * 2);
    out << "WAVEfmt ";
    u32(16);
    u16(1);
    u16(1);
    u32(rate);
    u32(rate * 2);
    u16(2);
    u16(16);
    out << "data";
    u32(n * 2);
    for (int j = 0; j < n; ++j) {
        double t = double(j) / rate;
        double v = std::sin(t * 6.283185 * 880) * std::exp(-22 * t);
        if (t > .06) v += std::sin((t - .06) * 6.283185 * 1320) * std::exp(-16 * (t - .06));
        u16(int(v * 15000));
    }
}
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Pass the output asset directory\n";
        return 1;
    }
    folder = argv[1];
    fs::create_directories(folder);
    sky();
    city();
    tiles();
    sprites();
    sound();
}
