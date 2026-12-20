// Original artwork for Neon Relay. Rebuild the PNGs with the relay_art target.
#include "pixel_art.hpp"
#include <iostream>
#include <string_view>

namespace {
using namespace pixel_art;
struct Point {
    int x, y;
};
void line(Canvas& a, Point p, Point q, Color color) {
    int steps = std::max({1, std::abs(p.x - q.x), std::abs(p.y - q.y)});
    for (int i = 0; i <= steps; ++i)
        a.dot(p.x + (q.x - p.x) * i / steps, p.y + (q.y - p.y) * i / steps, color);
}
void band(Canvas& a, Point p, Point q, int bottom, Color top, Color low) {
    for (int x = p.x; x < q.x; ++x) {
        int edge = p.y + (q.y - p.y) * (x - p.x) / (q.x - p.x);
        for (int y = edge; y <= bottom; ++y) {
            double t = double(y - edge) / std::max(1, bottom - edge);
            a.dot(x, y, blend(top, low, std::floor(t * 5) / 5));
        }
    }
}
void ridge(Canvas& a, const std::vector<Point>& path, Color light, Color dark, Color low) {
    for (size_t i = 1; i < path.size(); ++i) {
        auto p = path[i - 1], q = path[i];
        bool lit = (p.x < 192) == (p.y < q.y);
        band(a, p, q, 106, lit ? light : dark, low);
        if (lit) line(a, p, q, blend(light, 0xffb19b, .23));
    }
}
void landscape() {
    Canvas a(384, 216);
    constexpr Point sun{201, 69};
    for (int y = 0; y < a.h; ++y) {
        double h = y / 2 * 2;
        auto base = h < 47   ? blend(0x120e36, 0x522b89, h / 47)
                    : h < 83 ? blend(0x522b89, 0xe35b9c, (h - 47) / 36)
                             : blend(0xe35b9c, 0xffa176, (h - 83) / 18);
        for (int x = 0; x < a.w; ++x) {
            double g = std::max(0., 1. - std::hypot(x - sun.x, y - sun.y) / 116);
            a.dot(x, y, blend(base, 0xff9574, std::floor(g * g * 24) / 22));
        }
    }
    for (int i = 0; i < 174; ++i) {
        int x = rng(384), y = rng(73);
        Color c = i % 4 ? 0xa391dc : 0xfff4e1;
        a.dot(x, y, c);
        if (i % 18 == 0) {
            a.box(x - 1, y, 3, 1, c);
            a.box(x, y - 2, 1, 5, c);
        }
    }
    for (int i = 0; i < 38; ++i) {
        int y = 44 + rng(42), x = rng(384);
        a.box(x, y, rng(32) + 4, 1, blend(0x894199, 0xff9972, (y - 45) / 38.));
    }
    for (int y = -34; y <= 34; ++y) {
        int w = int(std::sqrt(34 * 34 - y * y));
        if (y > -3 && (y + 4) % 6 < (y + 14) / 10) continue;
        a.box(sun.x - w, sun.y + y, w * 2 + 1, 1, blend(0xfff9ac, 0xff5c64, (y + 31) / 61.));
    }
    ridge(a,
          {{0, 79},
           {55, 61},
           {74, 73},
           {89, 67},
           {107, 75},
           {132, 62},
           {162, 81},
           {174, 75},
           {197, 94},
           {231, 84},
           {260, 61},
           {287, 76},
           {316, 53},
           {348, 71},
           {384, 57}},
          0xe67399, 0xa94f9c, 0xff8e83);
    ridge(a,
          {{0, 69},
           {31, 51},
           {59, 69},
           {68, 65},
           {86, 76},
           {108, 73},
           {145, 89},
           {168, 85},
           {199, 101},
           {240, 93},
           {269, 72},
           {277, 78},
           {302, 69},
           {337, 48},
           {347, 53},
           {353, 49},
           {384, 65}},
          0x9856a4, 0x653b93, 0xdb6097);
    for (int x = 0; x < a.w;) {
        int w = 2 + rng(6), h = 2 + rng(10) + std::abs(192 - x) / 10;
        if (x > 156 && x < 228) h = h / 2;
        int top = 103 - h;
        a.box(x, top, w, h, 0x452c78);
        a.box(x, top, 1, h, 0x573782);
        if (rng(3) == 0) {
            a.box(x + 1, top - 4, 1, 4, 0x452c78);
            a.dot(x + 1, top - 5, 0xff96ae);
        }
        for (int i = 0; i < h / 4; ++i)
            a.dot(x + rng(w), top + rng(h), rng(3) ? 0x9f55bc : 0xfba696);
        x += w;
    }
    ridge(a,
          {{0, 54},
           {33, 71},
           {65, 86},
           {112, 96},
           {147, 103},
           {178, 104},
           {228, 104},
           {270, 98},
           {313, 85},
           {324, 86},
           {356, 69},
           {384, 61}},
          0x56388b, 0x322460, 0x281b57);
    // Foreground towers. Highlight only the edges facing the sunset.
    for (int side : {0, 1})
        for (int i = 0; i < 11; ++i) {
            int x = i * 10 + rng(5), w = 6 + rng(8), h = (118 - x) * (36 + rng(43)) / 160 + 3;
            if (side) x = 384 - x - w;
            int y = 105 - h;
            a.box(x, y, w, h, 0x191544);
            a.box(x + (side ? 0 : w - 2), y, 2, h, 0x362261);
            a.box(x + 2, y - 2, w - 4, 2, 0x191544);
            if (i % 4 == 1) {
                a.box(x + 3, y - 9, 1, 10, 0x191544);
                a.dot(x + 3, y - 10, 0xff6a92);
            }
            for (int j = y + 2; j < 103; j += 4)
                for (int k = x + 1; k < x + w - 1; k += 3)
                    if (rng(5) < 2) a.box(k, j, 2, 1, rng(3) ? 0x7447a7 : 0xf074ad);
        }
    for (int y = 104; y < 216; ++y)
        a.box(0, y, 384, 1, blend(0x382164, 0x0b0c24, (y - 104) / 93.));
    for (int j = 0; j < 130; ++j) {
        int x = rng(384), y = 105 + rng(105);
        a.box(x, y, rng(17) + 2, 1, blend(0x58307b, 0x18143f, (y - 104) / 87.));
    }
    a.save("horizon.png");
}
void title() {
    Canvas a(260, 36);
    // Nine-row italic lettering with a one-pixel highlight and a hard shadow.
    const std::map<char, std::array<int, 9>> letters = {
        {'N', {97, 113, 121, 93, 79, 71, 67, 65, 65}},
        {'E', {127, 64, 64, 64, 126, 64, 64, 64, 127}},
        {'O', {62, 99, 65, 65, 65, 65, 65, 99, 62}},
        {'R', {126, 67, 65, 67, 126, 120, 76, 70, 67}},
        {'L', {64, 64, 64, 64, 64, 64, 64, 64, 127}},
        {'A', {28, 54, 99, 65, 65, 127, 65, 65, 65}},
        {'Y', {65, 65, 99, 54, 28, 8, 8, 8, 8}}};
    auto draw = [&](int dx, int dy, Color outline) {
        int x = 12;
        for (char letter : std::string_view("NEON RELAY")) {
            if (letter == ' ') {
                x += 11;
                continue;
            }
            auto& rows = letters.at(letter);
            for (int y = 0; y < 27; ++y) {
                Color c = x < 110 ? blend(0xf1ffed, 0x38e6ff, y / 26.)
                                  : blend(0xfff8c5, 0xff7692, y / 26.);
                if (y == 14) c = x < 110 ? 0x64c2f9 : 0xff6a92;
                if (y == 15 || y == 0) c = 0xfffcfa;
                for (int j = 0; j < 7; ++j)
                    if (rows[y / 3] & (64 >> j))
                        a.box(dx + x + (26 - y) / 3 + j * 3, 3 + dy + y, 4, 1,
                              outline ? outline : c);
            }
            x += 25;
        }
    };
    for (int y = -2; y <= 5; ++y)
        for (int x = -2; x <= 2; ++x)
            draw(x, y, 0x180e3e);
    draw(0, 3, 0x773784);
    draw(0, 0, 0);
    a.save("title.png");
}

void ship() {
    // Draw the starboard half once, then reflect it through the centreline.
    const std::map<char, Color> palette = {{'#', 0x090c29}, {'B', 0x222155}, {'b', 0x3d4288},
                                           {'G', 0x706ecc}, {'g', 0xacb8f2}, {'W', 0xfff8ed},
                                           {'w', 0xd6ebff}, {'T', 0x37e7f3}, {'t', 0x2288d2},
                                           {'M', 0xff426d}, {'m', 0xad255e}, {'Y', 0xffc952}};
    const std::vector<std::string> rows = {
        "##..........................", "WW#.........................",
        "WWW#........................", "TgWW#...............##......",
        "TTgWW#..............#W#.....", "TTTgWW#.............#WW#....",
        "ttTTgWW#............#Wg#....", "BttTTgWW#..........#WMg#....",
        "BBttTTgWW##.......#WMMg#....", "BBBttTgWWWW##....#WWMMg#....",
        "BBBBbggWgWWWW####WWMMmg#....", "bbBGggWWgWWWWWWWWWMMmgW#....",
        "GgggWWWWgGgWWWWWWMMmgWW#....", "wwWWWWggGBbgWWWWMMmgWWWW#...",
        "WWggggGGBBbGggWMMmgWWWWWW#..", "gGGBBBB#BBbBGgMMMggggggggW#.",
        "BB#MMMMM#BB#bbGggggGGGGGGG#.", "bb#YYYYY#bB#BBBBBBBBBBBBBB#.",
        "BB#WWWWW#BB#bGGb#MMMMM#BB#..", "##B#####B##Bbggb#YYYYY###...",
        "..#bbbbB#..#bbbb#WWWWW#.....", "...#####....##########......"};
    Canvas a(56, 24);
    a.art(28, 0, rows, palette);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < 28; ++x)
            a.data[y * a.w + x] = a.data[y * a.w + 55 - x];
    a.save("ship.png");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Pass the output asset directory\n";
        return 1;
    }
    pixel_art::folder = argv[1];
    std::filesystem::create_directories(pixel_art::folder);
    landscape();
    title();
    ship();
}
