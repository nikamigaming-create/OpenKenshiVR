// SPDX-License-Identifier: GPL-3.0-or-later
#include "foley.hpp"
#include <windows.h>
#include <wrl/client.h>
#include <xaudio2.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace okvr {
namespace {
constexpr float circle = 6.2831853f;

// A short sound under construction.
class Take {
    std::vector<float> samples_;
    unsigned seed_ = 1;

    float noise() {
        seed_ = seed_ * 1664525u + 1013904223u;
        return float(int(seed_)) / 2147483648.f;
    }

    template <class F>
    void mix(float from, F sample) {
        for (size_t i = size_t(from * foleyRate); i < samples_.size(); ++i)
            samples_[i] += sample(float(i) / foleyRate - from);
    }

public:
    explicit Take(float seconds) : samples_(size_t(seconds * foleyRate)) {}

    // Something solid ringing after a blow. Its pitch may sag as it settles.
    Take& strike(float from, float hertz, float sag, float decay, float level) {
        mix(from, [=](float t) {
            const float phase = circle * (hertz * t + sag * decay * (1 - std::exp(-t / decay)));
            return level * std::exp(-t / decay) * std::sin(phase);
        });
        return *this;
    }

    // Cloth, hide or paper: noise between two pitches which swells and fades.
    Take& rub(float from, float swell, float fade, float low, float high, float level) {
        const float lowPass = 1 - std::exp(-circle * high / foleyRate),
                    highPass = 1 - std::exp(-circle * low / foleyRate);
        float smooth = 0, floor = 0;
        mix(from, [&, swell, fade, level](float t) {
            smooth += (noise() - smooth) * lowPass;
            floor += (smooth - floor) * highPass;
            const float envelope = t < swell ? t / swell : std::exp(-(t - swell) / fade);
            return level * envelope * (smooth - floor);
        });
        return *this;
    }

    // Leaves a little room above the peak, and never ends in a click.
    std::vector<float> finish(float peak) {
        const size_t tail = std::min<size_t>(samples_.size(), foleyRate / 100);
        for (size_t i = 0; i < tail; ++i)
            samples_[samples_.size() - 1 - i] *= float(i) / tail;
        float loudest = 1.e-6f;
        for (const float s : samples_)
            loudest = std::max(loudest, std::abs(s));
        for (float& s : samples_)
            s *= peak / loudest;
        return std::move(samples_);
    }
};
} // namespace

std::vector<float> foleySound(Feel feel) {
    switch (feel) {
    case Feel::Tap:
        return Take(.07f)
            .rub(0, .001f, .010f, 500, 4500, 1)
            .strike(0, 310, 40, .012f, .5f)
            .finish(.22f);
    case Feel::Page:
        return Take(.34f)
            .rub(0, .05f, .035f, 1400, 7000, 1)
            .rub(.11f, .03f, .06f, 900, 5200, .9f)
            .rub(.20f, .004f, .025f, 400, 2600, .7f)
            .finish(.30f);
    case Feel::Leather:
        return Take(.42f)
            .strike(.015f, 74, 38, .070f, 1)
            .rub(.010f, .006f, .050f, 60, 900, 2.2f)
            .rub(.09f, .06f, .07f, 300, 2400, .55f)
            .finish(.80f);
    case Feel::Lift:
        return Take(.20f)
            .rub(0, .020f, .030f, 350, 3200, 1)
            .strike(.030f, 168, 60, .022f, .45f)
            .finish(.42f);
    case Feel::Drop:
        return Take(.30f)
            .strike(0, 96, 55, .055f, 1)
            .rub(0, .002f, .028f, 80, 1500, 1.8f)
            .rub(.045f, .010f, .040f, 500, 3000, .35f)
            .finish(.85f);
    case Feel::Wood:
        return Take(.24f)
            .strike(0, 232, 20, .040f, .8f)
            .strike(0, 610, 0, .026f, .7f)
            .strike(0, 1380, 0, .013f, .4f)
            .rub(0, .001f, .006f, 800, 6000, .7f)
            .strike(.085f, 610, 0, .014f, .16f)
            .finish(.75f);
    case Feel::Buckled:
        return Take(.26f)
            .rub(0, .030f, .030f, 300, 2200, .8f)
            .strike(.075f, 2350, 0, .016f, .5f)
            .strike(.115f, 1720, 0, .030f, .8f)
            .strike(.115f, 3900, 0, .018f, .5f)
            .strike(.115f, 130, 40, .030f, .8f)
            .finish(.55f);
    case Feel::Loosened:
        return Take(.20f)
            .strike(0, 2100, 0, .018f, .6f)
            .strike(0, 3400, 0, .012f, .4f)
            .rub(.015f, .030f, .045f, 300, 2400, .8f)
            .finish(.42f);
    default:
        return {};
    }
}

