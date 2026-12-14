#include "ambient_sound.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>

namespace rime {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;

// Explicit local GUID definitions keep MinGW & MSVC links 100% self-contained.
constexpr GUID kClsidMMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
};
constexpr GUID kIidIMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}
};
constexpr GUID kIidIAudioClient = {
    0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}
};
constexpr GUID kIidIAudioRenderClient = {
    0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}
};
constexpr GUID kSubTypeIeeeFloat = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
};
constexpr GUID kSubTypePcm = {
    0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
};

inline bool GuidsEqual(const GUID& a, const GUID& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

inline float FlushDenormal(float x) noexcept {
    return (std::abs(x) < 1.0e-18f) ? 0.0f : x;
}
}  // namespace

float AmbientSoundEngine::PinkNoiseState::NextWhite() noexcept {
    uint32_t x = rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng = x;
    return (static_cast<float>(x & 0x00FFFFFFu) * (1.0f / 8388608.0f)) - 1.0f;
}

float AmbientSoundEngine::PinkNoiseState::NextPink() noexcept {
    // Paul Kellet's 7-pole pinking filter (-3 dB/oct natural organic spectrum)
    const float w = NextWhite();
    b0 = 0.99886f * b0 + w * 0.0555179f;
    b1 = 0.99332f * b1 + w * 0.0750759f;
    b2 = 0.96900f * b2 + w * 0.1538520f;
    b3 = 0.86650f * b3 + w * 0.3104856f;
    b4 = 0.55000f * b4 + w * 0.5329522f;
    b5 = -0.7616f * b5 - w * 0.0168980f;
    const float pink = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f) * 0.11f;
    b6 = w * 0.115926f;
    return pink;
}

void AmbientSoundEngine::SimpleBiquad::SetLowPass(float sr, float cutoffHz, float q) noexcept {
    const float w0 = kTwoPi * std::clamp(cutoffHz, 20.0f, sr * 0.44f) / sr;
    const float cosW = std::cos(w0);
    const float sinW = std::sin(w0);
    const float alpha = sinW / (2.0f * std::max(0.25f, q));
    const float invA0 = 1.0f / (1.0f + alpha);
    b0 = ((1.0f - cosW) * 0.5f) * invA0;
    b1 = (1.0f - cosW) * invA0;
    b2 = b0;
    a1 = (-2.0f * cosW) * invA0;
    a2 = (1.0f - alpha) * invA0;
}

void AmbientSoundEngine::SimpleBiquad::SetHighPass(float sr, float cutoffHz, float q) noexcept {
    const float w0 = kTwoPi * std::clamp(cutoffHz, 20.0f, sr * 0.44f) / sr;
    const float cosW = std::cos(w0);
    const float sinW = std::sin(w0);
    const float alpha = sinW / (2.0f * std::max(0.25f, q));
    const float invA0 = 1.0f / (1.0f + alpha);
    b0 = ((1.0f + cosW) * 0.5f) * invA0;
    b1 = -(1.0f + cosW) * invA0;
    b2 = b0;
    a1 = (-2.0f * cosW) * invA0;
    a2 = (1.0f - alpha) * invA0;
}

void AmbientSoundEngine::SimpleBiquad::SetBandPass(float sr, float centerHz, float q) noexcept {
    const float w0 = kTwoPi * std::clamp(centerHz, 30.0f, sr * 0.44f) / sr;
    const float cosW = std::cos(w0);
    const float sinW = std::sin(w0);
    const float alpha = sinW / (2.0f * std::max(0.35f, q));
    const float invA0 = 1.0f / (1.0f + alpha);
    b0 = alpha * invA0;
    b1 = 0.0f;
    b2 = -alpha * invA0;
    a1 = (-2.0f * cosW) * invA0;
    a2 = (1.0f - alpha) * invA0;
}

float AmbientSoundEngine::SimpleBiquad::Process(float x) noexcept {
    const float y = b0 * x + z1;
    z1 = FlushDenormal(b1 * x - a1 * y + z2);
    z2 = FlushDenormal(b2 * x - a2 * y);
    return y;
}

AmbientSoundEngine::~AmbientSoundEngine() noexcept {
    Shutdown();
}

void AmbientSoundEngine::SetEnabled(bool enabled) noexcept {
    const bool prev = enabled_.exchange(enabled, std::memory_order_acq_rel);
    if (enabled && !prev) {
        stopRequested_.store(false, std::memory_order_release);
        lastThunderSerial_ = thunderSerial_.load(std::memory_order_acquire);
        lastChimeSerial_ = chimeSerial_.load(std::memory_order_acquire);
        if (!wakeEvent_) {
            wakeEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        } else {
            ResetEvent(wakeEvent_);
        }
        if (!threadHandle_) {
            threadHandle_ = CreateThread(nullptr, 0, &AmbientSoundEngine::ThreadEntry, this, 0, nullptr);
            if (!threadHandle_) {
                enabled_.store(false, std::memory_order_release);
            }
        }
    } else if (!enabled && prev) {
        Shutdown();
    }
}

