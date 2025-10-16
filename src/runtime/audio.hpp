#pragma once
#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace rook {
class Audio {
    using Samples = std::vector<float>;
    using Clip = std::shared_ptr<Samples>;
    static constexpr int rate = 44100;
    struct Voice {
        Clip clip;
        size_t pos = 0;
        float volume = 0;
    };
    std::vector<Clip> sounds;
    std::map<std::string, int> paths;
    SDL_AudioDeviceID device = 0;
    std::array<Voice, 16> voices;
    unsigned next = 0;
    bool attempted = false;
    static void mix(void* user, Uint8* stream, int bytes) {
        auto& self = *static_cast<Audio*>(user);
        auto* out = reinterpret_cast<float*>(stream);
        size_t count = bytes / sizeof(float);
        std::fill_n(out, count, 0.f);
        for (auto& voice : self.voices) {
            if (!voice.clip) continue;
            size_t n = std::min(count, voice.clip->size() - voice.pos);
            for (size_t i = 0; i < n; ++i)
                out[i] += (*voice.clip)[voice.pos++] * voice.volume;
        }
        for (size_t i = 0; i < count; ++i)
            out[i] = std::clamp(out[i], -1.f, 1.f);
    }
    void enqueue(Clip clip, float volume) {
        if (!attempted) {
            attempted = true;
            SDL_AudioSpec spec{};
            spec.freq = rate;
            spec.format = AUDIO_F32SYS;
            spec.channels = 1;
            spec.samples = 512;
            spec.userdata = this;
            spec.callback = mix;
            if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0)
                device = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
            if (device)
                SDL_PauseAudioDevice(device, 0);
            else
                SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "Audio disabled: %s", SDL_GetError());
        }
        if (!device) return;
        SDL_LockAudioDevice(device);
        voices[next++ % voices.size()] = {std::move(clip), 0, volume};
        SDL_UnlockAudioDevice(device);
    }

  public:
    ~Audio() {
        if (device) SDL_CloseAudioDevice(device);
        if (attempted) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    int load(const std::string& path) {
        if (paths.contains(path)) return paths.at(path);
        SDL_AudioSpec spec{};
        Uint8* data = nullptr;
        Uint32 size = 0;
        if (!SDL_LoadWAV(path.c_str(), &spec, &data, &size))
            throw std::runtime_error("cannot load WAV " + path + ": " + SDL_GetError());
        std::unique_ptr<Uint8, decltype(&SDL_FreeWAV)> handle(data, SDL_FreeWAV);
        SDL_AudioCVT cvt{};
        if (SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_F32SYS, 1, rate) <
            0)
            throw std::runtime_error(SDL_GetError());
        if (cvt.len_mult <= 0 || uint64_t(size) * cvt.len_mult > 128 * 1024 * 1024)
            throw std::runtime_error("audio clip too large");
        auto clip =
            std::make_shared<Samples>((size * cvt.len_mult + sizeof(float) - 1) / sizeof(float));
        cvt.buf = reinterpret_cast<Uint8*>(clip->data());
        cvt.len = int(size);
        std::copy_n(data, size, cvt.buf);
        if (SDL_ConvertAudio(&cvt) < 0) throw std::runtime_error(SDL_GetError());
        clip->resize(cvt.len_cvt / sizeof(float));
        sounds.push_back(std::move(clip));
        return paths[path] = int(sounds.size());
    }
    void play(int64_t id, double volume, bool muted) {
        if (id <= 0 || uint64_t(id) > sounds.size())
            throw std::runtime_error("invalid sound handle");
        if (!(volume >= 0 && volume <= 1)) throw std::runtime_error("volume must be 0..1");
        if (!muted) enqueue(sounds[id - 1], float(volume));
    }
    void tone(double hz, double seconds, bool muted) {
        if (!(hz >= 10 && hz <= 20000 && seconds > 0 && seconds <= 10))
            throw std::runtime_error("invalid tone frequency or duration");
        if (muted) return;
        auto clip = std::make_shared<Samples>(size_t(rate * seconds));
        for (size_t i = 0; i < clip->size(); ++i) {
            double envelope = std::min(1.0, double(i) / 100) * (1.0 - double(i) / clip->size());
            (*clip)[i] = float(std::sin(6.283185307179586 * hz * double(i) / rate) * envelope);
        }
        enqueue(std::move(clip), 0.2f);
    }
};
} // namespace rook
