#include "audio.hpp"
#include "font.hpp"
#include "raster.hpp"
#include "rook/runtime.hpp"
#include <fstream>
#include <png.h>
#include <set>
#include <sstream>
#include <thread>

namespace rook {
namespace {
using Clock = std::chrono::steady_clock;
using Keys = std::set<std::string>;
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
void sdlCheck(bool ok) {
    if (!ok) throw std::runtime_error(std::string("SDL: ") + SDL_GetError());
}
int dim(int64_t n, int lo = 1, int hi = 4096) {
    if (n < lo || n > hi)
        throw std::runtime_error("expected dimension in " + std::to_string(lo) + ".." +
                                 std::to_string(hi));
    return int(n);
}
int pixel(double x) {
    if (!std::isfinite(x)) throw std::runtime_error("invalid drawing coordinate");
    return int(std::round(std::clamp(x, -100000.0, 100000.0)));
}
std::string keyName(std::string name) {
    for (auto& c : name)
        if (c >= 'A' && c <= 'Z') c += 32;
    if (name == "return") return "enter";
    if (name == "esc") return "escape";
    return name;
}
struct Video {
    bool initialized = false;
    ~Video() {
        if (initialized) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
};
struct Image {
    png_image img{};
    Image() { img.version = PNG_IMAGE_VERSION; }
    ~Image() { png_image_free(&img); }
};
struct Game final : Platform {
    const Options& opts;
    Video video;
    Window win{nullptr, SDL_DestroyWindow};
    Surface canvas{nullptr, SDL_FreeSurface};
    Renderer render{nullptr, SDL_DestroyRenderer};
    std::vector<Texture> images;
    std::map<fs::path, int> cache;
    Audio audio;
    Raster raster;
    Keys keys, hit;
    std::map<uint64_t, Keys> replay;
    int scale = 1, mx = 0, my = 0;
    double camX = 0, camY = 0;
    bool live = false;
    uint64_t frame = 0;
    Clock::time_point deadline;
    explicit Game(const Options& o) : opts(o) {
        if (!o.input.empty()) {
            std::ifstream in(o.input);
            if (!in) throw std::runtime_error("cannot open input replay: " + o.input.string());
            std::string line;
            while (std::getline(in, line)) {
                std::istringstream row(line.substr(0, line.find('#')));
                row >> std::ws;
                if (row.eof()) continue;
                uint64_t n;
                if (!(row >> n) || replay.contains(n))
                    throw std::runtime_error("invalid or duplicate replay frame: " + line);
                Keys& entry = replay[n];
                std::string key;
                while (row >> key)
                    entry.insert(keyName(key));
            }
        }
    }
    fs::path asset(const std::string& name) const {
        auto root = fs::weakly_canonical(
            fs::absolute(opts.assets.empty() ? fs::path("assets") : opts.assets));
        auto path = fs::weakly_canonical(root / name);
        auto rel = path.lexically_relative(root);
        if (rel.empty() || *rel.begin() == ".." || !fs::is_regular_file(path))
            throw std::runtime_error("asset unavailable: " + name + " in " + root.string());
        return path;
    }
    int texture(const fs::path& file) {
        if (cache.contains(file)) return cache.at(file);
        Image png;
        auto& img = png.img;
        if (!png_image_begin_read_from_file(&img, file.string().c_str()))
            throw std::runtime_error("cannot read PNG: " + file.string());
        dim(img.width, 1, 8192);
        dim(img.height, 1, 8192);
        img.format = PNG_FORMAT_RGBA;
        std::vector<unsigned char> bytes(PNG_IMAGE_SIZE(img));
        if (!png_image_finish_read(&img, nullptr, bytes.data(), 0, nullptr))
            throw std::runtime_error("invalid PNG: " + file.string());
        Texture tex(SDL_CreateTexture(render.get(), SDL_PIXELFORMAT_RGBA32,
                                      SDL_TEXTUREACCESS_STATIC, int(img.width), int(img.height)),
                    SDL_DestroyTexture);
        sdlCheck(tex != nullptr);
        sdlCheck(SDL_UpdateTexture(tex.get(), nullptr, bytes.data(), int(img.width) * 4) == 0);
        sdlCheck(SDL_SetTextureBlendMode(tex.get(), SDL_BLENDMODE_BLEND) == 0);
        images.push_back(std::move(tex));
        return cache[file] = int(images.size());
    }
    void poll() {
        hit.clear();
        if (win) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) live = false;
                if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                    keys.clear();
                if (!opts.input.empty()) continue;
                if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
                    auto key = keyName(SDL_GetKeyName(e.key.keysym.sym));
                    if (e.type == SDL_KEYUP)
                        keys.erase(key);
                    else if (keys.insert(key).second)
                        hit.insert(key);
                }
                if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
                    auto key = "mouse" + std::to_string(e.button.button);
                    if (e.type == SDL_MOUSEBUTTONUP)
                        keys.erase(key);
                    else if (keys.insert(key).second)
                        hit.insert(key);
                }
            }
            SDL_GetMouseState(&mx, &my);
            mx /= scale;
            my /= scale;
        }
        if (auto it = replay.find(frame); it != replay.end()) {
            for (auto& k : it->second)
                if (!keys.contains(k)) hit.insert(k);
            keys = it->second;
        }
        if (opts.frames && frame >= opts.frames) live = false;
    }
    void open(const CvValue* a) {
        if (canvas) throw std::runtime_error("window already open");
        int w = dim(a[0].i), h = dim(a[1].i);
        scale = dim(a[3].i, 1, 16);
        if (w * scale > 8192 || h * scale > 8192)
            throw std::runtime_error("scaled window exceeds 8192 pixels");
        if (!opts.headless) {
            if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
                throw std::runtime_error("video unavailable, try --headless: " +
                                         std::string(SDL_GetError()));
            video.initialized = true;
            win.reset(SDL_CreateWindow(cv_chars(a[2]), SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, w * scale, h * scale, 0));
            sdlCheck(win != nullptr);
        }
        canvas.reset(SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32));
        sdlCheck(canvas != nullptr);
        SDL_SetSurfaceBlendMode(canvas.get(), SDL_BLENDMODE_NONE);
        render.reset(SDL_CreateSoftwareRenderer(canvas.get()));
        sdlCheck(render != nullptr);
        live = true;
        deadline = Clock::now();
        poll();
    }
    void present() {
        SDL_RenderPresent(render.get());
        if (win) {
            auto* screen = SDL_GetWindowSurface(win.get());
            sdlCheck(screen && SDL_BlitScaled(canvas.get(), nullptr, screen, nullptr) == 0);
            sdlCheck(SDL_UpdateWindowSurface(win.get()) == 0);
            deadline += std::chrono::nanoseconds(16666667);
            std::this_thread::sleep_until(deadline);
            if (Clock::now() - deadline > std::chrono::milliseconds(100)) deadline = Clock::now();
        }
        ++frame;
        poll();
    }
    void finish() override {
        if (opts.screenshot.empty()) return;
        if (!canvas) throw std::runtime_error("no window to capture");
        Image png;
        auto& img = png.img;
        img.width = canvas->w;
        img.height = canvas->h;
        img.format = PNG_FORMAT_RGBA;
        if (!png_image_write_to_file(&img, opts.screenshot.string().c_str(), 0, canvas->pixels,
                                     canvas->pitch, nullptr))
            throw std::runtime_error("cannot save screenshot: " + opts.screenshot.string());
    }
    void color(int64_t rgb) {
        uint32_t value = uint32_t(rgb);
        SDL_SetRenderDrawColor(render.get(), Uint8(value >> 16), Uint8(value >> 8), Uint8(value),
                               255);
    }
    void box(int x, int y, int w, int h) {
        if (w <= 0 || h <= 0) return;
        SDL_Rect dst{x, y, w, h};
        SDL_RenderFillRect(render.get(), &dst);
    }
    void text(const char* s, int x, int y, int size) {
        int start = x;
        for (; *s; ++s) {
            if (*s == '\n') {
                x = start;
                y += size * 9;
                continue;
            }
            if (y >= canvas->h) return;
            if (x >= canvas->w) continue;
            auto rows = glyph(*s);
            for (int j = 0; j < 7; ++j)
                for (int i = 0; i < 5; ++i)
                    if (rows[j] & (16 >> i)) box(x + size * i, y + size * j, size, size);
            x += 6 * size;
        }
    }
    CvValue call(CvBuiltin op, const CvValue* a) override {
        if (op == CV_Window) {
            open(a);
            return cv_void();
        }
        if (!canvas) throw std::runtime_error("call window() before using the game API");
        auto x = [&](int i) { return pixel(a[i].f - camX); };
        auto y = [&](int i) { return pixel(a[i].f - camY); };
        switch (op) {
        case CV_Running:
            return cv_bool(live);
        case CV_Quit:
            live = false;
            break;
        case CV_Present:
            present();
            break;
        case CV_Frame:
            return cv_int(frame);
        case CV_Delta:
            return cv_float(1.0 / 60);
        case CV_Down:
            return cv_bool(keys.contains(keyName(cv_chars(a[0]))));
        case CV_Pressed:
            return cv_bool(hit.contains(keyName(cv_chars(a[0]))));
        case CV_MouseX:
            return cv_int(mx);
        case CV_MouseY:
            return cv_int(my);
        case CV_Camera:
            camX = a[0].f;
            camY = a[1].f;
            break;
        case CV_ClearScreen:
            raster.clear();
            color(a[0].i);
            SDL_RenderClear(render.get());
            break;
        case CV_Pixel:
            color(a[2].i);
            SDL_RenderDrawPoint(render.get(), x(0), y(1));
            break;
        case CV_Rect:
            color(a[4].i);
            box(x(0), y(1), pixel(a[2].f), pixel(a[3].f));
            break;
        case CV_Line:
            color(a[4].i);
            SDL_RenderDrawLine(render.get(), x(0), y(1), x(2), y(3));
            break;
        case CV_Circle: {
            color(a[3].i);
            int cx = x(0), cy = y(1), r = dim(pixel(a[2].f), 0, 8192);
            for (int j = std::max(-r, -cy); j <= std::min(r, canvas->h - 1 - cy); ++j) {
                int d = int(std::sqrt(double(r * r - j * j)));
                SDL_RenderDrawLine(render.get(), cx - d, cy + j, cx + d, cy + j);
            }
            break;
        }
        case CV_Text:
            color(a[3].i);
            text(cv_chars(a[0]), x(1), y(2), dim(a[4].i, 1, 128));
            break;
        case CV_Texture:
            return cv_int(texture(asset(cv_chars(a[0]))));
        case CV_Blit: {
            auto id = a[0].i;
            if (id <= 0 || uint64_t(id) > images.size())
                throw std::runtime_error("invalid texture handle");
            auto* tex = images[id - 1].get();
            int w, h;
            SDL_QueryTexture(tex, nullptr, nullptr, &w, &h);
            SDL_Rect src{dim(a[1].i, 0, w), dim(a[2].i, 0, h), dim(a[3].i, 1, w),
                         dim(a[4].i, 1, h)};
            if (src.x + src.w > w || src.y + src.h > h)
                throw std::runtime_error("sprite outside texture");
            int z = dim(a[7].i, 1, 32);
            SDL_Rect dst{x(5), y(6), src.w * z, src.h * z};
            if (dst.w > 8192 || dst.h > 8192) throw std::runtime_error("scaled sprite too large");
            sdlCheck(SDL_RenderCopyEx(render.get(), tex, &src, &dst, 0, nullptr,
                                      a[8].i ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE) == 0);
            break;
        }
        case CV_Triangle3D:
            SDL_RenderFlush(render.get());
            raster.draw(*canvas, a);
            break;
        case CV_Tone:
            audio.tone(a[0].f, a[1].f, opts.headless);
            break;
        case CV_Sound:
            return cv_int(audio.load(asset(cv_chars(a[0])).string()));
        case CV_Play:
            audio.play(a[0].i, a[1].f, opts.headless);
            break;
        default:
            throw std::runtime_error("unknown platform call");
        }
        return cv_void();
    }
};
} // namespace
std::unique_ptr<Platform> makePlatform(const Options& o) {
    return std::make_unique<Game>(o);
}
} // namespace rook