void AmbientSoundEngine::SetParams(
    AmbientSoundMode mode,
    WeatherKind weather,
    float volume,
    float windDirection,
    float gustiness,
    uint32_t particleCount) noexcept {
    mode_.store(static_cast<uint8_t>(mode), std::memory_order_relaxed);
    weather_.store(static_cast<uint8_t>(weather), std::memory_order_relaxed);
    volume_.store(std::clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
    windDirection_.store(std::clamp(windDirection, -1.0f, 1.0f), std::memory_order_relaxed);
    gustiness_.store(std::clamp(gustiness, 0.0f, 1.0f), std::memory_order_relaxed);
    const float normCount = std::clamp((static_cast<float>(particleCount) - 50.0f) / 1450.0f, 0.0f, 1.0f);
    intensity_.store(normCount, std::memory_order_relaxed);
}

void AmbientSoundEngine::SetMixerLevels(float rain, float fire, float wind, float crickets) noexcept {
    mixRainTarget_.store(std::clamp(rain, 0.0f, 1.0f), std::memory_order_relaxed);
    mixFireTarget_.store(std::clamp(fire, 0.0f, 1.0f), std::memory_order_relaxed);
    mixWindTarget_.store(std::clamp(wind, 0.0f, 1.0f), std::memory_order_relaxed);
    mixCricketsTarget_.store(std::clamp(crickets, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AmbientSoundEngine::TriggerThunder() noexcept {
    thunderSerial_.fetch_add(1u, std::memory_order_release);
}

void AmbientSoundEngine::TriggerChime(float volume) noexcept {
    chimeGain_.store(std::clamp(volume, 0.10f, 1.0f), std::memory_order_relaxed);
    if (enabled_.load(std::memory_order_acquire)) {
        chimeSerial_.fetch_add(1u, std::memory_order_release);
        return;
    }
    // Play a standalone 3.2-second zero-asset chime if Ambient Sound is currently off.
    if (chimeThreadHandle_) {
        if (WaitForSingleObject(chimeThreadHandle_, 0) == WAIT_OBJECT_0) {
            CloseHandle(chimeThreadHandle_);
            chimeThreadHandle_ = nullptr;
        } else {
            return;  // Already chiming cleanly
        }
    }
    chimeStopRequested_.store(false, std::memory_order_release);
    chimeThreadHandle_ = CreateThread(nullptr, 0, &AmbientSoundEngine::ChimeThreadEntry, this, 0, nullptr);
}

void AmbientSoundEngine::Shutdown() noexcept {
    enabled_.store(false, std::memory_order_release);
    stopRequested_.store(true, std::memory_order_release);
    chimeStopRequested_.store(true, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
    if (threadHandle_) {
        WaitForSingleObject(threadHandle_, 1200);
        CloseHandle(threadHandle_);
        threadHandle_ = nullptr;
    }
    if (chimeThreadHandle_) {
        WaitForSingleObject(chimeThreadHandle_, 1200);
        CloseHandle(chimeThreadHandle_);
        chimeThreadHandle_ = nullptr;
    }
    if (wakeEvent_) {
        CloseHandle(wakeEvent_);
        wakeEvent_ = nullptr;
    }
}

void AmbientSoundEngine::ResetDspState(uint32_t sampleRate) noexcept {
    configuredSampleRate_ = std::max<uint32_t>(8000u, sampleRate);
    const float sr = static_cast<float>(configuredSampleRate_);

    pinkL_ = PinkNoiseState{};
    pinkL_.rng = 0x51A7BEEFu;
    pinkR_ = PinkNoiseState{};
    pinkR_.rng = 0xA94C21D3u;

    rainLpL_.SetLowPass(sr, 1850.0f, 0.65f);
    rainLpR_.SetLowPass(sr, 1780.0f, 0.65f);
    rainHpL_.SetHighPass(sr, 175.0f, 0.707f);
    rainHpR_.SetHighPass(sr, 175.0f, 0.707f);

    fireLpL_.SetLowPass(sr, 155.0f, 0.72f);
    fireLpR_.SetLowPass(sr, 165.0f, 0.72f);

    windBp1L_.SetBandPass(sr, 310.0f, 2.4f);
    windBp1R_.SetBandPass(sr, 335.0f, 2.4f);
    windBp2L_.SetBandPass(sr, 640.0f, 3.0f);
    windBp2R_.SetBandPass(sr, 600.0f, 3.0f);

    thunderLp_.SetLowPass(sr, 92.0f, 0.85f);

    rainLpL_.Reset(); rainLpR_.Reset();
    rainHpL_.Reset(); rainHpR_.Reset();
    fireLpL_.Reset(); fireLpR_.Reset();
    windBp1L_.Reset(); windBp1R_.Reset();
    windBp2L_.Reset(); windBp2R_.Reset();
    thunderLp_.Reset();

    smoothGain_ = 0.0f;
    dropEnvL_ = dropEnvR_ = 0.0f;
    crackleEnvL_ = crackleEnvR_ = 0.0f;
    crackleToneL_ = crackleToneR_ = 0.0f;
    thunderEnv_ = 0.0f;
    thunderDelaySec_ = 0.0f;
    cricketPhaseL_ = cricketPhaseR_ = 0.0f;
    cricketPulseL_ = cricketPulseR_ = 0.0f;
    cricketCycleL_ = 0.0f;
    cricketCycleR_ = 0.55f;
    chimeEnv1_ = chimeEnv2_ = chimeEnv3_ = 0.0f;
    chimePhase1_ = chimePhase2_ = chimePhase3_ = 0.0f;
    filterUpdateCounter_ = 0;

    ResolveTargetMix(
        static_cast<AmbientSoundMode>(mode_.load(std::memory_order_relaxed)),
        static_cast<WeatherKind>(weather_.load(std::memory_order_relaxed)),
        &mixRain_, &mixFire_, &mixWind_, &mixCrickets_);
}

void AmbientSoundEngine::ResolveTargetMix(
    AmbientSoundMode mode,
    WeatherKind kind,
    float* outRain,
    float* outFire,
    float* outWind,
    float* outCrickets) const noexcept {
    float r = 0.0f, f = 0.0f, w = 0.0f, c = 0.0f;
    switch (mode) {
        case AmbientSoundMode::Rain:      r = 1.0f; break;
        case AmbientSoundMode::Fireplace: f = 1.0f; break;
        case AmbientSoundMode::Wind:      w = 1.0f; break;
        case AmbientSoundMode::Crickets:  c = 1.0f; w = 0.16f; break;
        case AmbientSoundMode::Mixer:
            r = mixRainTarget_.load(std::memory_order_relaxed);
            f = mixFireTarget_.load(std::memory_order_relaxed);
            w = mixWindTarget_.load(std::memory_order_relaxed);
            c = mixCricketsTarget_.load(std::memory_order_relaxed);
            break;
        case AmbientSoundMode::Auto:
        default:
            switch (kind) {
                case WeatherKind::Rain:
                    r = 1.0f;
                    w = 0.22f;
                    break;
                case WeatherKind::Embers:
                    f = 1.0f;
                    break;
                case WeatherKind::Fireflies:
                    c = 0.85f;
                    w = 0.24f;
                    break;
                case WeatherKind::Starfall:
                case WeatherKind::Aurora:
                    w = 0.72f;
                    c = 0.28f;
                    break;
                case WeatherKind::Bokeh:
                    f = 0.55f;
                    w = 0.35f;
                    break;
                case WeatherKind::Snow:
                case WeatherKind::Leaves:
                case WeatherKind::Sakura:
                case WeatherKind::Dandelion:
                default:
                    w = 1.0f;
                    break;
            }
            break;
    }
    *outRain = r;
    *outFire = f;
    *outWind = w;
    *outCrickets = c;
}

void AmbientSoundEngine::SynthesizeInterleaved(
    float* outInterleaved,
    uint32_t frames,
    uint32_t channels,
    uint32_t sampleRate) noexcept {
    if (!outInterleaved || frames == 0 || channels == 0 || sampleRate < 8000u) {
        return;
    }
    if (configuredSampleRate_ != sampleRate) {
        ResetDspState(sampleRate);
    }

    const float sr = static_cast<float>(sampleRate);
    const float invSr = 1.0f / sr;

    const auto mode = static_cast<AmbientSoundMode>(mode_.load(std::memory_order_relaxed));
    const auto weather = static_cast<WeatherKind>(weather_.load(std::memory_order_relaxed));
    const float targetVol = stopRequested_.load(std::memory_order_relaxed)
                                ? 0.0f
                                : std::clamp(volume_.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float windDir = windDirection_.load(std::memory_order_relaxed);
    const float gust = gustiness_.load(std::memory_order_relaxed);
    const float inten = intensity_.load(std::memory_order_relaxed);

    float targetRain = 0.0f, targetFire = 0.0f, targetWind = 0.0f, targetCrickets = 0.0f;
    ResolveTargetMix(mode, weather, &targetRain, &targetFire, &targetWind, &targetCrickets);

    // Detect fresh lightning strike -> queue realistic distant thunder delay (0.18s..0.45s)
    const uint32_t curThunder = thunderSerial_.load(std::memory_order_acquire);
    if (curThunder != lastThunderSerial_) {
        lastThunderSerial_ = curThunder;
        thunderDelaySec_ = 0.22f;
        thunderEnv_ = 1.0f;
    }

    // Detect fresh Pomodoro wind-chime / singing-bowl trigger
    const uint32_t curChime = chimeSerial_.load(std::memory_order_acquire);
    if (curChime != lastChimeSerial_) {
        lastChimeSerial_ = curChime;
        chimeEnv1_ = 1.0f;
        chimeEnv2_ = 0.72f;
        chimeEnv3_ = 0.36f;
        chimePhase1_ = 0.0f;
        chimePhase2_ = 0.0f;
        chimePhase3_ = 0.0f;
    }

    // Per-sample exponential smoothing constants (click-free volume & 0.8s crossfade)
    const float gainCoeff = 1.0f - std::exp(-12.0f * invSr);
    const float mixCoeff = 1.0f - std::exp(-2.4f * invSr);
    const float dropDecay = std::exp(-18.0f * invSr);
    const float crackleDecay = std::exp(-340.0f * invSr);
    const float crackleToneDecay = std::exp(-48.0f * invSr);
    const float thunderDecay = std::exp(-0.72f * invSr);
    const float chimeDecay1 = std::exp(-1.15f * invSr);
    const float chimeDecay2 = std::exp(-1.65f * invSr);
    const float chimeDecay3 = std::exp(-2.45f * invSr);
    const float cGain = chimeGain_.load(std::memory_order_relaxed);

    // Raindrop & crackle Poisson probability per sample (scaled gently by sample rate & density)
    const float dropProb = (14.0f + 22.0f * inten) * invSr;
    const float crackleProb = (5.5f + 5.0f * gust) * invSr;

    // Gentle stereo wind pan bias from windDirection (-1..+1)
    const float windPanL = std::clamp(1.0f - windDir * 0.22f, 0.72f, 1.25f);
    const float windPanR = std::clamp(1.0f + windDir * 0.22f, 0.72f, 1.25f);

    for (uint32_t i = 0; i < frames; ++i) {
        smoothGain_ += (targetVol - smoothGain_) * gainCoeff;
        mixRain_ += (targetRain - mixRain_) * mixCoeff;
        mixFire_ += (targetFire - mixFire_) * mixCoeff;
        mixWind_ += (targetWind - mixWind_) * mixCoeff;
        mixCrickets_ += (targetCrickets - mixCrickets_) * mixCoeff;

        // Advance slow organic LFOs
        lfoPhase1_ += (0.14f + 0.16f * gust) * kTwoPi * invSr;
        lfoPhase2_ += (0.085f + 0.09f * std::abs(windDir)) * kTwoPi * invSr;
        lfoPhase3_ += 0.42f * kTwoPi * invSr;
        if (lfoPhase1_ > kTwoPi) lfoPhase1_ -= kTwoPi;
        if (lfoPhase2_ > kTwoPi) lfoPhase2_ -= kTwoPi;
        if (lfoPhase3_ > kTwoPi) lfoPhase3_ -= kTwoPi;

        // Recompute sweeping wind bandpass cutoffs every 256 samples (~5.3 ms @ 48 kHz -> ultra-low CPU!)
        if ((filterUpdateCounter_++ & 255u) == 0u && mixWind_ > 0.005f) {
            const float swell1 = 0.5f + 0.5f * std::sin(lfoPhase1_);
            const float swell2 = 0.5f + 0.5f * std::sin(lfoPhase2_ + 1.1f);
            const float baseHz = 230.0f + 165.0f * gust + 115.0f * swell1;
            const float highHz = 470.0f + 250.0f * gust + 180.0f * swell2;
            const float qVal = 2.0f + 1.4f * gust;
            windBp1L_.SetBandPass(sr, baseHz, qVal);
            windBp1R_.SetBandPass(sr, baseHz * 1.07f, qVal);
            windBp2L_.SetBandPass(sr, highHz, qVal * 1.2f);
            windBp2R_.SetBandPass(sr, highHz * 0.94f, qVal * 1.2f);
        }

        const float pL = pinkL_.NextPink();
        const float pR = pinkR_.NextPink();

        float sigL = 0.0f;
        float sigR = 0.0f;

        // 1. Cozy Rain on Windowpane + Micro-Droplets + Distant Thunder
        if (mixRain_ > 0.001f || thunderEnv_ > 0.002f) {
            const float rainSwell = 0.84f + 0.16f * std::sin(lfoPhase1_);
            const float rainBedL = rainHpL_.Process(rainLpL_.Process(pL)) * (0.42f + 0.24f * inten) * rainSwell;
            const float rainBedR = rainHpR_.Process(rainLpR_.Process(pR)) * (0.42f + 0.24f * inten) * rainSwell;

            // Poisson soft raindrop micro-splashes
            const float rU = (pinkL_.NextWhite() + 1.0f) * 0.5f;
            if (rU < dropProb && dropEnvL_ < 0.08f) {
                dropEnvL_ = 0.14f + 0.16f * ((pinkR_.NextWhite() + 1.0f) * 0.5f);
                dropFreqL_ = 950.0f + 1450.0f * ((pinkL_.NextWhite() + 1.0f) * 0.5f);
            }
            const float rU2 = (pinkR_.NextWhite() + 1.0f) * 0.5f;
            if (rU2 < dropProb && dropEnvR_ < 0.08f) {
                dropEnvR_ = 0.14f + 0.16f * ((pinkL_.NextWhite() + 1.0f) * 0.5f);
                dropFreqR_ = 950.0f + 1450.0f * ((pinkR_.NextWhite() + 1.0f) * 0.5f);
            }
            dropEnvL_ *= dropDecay;
            dropEnvR_ *= dropDecay;
            dropPhaseL_ += dropFreqL_ * kTwoPi * invSr;
            dropPhaseR_ += dropFreqR_ * kTwoPi * invSr;
            if (dropPhaseL_ > kTwoPi) dropPhaseL_ -= kTwoPi;
            if (dropPhaseR_ > kTwoPi) dropPhaseR_ -= kTwoPi;

            const float dropL = std::sin(dropPhaseL_) * dropEnvL_ * 0.26f;
            const float dropR = std::sin(dropPhaseR_) * dropEnvR_ * 0.26f;

            sigL += (rainBedL + dropL) * mixRain_;
            sigR += (rainBedR + dropR) * mixRain_;

            // Rolling distant thunder rumble synced with lightning
            if (thunderEnv_ > 0.002f) {
                if (thunderDelaySec_ > 0.0f) {
                    thunderDelaySec_ -= invSr;
                } else {
                    thunderPhase_ += 5.5f * kTwoPi * invSr;
                    if (thunderPhase_ > kTwoPi) thunderPhase_ -= kTwoPi;
                    const float rollMod = 0.65f + 0.35f * std::sin(thunderPhase_) * std::sin(thunderPhase_ * 0.37f);
                    const float rumble = thunderLp_.Process((pL + pR) * 1.4f) * thunderEnv_ * rollMod * 1.35f;
                    sigL += rumble;
                    sigR += rumble * 0.96f;
                    thunderEnv_ *= thunderDecay;
                    if (thunderEnv_ < 0.002f) thunderEnv_ = 0.0f;
                }
            }
        }

        // 2. Cozy Cabin Fireplace (Deep Hearth Flame Rumble + Woody Crackle Pops)
        if (mixFire_ > 0.001f) {
            const float flameLfo = 0.72f + 0.28f * std::sin(lfoPhase3_) * std::cos(lfoPhase1_ * 1.7f);
            const float hearthL = fireLpL_.Process(pL) * 0.85f * flameLfo;
            const float hearthR = fireLpR_.Process(pR) * 0.85f * flameLfo;

            const float cU1 = (pinkL_.NextWhite() + 1.0f) * 0.5f;
            if (cU1 < crackleProb && crackleEnvL_ < 0.05f) {
                crackleEnvL_ = 0.32f + 0.55f * ((pinkR_.NextWhite() + 1.0f) * 0.5f);
                crackleToneL_ = crackleEnvL_ * 0.45f;
                crackleFreqL_ = 1200.0f + 2200.0f * ((pinkL_.NextWhite() + 1.0f) * 0.5f);
            }
            const float cU2 = (pinkR_.NextWhite() + 1.0f) * 0.5f;
            if (cU2 < crackleProb && crackleEnvR_ < 0.05f) {
                crackleEnvR_ = 0.32f + 0.55f * ((pinkL_.NextWhite() + 1.0f) * 0.5f);
                crackleToneR_ = crackleEnvR_ * 0.45f;
                crackleFreqR_ = 1200.0f + 2200.0f * ((pinkR_.NextWhite() + 1.0f) * 0.5f);
            }

            crackleEnvL_ *= crackleDecay;
            crackleEnvR_ *= crackleDecay;
            crackleToneL_ *= crackleToneDecay;
            crackleToneR_ *= crackleToneDecay;
            cracklePhaseL_ += crackleFreqL_ * kTwoPi * invSr;
            cracklePhaseR_ += crackleFreqR_ * kTwoPi * invSr;
            if (cracklePhaseL_ > kTwoPi) cracklePhaseL_ -= kTwoPi;
            if (cracklePhaseR_ > kTwoPi) cracklePhaseR_ -= kTwoPi;

            const float snapL = pinkL_.NextWhite() * crackleEnvL_ * 0.42f + std::sin(cracklePhaseL_) * crackleToneL_ * 0.16f;
            const float snapR = pinkR_.NextWhite() * crackleEnvR_ * 0.42f + std::sin(cracklePhaseR_) * crackleToneR_ * 0.16f;

            sigL += (hearthL + snapL + snapR * 0.22f) * mixFire_;
            sigR += (hearthR + snapR + snapL * 0.22f) * mixFire_;
        }

        // 3. Nordic Breeze & Swirling Gusts (Dual Slowly-Modulated Bandpass Whispers)
        if (mixWind_ > 0.001f) {
            const float swell = 0.52f + 0.48f * (0.5f + 0.5f * std::sin(lfoPhase1_));
            const float windPower = (0.34f + 0.52f * gust + 0.18f * std::abs(windDir)) * swell;
            const float wL = (windBp1L_.Process(pL) * 0.95f + windBp2L_.Process(pL) * 0.45f) * windPower * windPanL;
            const float wR = (windBp1R_.Process(pR) * 0.95f + windBp2R_.Process(pR) * 0.45f) * windPower * windPanR;
            sigL += wL * mixWind_;
            sigR += wR * mixWind_;
        }

        // 4. Warm Summer Night Crickets (Dual detuned stereo harmonic chirp clusters)
        if (mixCrickets_ > 0.001f) {
            cricketCycleL_ += 0.62f * invSr;
            cricketCycleR_ += 0.51f * invSr;
            if (cricketCycleL_ >= 1.0f) cricketCycleL_ -= 1.0f;
            if (cricketCycleR_ >= 1.0f) cricketCycleR_ -= 1.0f;

            cricketPhaseL_ += 4180.0f * kTwoPi * invSr;
            cricketPhaseR_ += 4460.0f * kTwoPi * invSr;
            if (cricketPhaseL_ > kTwoPi) cricketPhaseL_ -= kTwoPi;
            if (cricketPhaseR_ > kTwoPi) cricketPhaseR_ -= kTwoPi;

            cricketPulseL_ += 23.0f * kTwoPi * invSr;
            cricketPulseR_ += 25.5f * kTwoPi * invSr;
            if (cricketPulseL_ > kTwoPi) cricketPulseL_ -= kTwoPi;
            if (cricketPulseR_ > kTwoPi) cricketPulseR_ -= kTwoPi;

            // Smooth raised-cosine chirp envelope (~0.32s active burst inside ~1.6s organic rhythm)
            float gateL = 0.0f;
            if (cricketCycleL_ < 0.28f) {
                const float u = cricketCycleL_ / 0.28f;
                gateL = std::sin(u * 3.14159265f);
            }
            float gateR = 0.0f;
            if (cricketCycleR_ < 0.26f) {
                const float u = cricketCycleR_ / 0.26f;
                gateR = std::sin(u * 3.14159265f);
            }
            const float pulseL = std::max(0.0f, std::sin(cricketPulseL_));
            const float pulseR = std::max(0.0f, std::sin(cricketPulseR_));

            const float cL = std::sin(cricketPhaseL_) * gateL * pulseL * pulseL * 0.13f;
            const float cR = std::sin(cricketPhaseR_) * gateR * pulseR * pulseR * 0.11f;
            sigL += (cL + cR * 0.24f) * mixCrickets_;
            sigR += (cR + cL * 0.24f) * mixCrickets_;
        }

        // Warm master gain curve (perceptual quadratic volume + soft tanh safety limiter)
        const float master = (smoothGain_ * smoothGain_) * 0.52f;
        float finalL = sigL * master;
        float finalR = sigR * master;

        // 5. Gentle Tibetan Singing-Bowl / Wind-Chime completion chord (independent of ambient master)
        if (chimeEnv1_ > 0.0008f) {
            chimePhase1_ += 528.0f * kTwoPi * invSr;    // Warm C5/528Hz fundamental
            chimePhase2_ += 792.0f * kTwoPi * invSr;    // Pure fifth harmonic
            chimePhase3_ += 1056.0f * kTwoPi * invSr;   // Soft upper shimmer
            if (chimePhase1_ > kTwoPi) chimePhase1_ -= kTwoPi;
            if (chimePhase2_ > kTwoPi) chimePhase2_ -= kTwoPi;
            if (chimePhase3_ > kTwoPi) chimePhase3_ -= kTwoPi;

            const float bell = (std::sin(chimePhase1_) * chimeEnv1_ * 0.55f +
                                std::sin(chimePhase2_) * chimeEnv2_ * 0.28f +
                                std::sin(chimePhase3_) * chimeEnv3_ * 0.14f) * (cGain * 0.42f);
            finalL += bell;
            finalR += bell * 0.96f;
            chimeEnv1_ *= chimeDecay1;
            chimeEnv2_ *= chimeDecay2;
            chimeEnv3_ *= chimeDecay3;
            if (chimeEnv1_ < 0.0008f) chimeEnv1_ = chimeEnv2_ = chimeEnv3_ = 0.0f;
        }

        const float outL = std::tanh(finalL);
        const float outR = std::tanh(finalR);

        float* dst = outInterleaved + static_cast<size_t>(i) * channels;
        if (channels == 1u) {
            dst[0] = 0.5f * (outL + outR);
        } else {
            dst[0] = outL;
            dst[1] = outR;
            for (uint32_t c = 2u; c < channels; ++c) {
                dst[c] = 0.0f;
            }
        }
    }
}

DWORD WINAPI AmbientSoundEngine::ThreadEntry(LPVOID param) noexcept {
    if (auto* self = static_cast<AmbientSoundEngine*>(param)) {
        self->RenderLoop();
    }
    return 0;
}

void AmbientSoundEngine::RenderLoop() noexcept {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInited = SUCCEEDED(comHr);

    while (!stopRequested_.load(std::memory_order_acquire)) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(
                kClsidMMDeviceEnumerator,
                nullptr,
                CLSCTX_ALL,
                kIidIMMDeviceEnumerator,
                reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf())))) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        ComPtr<IMMDevice> device;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.ReleaseAndGetAddressOf())) || !device) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        wchar_t activeDeviceId[192]{};
        {
            LPWSTR rawId = nullptr;
            if (SUCCEEDED(device->GetId(&rawId)) && rawId) {
                wcsncpy_s(activeDeviceId, rawId, _TRUNCATE);
                CoTaskMemFree(rawId);
            }
        }

        ComPtr<IAudioClient> client;
        if (FAILED(device->Activate(
                kIidIAudioClient,
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(client.ReleaseAndGetAddressOf()))) || !client) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        WAVEFORMATEX* mixFmt = nullptr;
        if (FAILED(client->GetMixFormat(&mixFmt)) || !mixFmt) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        const uint32_t sampleRate = mixFmt->nSamplesPerSec;
        const uint32_t channels = mixFmt->nChannels;
        const uint16_t bitsPerSample = mixFmt->wBitsPerSample;

        bool isFloat = false;
        bool isPcm16 = false;
        if (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && bitsPerSample == 32) {
            isFloat = true;
        } else if (mixFmt->wFormatTag == WAVE_FORMAT_PCM && bitsPerSample == 16) {
            isPcm16 = true;
        } else if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFmt->cbSize >= 22) {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFmt);
            if (GuidsEqual(ext->SubFormat, kSubTypeIeeeFloat) && bitsPerSample == 32) {
                isFloat = true;
            } else if (GuidsEqual(ext->SubFormat, kSubTypePcm) && bitsPerSample == 16) {
                isPcm16 = true;
            }
        }

        // 100 ms shared-mode ring buffer (1000000 100ns units) guarantees glitch-free audio at minimal CPU.
        constexpr REFERENCE_TIME kBufferDuration = 1000000;
        const bool validLayout = (channels >= 1u && sampleRate >= 8000u) && (isFloat || isPcm16);
        const HRESULT initHr = validLayout
                                   ? client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, kBufferDuration, 0, mixFmt, nullptr)
                                   : E_FAIL;
        CoTaskMemFree(mixFmt);
        if (FAILED(initHr)) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        UINT32 bufferFrames = 0;
        ComPtr<IAudioRenderClient> renderClient;
        if (FAILED(client->GetBufferSize(&bufferFrames)) || bufferFrames == 0 ||
            FAILED(client->GetService(kIidIAudioRenderClient, reinterpret_cast<void**>(renderClient.ReleaseAndGetAddressOf())))) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        ResetDspState(sampleRate);

        // Pre-fill buffer with initial silence/fade-in before Start()
        BYTE* initData = nullptr;
        if (SUCCEEDED(renderClient->GetBuffer(bufferFrames, &initData)) && initData) {
            std::memset(initData, 0, static_cast<size_t>(bufferFrames) * channels * (isFloat ? sizeof(float) : sizeof(int16_t)));
            renderClient->ReleaseBuffer(bufferFrames, 0);
        }

        if (FAILED(client->Start())) {
            WaitForSingleObject(wakeEvent_, 750);
            continue;
        }

        // Reusable stack/heap-free scratch buffer for PCM16 conversion if needed
        constexpr uint32_t kMaxChunk = 2048u;
        float floatScratch[kMaxChunk * 8u]{};

        bool deviceLost = false;
        uint32_t devicePollCounter = 0;
        while (!stopRequested_.load(std::memory_order_acquire) && !deviceLost) {
            UINT32 padding = 0;
            const HRESULT padHr = client->GetCurrentPadding(&padding);
            if (FAILED(padHr)) {
                deviceLost = true;
                break;
            }

            const UINT32 avail = (bufferFrames > padding) ? (bufferFrames - padding) : 0u;
            if (avail > 0u) {
                const UINT32 toWrite = std::min<UINT32>(avail, kMaxChunk);
                BYTE* data = nullptr;
                const HRESULT bufHr = renderClient->GetBuffer(toWrite, &data);
                if (FAILED(bufHr) || !data) {
                    deviceLost = true;
                    break;
                }

                if (isFloat) {
                    SynthesizeInterleaved(reinterpret_cast<float*>(data), toWrite, channels, sampleRate);
                } else {
                    const uint32_t safeCh = std::min<uint32_t>(channels, 8u);
                    SynthesizeInterleaved(floatScratch, toWrite, safeCh, sampleRate);
                    auto* dst16 = reinterpret_cast<int16_t*>(data);
                    for (uint32_t f = 0; f < toWrite; ++f) {
                        for (uint32_t c = 0; c < channels; ++c) {
                            const float s = (c < safeCh) ? floatScratch[f * safeCh + c] : 0.0f;
                            dst16[f * channels + c] = static_cast<int16_t>(std::clamp(s, -1.0f, 1.0f) * 32767.0f);
                        }
                    }
                }

                if (FAILED(renderClient->ReleaseBuffer(toWrite, 0))) {
                    deviceLost = true;
                    break;
                }
            }

            WaitForSingleObject(wakeEvent_, 20);
            // Check every ~2s if Windows default playback device changed (e.g. Headphones <-> Speakers).
            if (++devicePollCounter >= 100u && !stopRequested_.load(std::memory_order_acquire)) {
                devicePollCounter = 0;
                ComPtr<IMMDevice> curDefault;
                if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, curDefault.ReleaseAndGetAddressOf())) && curDefault) {
                    LPWSTR curId = nullptr;
                    if (SUCCEEDED(curDefault->GetId(&curId)) && curId) {
                        const bool switched = (activeDeviceId[0] != L'\0' && std::wcscmp(activeDeviceId, curId) != 0);
                        CoTaskMemFree(curId);
                        if (switched) {
                            deviceLost = true;
                        }
                    }
                }
            }
        }

        client->Stop();
    }

    if (comInited) {
        CoUninitialize();
    }
}