namespace {
// Creating the audio device needs COM, which no thread here has started.
class ComUse {
    CO_MTA_USAGE_COOKIE cookie_{};

public:
    ComUse() { CoIncrementMTAUsage(&cookie_); }

    ~ComUse() {
        if (cookie_)
            CoDecrementMTAUsage(cookie_);
    }

    ComUse(const ComUse&) = delete;
    ComUse& operator=(const ComUse&) = delete;
};
} // namespace

struct Foley::Player {
    static constexpr unsigned voiceCount = 4;

    // Pieces of left and right. They outlive the voices which play them.
    std::vector<float> sounds[unsigned(Feel::count)][2];
    ComUse com;
    Microsoft::WRL::ComPtr<IXAudio2> engine;
    IXAudio2MasteringVoice* master{};
    std::array<IXAudio2SourceVoice*, voiceCount> voices{};
    unsigned next{};

    // Null when Windows has nothing to play on.
    static std::unique_ptr<Player> open(float volume) {
        auto player = std::make_unique<Player>();
        if (FAILED(XAudio2Create(&player->engine))
            || FAILED(player->engine->CreateMasteringVoice(&player->master, 2, foleyRate)))
            return nullptr;
        player->master->SetVolume(volume);
        constexpr WORD channels = 2, bytes = sizeof(float);
        const WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, channels, foleyRate,
            foleyRate * channels * bytes, channels * bytes, 8 * bytes, 0};
        for (auto& voice : player->voices)
            if (FAILED(player->engine->CreateSourceVoice(&voice, &format)))
                return nullptr;
        for (unsigned feel = 1; feel < unsigned(Feel::count); ++feel)
            player->place(feel, foleySound(Feel(feel)));
        return player;
    }

    ~Player() {
        for (auto* voice : voices)
            if (voice)
                voice->DestroyVoice();
        if (master)
            master->DestroyVoice();
    }

    // Nearer to the ear on the side of the hand.
    void place(unsigned feel, const std::vector<float>& sound) {
        constexpr float farEar = .62f;
        for (unsigned hand = 0; hand < 2; ++hand)
            for (const float s : sound) {
                sounds[feel][hand].push_back(hand ? s * farEar : s);
                sounds[feel][hand].push_back(hand ? s : s * farEar);
            }
    }

    void play(Feel feel, unsigned hand) {
        const auto& sound = sounds[unsigned(feel)][hand & 1];
        if (sound.empty())
            return;
        auto* voice = voices[next++ % voiceCount];
        voice->Stop();
        voice->FlushSourceBuffers();
        XAUDIO2_BUFFER buffer{};
        buffer.Flags = XAUDIO2_END_OF_STREAM;
        buffer.AudioBytes = UINT32(sound.size() * sizeof(float));
        buffer.pAudioData = reinterpret_cast<const BYTE*>(sound.data());
        if (SUCCEEDED(voice->SubmitSourceBuffer(&buffer)))
            voice->Start();
    }
};

Foley::Foley(float volume) {
    if (volume > 0)
        opening_.start(std::launch::async, [volume] { return Player::open(volume); });
}

Foley::~Foley() = default;

void Foley::play(Feel feel, unsigned hand) {
    if (auto opened = opening_.take())
        player_ = std::move(*opened);
    if (player_)
        player_->play(feel, hand);
}
} // namespace okvr
