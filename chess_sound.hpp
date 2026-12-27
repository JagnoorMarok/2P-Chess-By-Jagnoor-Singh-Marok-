#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace chess_sound {

enum class Effect {
    Move,
    Capture,
    Castle,
    Check,
    Promote,
    GameOver
};

class SoundBank {
public:
    bool enabled = true;

    SoundBank() {
        moveWav_     = makeMoveWav();
        captureWav_  = makeCaptureWav();
        castleWav_   = makeCastleWav();
        checkWav_    = makeCheckWav();
        promoteWav_  = makePromoteWav();
        gameOverWav_ = makeGameOverWav();
    }

    static int durationMs(Effect fx) {
        switch (fx) {
            case Effect::Move:     return 95;
            case Effect::Capture:  return 120;
            case Effect::Castle:   return 220;
            case Effect::Check:    return 240;
            case Effect::Promote:  return 320;
            case Effect::GameOver: return 550;
        }
        return 120;
    }

    void play(Effect fx) const {
        if (!enabled) return;
#ifdef _WIN32
        const std::vector<uint8_t>* buf = nullptr;
        switch (fx) {
            case Effect::Move:     buf = &moveWav_;     break;
            case Effect::Capture:  buf = &captureWav_;  break;
            case Effect::Castle:   buf = &castleWav_;   break;
            case Effect::Check:    buf = &checkWav_;    break;
            case Effect::Promote:  buf = &promoteWav_;  break;
            case Effect::GameOver: buf = &gameOverWav_; break;
        }
        if (buf && !buf->empty()) {
            PlaySoundW(reinterpret_cast<LPCWSTR>(buf->data()), nullptr,
                       SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
        }
#else
        (void)fx;
#endif
    }

private:
    static constexpr int SAMPLE_RATE = 44100;
    static constexpr double PI = 3.14159265358979323846;

    std::vector<uint8_t> moveWav_;
    std::vector<uint8_t> captureWav_;
    std::vector<uint8_t> castleWav_;
    std::vector<uint8_t> checkWav_;
    std::vector<uint8_t> promoteWav_;
    std::vector<uint8_t> gameOverWav_;

    static void appendU32(std::vector<uint8_t>& v, uint32_t x) {
        v.push_back(static_cast<uint8_t>(x & 0xFF));
        v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
        v.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
        v.push_back(static_cast<uint8_t>((x >> 24) & 0xFF));
    }

    static void appendU16(std::vector<uint8_t>& v, uint16_t x) {
        v.push_back(static_cast<uint8_t>(x & 0xFF));
        v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    }

    static std::vector<uint8_t> encodeWav(const std::vector<float>& samples) {
        uint32_t dataBytes = static_cast<uint32_t>(samples.size() * 2);
        std::vector<uint8_t> out;
        out.reserve(44 + dataBytes);

        out.insert(out.end(), {'R','I','F','F'});
        appendU32(out, 36 + dataBytes);
        out.insert(out.end(), {'W','A','V','E'});

        out.insert(out.end(), {'f','m','t',' '});
        appendU32(out, 16);             // PCM chunk size
        appendU16(out, 1);              // PCM format
        appendU16(out, 1);              // mono
        appendU32(out, SAMPLE_RATE);    // sample rate
        appendU32(out, SAMPLE_RATE * 2);// byte rate
        appendU16(out, 2);              // block align
        appendU16(out, 16);             // bits per sample

        out.insert(out.end(), {'d','a','t','a'});
        appendU32(out, dataBytes);

        for (float s : samples) {
            if (s > 1.f) s = 1.f;
            if (s < -1.f) s = -1.f;
            int16_t pcm = static_cast<int16_t>(s * 32767.f);
            appendU16(out, static_cast<uint16_t>(pcm));
        }
        return out;
    }

    static void mixWoodTap(std::vector<float>& s, double startSec, double freq,
                           double amp, double decay) {
        int start = static_cast<int>(startSec * SAMPLE_RATE);
        int len = static_cast<int>(0.085 * SAMPLE_RATE);
        for (int i = 0; i < len && start + i < static_cast<int>(s.size()); ++i) {
            double t = static_cast<double>(i) / SAMPLE_RATE;
            double env = std::exp(-t * decay);
            double pitch = freq * (1.0 - 0.35 * (t / 0.085));
            double tone = std::sin(2.0 * PI * pitch * t) * 0.72
                        + std::sin(2.0 * PI * pitch * 2.15 * t) * 0.28;
            // Short woody transient click
            double click = (t < 0.004) ? std::sin(2.0 * PI * 1450.0 * t) * (1.0 - t / 0.004) * 0.35 : 0.0;
            s[start + i] += static_cast<float>((tone * env + click) * amp);
        }
    }

    static void mixTone(std::vector<float>& s, double startSec, double durSec,
                        double freq, double amp, double decay) {
        int start = static_cast<int>(startSec * SAMPLE_RATE);
        int len = static_cast<int>(durSec * SAMPLE_RATE);
        for (int i = 0; i < len && start + i < static_cast<int>(s.size()); ++i) {
            double t = static_cast<double>(i) / SAMPLE_RATE;
            double attack = (t < 0.006) ? (t / 0.006) : 1.0;
            double env = attack * std::exp(-t * decay);
            double w = std::sin(2.0 * PI * freq * t) * 0.85
                     + std::sin(2.0 * PI * freq * 2.0 * t) * 0.15;
            s[start + i] += static_cast<float>(w * env * amp);
        }
    }

    static std::vector<uint8_t> makeMoveWav() {
        std::vector<float> s(static_cast<int>(0.095 * SAMPLE_RATE), 0.f);
        mixWoodTap(s, 0.0, 290.0, 0.42, 46.0);
        return encodeWav(s);
    }

    static std::vector<uint8_t> makeCaptureWav() {
        std::vector<float> s(static_cast<int>(0.12 * SAMPLE_RATE), 0.f);
        mixWoodTap(s, 0.0, 210.0, 0.56, 36.0);
        mixWoodTap(s, 0.012, 420.0, 0.25, 58.0);
        return encodeWav(s);
    }

    static std::vector<uint8_t> makeCastleWav() {
        std::vector<float> s(static_cast<int>(0.22 * SAMPLE_RATE), 0.f);
        mixWoodTap(s, 0.0, 280.0, 0.42, 48.0);
        mixWoodTap(s, 0.095, 340.0, 0.40, 48.0);
        return encodeWav(s);
    }

    static std::vector<uint8_t> makeCheckWav() {
        std::vector<float> s(static_cast<int>(0.24 * SAMPLE_RATE), 0.f);
        mixWoodTap(s, 0.0, 280.0, 0.34, 46.0);
        mixTone(s, 0.0, 0.22, 660.0, 0.24, 11.0);
        return encodeWav(s);
    }

    static std::vector<uint8_t> makePromoteWav() {
        std::vector<float> s(static_cast<int>(0.32 * SAMPLE_RATE), 0.f);
        mixTone(s, 0.00, 0.16, 523.25, 0.24, 9.0);
        mixTone(s, 0.08, 0.22, 783.99, 0.26, 8.0);
        return encodeWav(s);
    }

    static std::vector<uint8_t> makeGameOverWav() {
        std::vector<float> s(static_cast<int>(0.55 * SAMPLE_RATE), 0.f);
        mixTone(s, 0.00, 0.50, 392.00, 0.18, 4.5);
        mixTone(s, 0.06, 0.46, 493.88, 0.16, 4.8);
        mixTone(s, 0.12, 0.42, 587.33, 0.16, 5.2);
        return encodeWav(s);
    }
};

} // namespace chess_sound