DWORD WINAPI AmbientSoundEngine::ChimeThreadEntry(LPVOID param) noexcept {
    if (auto* self = static_cast<AmbientSoundEngine*>(param)) {
        self->PlayStandaloneChimeLoop();
    }
    return 0;
}

void AmbientSoundEngine::PlayStandaloneChimeLoop() noexcept {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInited = SUCCEEDED(comHr);

    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioRenderClient> renderClient;
    if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL, kIidIMMDeviceEnumerator,
                                   reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf()))) &&
        SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.ReleaseAndGetAddressOf())) && device &&
        SUCCEEDED(device->Activate(kIidIAudioClient, CLSCTX_ALL, nullptr,
                                   reinterpret_cast<void**>(client.ReleaseAndGetAddressOf()))) && client) {
        WAVEFORMATEX* mixFmt = nullptr;
        if (SUCCEEDED(client->GetMixFormat(&mixFmt)) && mixFmt) {
            const uint32_t sampleRate = mixFmt->nSamplesPerSec;
            const uint32_t channels = mixFmt->nChannels;
            const uint16_t bits = mixFmt->wBitsPerSample;
            bool isFloat = (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && bits == 32);
            bool isPcm16 = (mixFmt->wFormatTag == WAVE_FORMAT_PCM && bits == 16);
            if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFmt->cbSize >= 22) {
                const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFmt);
                if (GuidsEqual(ext->SubFormat, kSubTypeIeeeFloat) && bits == 32) isFloat = true;
                else if (GuidsEqual(ext->SubFormat, kSubTypePcm) && bits == 16) isPcm16 = true;
            }
            const bool valid = (channels >= 1u && sampleRate >= 8000u) && (isFloat || isPcm16);
            const HRESULT initHr = valid ? client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, mixFmt, nullptr) : E_FAIL;
            CoTaskMemFree(mixFmt);

            UINT32 bufferFrames = 0;
            if (SUCCEEDED(initHr) &&
                SUCCEEDED(client->GetBufferSize(&bufferFrames)) && bufferFrames > 0 &&
                SUCCEEDED(client->GetService(kIidIAudioRenderClient, reinterpret_cast<void**>(renderClient.ReleaseAndGetAddressOf()))) &&
                SUCCEEDED(client->Start())) {
                const float invSr = 1.0f / static_cast<float>(sampleRate);
                const float gain = chimeGain_.load(std::memory_order_relaxed) * 0.42f;
                const float d1 = std::exp(-1.15f * invSr);
                const float d2 = std::exp(-1.65f * invSr);
                const float d3 = std::exp(-2.45f * invSr);
                float e1 = 1.0f, e2 = 0.72f, e3 = 0.36f;
                float p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
                uint32_t totalSent = 0;
                const uint32_t targetFrames = sampleRate * 3u;

                while (totalSent < targetFrames && !chimeStopRequested_.load(std::memory_order_acquire)) {
                    UINT32 padding = 0;
                    if (FAILED(client->GetCurrentPadding(&padding))) break;
                    const UINT32 avail = (bufferFrames > padding) ? (bufferFrames - padding) : 0u;
                    if (avail > 0u) {
                        const UINT32 toWrite = std::min<UINT32>(avail, targetFrames - totalSent);
                        BYTE* data = nullptr;
                        if (FAILED(renderClient->GetBuffer(toWrite, &data)) || !data) break;
                        for (uint32_t f = 0; f < toWrite; ++f) {
                            p1 += 528.0f * kTwoPi * invSr;
                            p2 += 792.0f * kTwoPi * invSr;
                            p3 += 1056.0f * kTwoPi * invSr;
                            if (p1 > kTwoPi) p1 -= kTwoPi;
                            if (p2 > kTwoPi) p2 -= kTwoPi;
                            if (p3 > kTwoPi) p3 -= kTwoPi;
                            // Gentle 12ms fade-in prevents click on onset
                            const float attack = std::min(1.0f, static_cast<float>(totalSent + f) / (static_cast<float>(sampleRate) * 0.012f));
                            const float s = std::tanh(attack * gain * (std::sin(p1) * e1 * 0.55f + std::sin(p2) * e2 * 0.28f + std::sin(p3) * e3 * 0.14f));
                            e1 *= d1; e2 *= d2; e3 *= d3;
                            if (isFloat) {
                                auto* dst = reinterpret_cast<float*>(data) + static_cast<size_t>(f) * channels;
                                for (uint32_t c = 0; c < channels; ++c) dst[c] = (c < 2u) ? s : 0.0f;
                            } else {
                                auto* dst = reinterpret_cast<int16_t*>(data) + static_cast<size_t>(f) * channels;
                                const int16_t sv = static_cast<int16_t>(std::clamp(s, -1.0f, 1.0f) * 32767.0f);
                                for (uint32_t c = 0; c < channels; ++c) dst[c] = (c < 2u) ? sv : 0;
                            }
                        }
                        renderClient->ReleaseBuffer(toWrite, 0);
                        totalSent += toWrite;
                    }
                    // Allow the hardware ring buffer tail (~95 ms) to drain smoothly instead of clipping the chime decay.
                    for (int w = 0; w < 5 && !chimeStopRequested_.load(std::memory_order_acquire); ++w) {
                        Sleep(20);
                    }
                }
                client->Stop();
            }
        }
    }

    if (comInited) {
        CoUninitialize();
    }
}

}  // namespace rime
