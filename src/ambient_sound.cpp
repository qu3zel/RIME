#include "ambient_sound.h"

#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <vector>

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
constexpr GUID kIidIAudioSessionManager2 = {
    0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}
};
constexpr GUID kIidIAudioSessionControl2 = {
    0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}
};
constexpr GUID kIidIAudioMeterInformation = {
    0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}
};

// C-style COM vtable for Windows IAudioMeterInformation (slot 3 = GetPeakValue).
// Using IUnknown + explicit vtable dispatch works identically on MinGW/Clang/MSVC
// and is immune to GCC -O3 anonymous-namespace C++ devirtualization.
struct RimeAudioMeterVtbl {
    HRESULT (STDMETHODCALLTYPE* QueryInterface)(void*, REFIID, void**);
    ULONG   (STDMETHODCALLTYPE* AddRef)(void*);
    ULONG   (STDMETHODCALLTYPE* Release)(void*);
    HRESULT (STDMETHODCALLTYPE* GetPeakValue)(void*, float*);
};

bool QueryExternalAudioPlaying(IAudioSessionManager2* mgr, DWORD ownPid) noexcept {
    if (!mgr) return false;
    ComPtr<IAudioSessionEnumerator> enumer;
    if (FAILED(mgr->GetSessionEnumerator(enumer.ReleaseAndGetAddressOf())) || !enumer) {
        return false;
    }
    int count = 0;
    if (FAILED(enumer->GetCount(&count)) || count <= 0) {
        return false;
    }
    const int safeCount = std::min(count, 64);
    for (int i = 0; i < safeCount; ++i) {
        ComPtr<IAudioSessionControl> ctrl;
        if (FAILED(enumer->GetSession(i, ctrl.ReleaseAndGetAddressOf())) || !ctrl) {
            continue;
        }
        AudioSessionState st = AudioSessionStateInactive;
        if (FAILED(ctrl->GetState(&st)) || st != AudioSessionStateActive) {
            continue;
        }
        ComPtr<IAudioSessionControl2> ctrl2;
        if (SUCCEEDED(ctrl->QueryInterface(kIidIAudioSessionControl2, reinterpret_cast<void**>(ctrl2.ReleaseAndGetAddressOf()))) && ctrl2) {
            // Skip Windows system alert chimes and strictly ignore Rime's own process ID!
            if (ctrl2->IsSystemSoundsSession() == S_OK) {
                continue;
            }
            DWORD pid = 0;
            if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && (pid == 0u || pid == ownPid)) {
                continue;
            }
        }
        ComPtr<IUnknown> meterObj;
        if (SUCCEEDED(ctrl->QueryInterface(kIidIAudioMeterInformation, reinterpret_cast<void**>(meterObj.ReleaseAndGetAddressOf()))) && meterObj) {
            const RimeAudioMeterVtbl* vtbl = nullptr;
            std::memcpy(&vtbl, meterObj.Get(), sizeof(vtbl));
            if (vtbl && vtbl->GetPeakValue) {
                float peak = 0.0f;
                if (SUCCEEDED(vtbl->GetPeakValue(meterObj.Get(), &peak)) && peak > 0.008f) {
                    return true;
                }
            }
        }
    }
    return false;
}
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

inline float SafeClamp(float v, float lo, float hi, float fallback) noexcept {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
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
        // Ensure any brief standalone SFX thread exits cleanly before starting the continuous render thread.
        if (chimeThreadHandle_) {
            chimeStopRequested_.store(true, std::memory_order_release);
            WaitForSingleObject(chimeThreadHandle_, 2500);
            CloseHandle(chimeThreadHandle_);
            chimeThreadHandle_ = nullptr;
        }
        stopRequested_.store(false, std::memory_order_release);
        lastThunderSerial_ = thunderSerial_.load(std::memory_order_acquire);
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
    uint32_t particleCount,
    bool blizzardStorm) noexcept {
    mode_.store(static_cast<uint8_t>(mode), std::memory_order_relaxed);
    weather_.store(static_cast<uint8_t>(weather), std::memory_order_relaxed);
    volume_.store(SafeClamp(volume, 0.0f, 1.0f, 0.35f), std::memory_order_relaxed);
    windDirection_.store(SafeClamp(windDirection, -1.0f, 1.0f, 0.0f), std::memory_order_relaxed);
    gustiness_.store(SafeClamp(gustiness, 0.0f, 1.0f, 0.30f), std::memory_order_relaxed);
    const float normCount = std::clamp((static_cast<float>(particleCount) - 50.0f) / 1450.0f, 0.0f, 1.0f);
    intensity_.store(normCount, std::memory_order_relaxed);
    blizzardStorm_.store(blizzardStorm, std::memory_order_relaxed);
}

void AmbientSoundEngine::SetMixerLevels(
    float rain,
    float fire,
    float wind,
    float crickets,
    float ocean,
    float focus) noexcept {
    mixRainTarget_.store(SafeClamp(rain, 0.0f, 1.0f, 0.70f), std::memory_order_relaxed);
    mixFireTarget_.store(SafeClamp(fire, 0.0f, 1.0f, 0.40f), std::memory_order_relaxed);
    mixWindTarget_.store(SafeClamp(wind, 0.0f, 1.0f, 0.25f), std::memory_order_relaxed);
    mixCricketsTarget_.store(SafeClamp(crickets, 0.0f, 1.0f, 0.0f), std::memory_order_relaxed);
    mixOceanTarget_.store(SafeClamp(ocean, 0.0f, 1.0f, 0.0f), std::memory_order_relaxed);
    mixFocusTarget_.store(SafeClamp(focus, 0.0f, 1.0f, 0.0f), std::memory_order_relaxed);
}

void AmbientSoundEngine::SetDuckMode(AmbientDuckMode mode) noexcept {
    duckMode_.store(static_cast<uint8_t>(mode), std::memory_order_relaxed);
    if (mode == AmbientDuckMode::Keep) {
        externalAudioActive_.store(false, std::memory_order_release);
    }
}

void AmbientSoundEngine::TriggerThunder() noexcept {
    thunderSerial_.fetch_add(1u, std::memory_order_release);
}

void AmbientSoundEngine::EnsureStandaloneSfxThread() noexcept {
    if (chimeThreadHandle_) {
        if (WaitForSingleObject(chimeThreadHandle_, 0) == WAIT_OBJECT_0) {
            CloseHandle(chimeThreadHandle_);
            chimeThreadHandle_ = nullptr;
        } else if (standaloneLoopActive_.load(std::memory_order_acquire)) {
            return;  // Standalone SFX worker is actively draining queue!
        } else {
            // Worker already exited main loop and is finishing drain/teardown -> join cleanly before respawning.
            chimeStopRequested_.store(true, std::memory_order_release);
            WaitForSingleObject(chimeThreadHandle_, 600);
            CloseHandle(chimeThreadHandle_);
            chimeThreadHandle_ = nullptr;
        }
    }
    chimeStopRequested_.store(false, std::memory_order_release);
    standaloneLoopActive_.store(true, std::memory_order_release);
    chimeThreadHandle_ = CreateThread(nullptr, 0, &AmbientSoundEngine::ChimeThreadEntry, this, 0, nullptr);
    if (!chimeThreadHandle_) {
        standaloneLoopActive_.store(false, std::memory_order_release);
    }
}

bool AmbientSoundEngine::PopSfxQueued(SfxQueuedCmd* outCmd) noexcept {
    if (!outCmd) return false;
    AcquireSRWLockExclusive(&sfxLock_);
    if (sfxCount_ == 0) {
        ReleaseSRWLockExclusive(&sfxLock_);
        return false;
    }
    *outCmd = sfxQueue_[sfxHead_];
    sfxHead_ = (sfxHead_ + 1u) % kSfxQueueCap;
    --sfxCount_;
    ReleaseSRWLockExclusive(&sfxLock_);
    return true;
}

void AmbientSoundEngine::TriggerChime(float volume) noexcept {
    chimeGain_.store(SafeClamp(volume, 0.10f, 1.0f, 0.45f), std::memory_order_relaxed);
    chimeSerial_.fetch_add(1u, std::memory_order_release);
    if (!enabled_.load(std::memory_order_acquire)) {
        EnsureStandaloneSfxThread();
    }
}

void AmbientSoundEngine::PlaySfx(SfxEvent ev, float volume) noexcept {
    const uint8_t idx = static_cast<uint8_t>(ev);
    if (ev == SfxEvent::None || idx >= lastSfxTickMs_.size()) {
        return;
    }
    const uint64_t nowMs = GetTickCount64();
    const uint64_t minGapMs = (ev == SfxEvent::IcicleSnap) ? 38ULL : 55ULL;

    AcquireSRWLockExclusive(&sfxLock_);
    if (nowMs - lastSfxTickMs_[idx] < minGapMs) {
        ReleaseSRWLockExclusive(&sfxLock_);
        return;
    }
    lastSfxTickMs_[idx] = nowMs;
    if (sfxCount_ == kSfxQueueCap) {
        sfxHead_ = (sfxHead_ + 1u) % kSfxQueueCap;
        --sfxCount_;
    }
    const size_t tail = (sfxHead_ + sfxCount_) % kSfxQueueCap;
    sfxQueue_[tail] = {ev, SafeClamp(volume, 0.05f, 1.0f, 0.35f)};
    ++sfxCount_;
    ReleaseSRWLockExclusive(&sfxLock_);

    if (!enabled_.load(std::memory_order_acquire)) {
        EnsureStandaloneSfxThread();
    }
}

void AmbientSoundEngine::Shutdown() noexcept {
    enabled_.store(false, std::memory_order_release);
    stopRequested_.store(true, std::memory_order_release);
    chimeStopRequested_.store(true, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
    if (threadHandle_) {
        WaitForSingleObject(threadHandle_, 3000);
        CloseHandle(threadHandle_);
        threadHandle_ = nullptr;
    }
    if (chimeThreadHandle_) {
        WaitForSingleObject(chimeThreadHandle_, 3000);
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

    rainLpL_.SetLowPass(sr, 3600.0f, 0.62f);
    rainLpR_.SetLowPass(sr, 3400.0f, 0.62f);
    rainHpL_.SetHighPass(sr, 190.0f, 0.707f);
    rainHpR_.SetHighPass(sr, 205.0f, 0.707f);
    dropBpL_.SetBandPass(sr, 2750.0f, 0.95f);
    dropBpR_.SetBandPass(sr, 3150.0f, 0.95f);

    fireLpL_.SetLowPass(sr, 135.0f, 0.72f);
    fireLpR_.SetLowPass(sr, 145.0f, 0.72f);
    fireFlameBpL_.SetBandPass(sr, 320.0f, 0.85f);
    fireFlameBpR_.SetBandPass(sr, 365.0f, 0.85f);
    crackleHpL_.SetHighPass(sr, 2150.0f, 0.75f);
    crackleHpR_.SetHighPass(sr, 2450.0f, 0.75f);
    woodPopBpL_.SetBandPass(sr, 680.0f, 1.10f);
    woodPopBpR_.SetBandPass(sr, 760.0f, 1.10f);

    windBp1L_.SetBandPass(sr, 310.0f, 2.4f);
    windBp1R_.SetBandPass(sr, 335.0f, 2.4f);
    windBp2L_.SetBandPass(sr, 640.0f, 3.0f);
    windBp2R_.SetBandPass(sr, 600.0f, 3.0f);
    windHowlL_.SetBandPass(sr, 520.0f, 3.6f);
    windHowlR_.SetBandPass(sr, 555.0f, 3.6f);
    snowHissL_.SetHighPass(sr, 2650.0f, 0.707f);
    snowHissR_.SetHighPass(sr, 2800.0f, 0.707f);

    thunderLp_.SetLowPass(sr, 92.0f, 0.85f);

    rainLpL_.Reset(); rainLpR_.Reset();
    rainHpL_.Reset(); rainHpR_.Reset();
    dropBpL_.Reset(); dropBpR_.Reset();
    fireLpL_.Reset(); fireLpR_.Reset();
    fireFlameBpL_.Reset(); fireFlameBpR_.Reset();
    crackleHpL_.Reset(); crackleHpR_.Reset();
    woodPopBpL_.Reset(); woodPopBpR_.Reset();
    windBp1L_.Reset(); windBp1R_.Reset();
    windBp2L_.Reset(); windBp2R_.Reset();
    windHowlL_.Reset(); windHowlR_.Reset();
    snowHissL_.Reset(); snowHissR_.Reset();
    thunderLp_.Reset();
    mainSfxBank_.Reset();

    smoothGain_ = 0.0f;
    smoothDuck_ = 1.0f;
    dropEnvL_ = dropEnvR_ = 0.0f;
    dropThudL_ = dropThudR_ = 0.0f;
    crackleEnvL_ = crackleEnvR_ = 0.0f;
    woodPopEnvL_ = woodPopEnvR_ = 0.0f;
    flameTurbL_ = flameTurbR_ = 0.85f;
    thunderEnv_ = 0.0f;
    thunderDelaySec_ = 0.0f;
    cricketPhaseL_ = cricketPhaseR_ = 0.0f;
    cricketPulseL_ = cricketPulseR_ = 0.0f;
    cricketCycleL_ = 0.0f;
    cricketCycleR_ = 0.55f;
    oceanLpL_.Reset(); oceanLpR_.Reset();
    oceanLpL_.SetLowPass(static_cast<float>(sampleRate), 240.0f, 0.707f);
    oceanLpR_.SetLowPass(static_cast<float>(sampleRate), 255.0f, 0.707f);
    oceanFoamBpL_.Reset(); oceanFoamBpR_.Reset();
    oceanFoamBpL_.SetBandPass(static_cast<float>(sampleRate), 1320.0f, 0.85f);
    oceanFoamBpR_.SetBandPass(static_cast<float>(sampleRate), 1460.0f, 0.85f);
    focusLpL_.Reset(); focusLpR_.Reset();
    focusLpL_.SetLowPass(static_cast<float>(sampleRate), 620.0f, 0.65f);
    focusLpR_.SetLowPass(static_cast<float>(sampleRate), 640.0f, 0.65f);
    focusHpL_.Reset(); focusHpR_.Reset();
    focusHpL_.SetHighPass(static_cast<float>(sampleRate), 42.0f, 0.707f);
    focusHpR_.SetHighPass(static_cast<float>(sampleRate), 42.0f, 0.707f);
    oceanWavePhaseL_ = 0.0f;
    oceanWavePhaseR_ = 1.35f;
    focusBrownL_ = focusBrownR_ = 0.0f;
    chimeEnv1_ = chimeEnv2_ = chimeEnv3_ = 0.0f;
    chimePhase1_ = chimePhase2_ = chimePhase3_ = 0.0f;
    chimeAge_ = 0.0f;
    filterUpdateCounter_ = 0;

    ResolveTargetMix(
        static_cast<AmbientSoundMode>(mode_.load(std::memory_order_relaxed)),
        static_cast<WeatherKind>(weather_.load(std::memory_order_relaxed)),
        &mixRain_, &mixFire_, &mixWind_, &mixCrickets_, &mixOcean_, &mixFocus_);
}

void AmbientSoundEngine::ResolveTargetMix(
    AmbientSoundMode mode,
    WeatherKind kind,
    float* outRain,
    float* outFire,
    float* outWind,
    float* outCrickets,
    float* outOcean,
    float* outFocus) const noexcept {
    float r = 0.0f, f = 0.0f, w = 0.0f, c = 0.0f, o = 0.0f, fn = 0.0f;
    switch (mode) {
        case AmbientSoundMode::Rain:       r = 1.0f; break;
        case AmbientSoundMode::Fireplace:  f = 1.0f; break;
        case AmbientSoundMode::Wind:       w = 1.0f; break;
        case AmbientSoundMode::Crickets:   c = 1.0f; w = 0.16f; break;
        case AmbientSoundMode::Ocean:      o = 1.0f; w = 0.14f; break;
        case AmbientSoundMode::FocusNoise: fn = 1.0f; break;
        case AmbientSoundMode::Mixer:
            r = mixRainTarget_.load(std::memory_order_relaxed);
            f = mixFireTarget_.load(std::memory_order_relaxed);
            w = mixWindTarget_.load(std::memory_order_relaxed);
            c = mixCricketsTarget_.load(std::memory_order_relaxed);
            o = mixOceanTarget_.load(std::memory_order_relaxed);
            fn = mixFocusTarget_.load(std::memory_order_relaxed);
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
    *outOcean = o;
    *outFocus = fn;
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
    float targetOcean = 0.0f, targetFocus = 0.0f;
    ResolveTargetMix(mode, weather, &targetRain, &targetFire, &targetWind, &targetCrickets, &targetOcean, &targetFocus);

    // Detect fresh lightning strike -> queue realistic distant thunder delay (0.18s..0.45s)
    const uint32_t curThunder = thunderSerial_.load(std::memory_order_acquire);
    if (curThunder != lastThunderSerial_) {
        lastThunderSerial_ = curThunder;
        thunderDelaySec_ = 0.22f;
        thunderEnv_ = 1.0f;
    }

    // Detect fresh Pomodoro wind-chime / singing-bowl trigger
    const uint32_t curChime = chimeSerial_.load(std::memory_order_acquire);
    if (curChime != lastChimeSerial_.load(std::memory_order_acquire)) {
        lastChimeSerial_.store(curChime, std::memory_order_release);
        chimeEnv1_ = 1.0f;
        chimeEnv2_ = 0.72f;
        chimeEnv3_ = 0.36f;
        chimePhase1_ = 0.0f;
        chimePhase2_ = 0.0f;
        chimePhase3_ = 0.0f;
        chimeAge_ = 0.0f;
    }

    // Drain any queued interactive / easter-egg SFX events directly into our polyphonic voice bank
    SfxQueuedCmd sfxCmd{};
    while (PopSfxQueued(&sfxCmd)) {
        mainSfxBank_.Spawn(sfxCmd.kind, sfxCmd.gain);
    }
    const bool isBlizzard = blizzardStorm_.load(std::memory_order_relaxed) ||
                            (weather == WeatherKind::Snow && (gust >= 0.68f || inten >= 0.74f));

    // Per-sample exponential smoothing constants (click-free volume & pure noise micro-transients)
    const float gainCoeff = 1.0f - std::exp(-12.0f * invSr);
    const float duckDownCoeff = 1.0f - std::exp(-5.5f * invSr);  // ~250 ms polite duck down
    const float duckUpCoeff   = 1.0f - std::exp(-1.5f * invSr);  // ~1.0 s silky fade back up
    const auto duckMode = static_cast<AmbientDuckMode>(duckMode_.load(std::memory_order_relaxed));
    const bool extAudio = externalAudioActive_.load(std::memory_order_acquire);
    const float targetDuck = (!extAudio || duckMode == AmbientDuckMode::Keep)
                                 ? 1.0f
                                 : ((duckMode == AmbientDuckMode::Mute) ? 0.0f : 0.22f);
    const float mixCoeff = 1.0f - std::exp(-1.8f * invSr);  // ~1.2 s silky acoustic scene cross-fade
    const float brownPole = std::exp(-670.0f * invSr);      // Sample-rate-independent ~1.5 ms warm Brown pole
    const float brownIn = 0.085f * std::sqrt(48000.0f * invSr);
    const float dropDecay = std::exp(-560.0f * invSr);     // ~1.8 ms crisp droplet impact (zero sine!)
    const float dropThudDecay = std::exp(-240.0f * invSr); // ~4.2 ms soft heavier glass/roof pat
    const float crackleDecay = std::exp(-1350.0f * invSr); // ~0.75 ms sharp dry-wood crackle snap
    const float woodPopDecay = std::exp(-260.0f * invSr);  // ~3.8 ms warm log pop
    const float flameTurbCoeff = 1.0f - std::exp(-6.5f * invSr);
    const float thunderDecay = std::exp(-0.72f * invSr);
    const float chimeDecay1 = std::exp(-1.15f * invSr);
    const float chimeDecay2 = std::exp(-1.65f * invSr);
    const float chimeDecay3 = std::exp(-2.45f * invSr);
    const float cGain = chimeGain_.load(std::memory_order_relaxed);

    // Raindrop patter & dry-wood crackle Poisson rates per sample
    const float dropProb = (26.0f + 44.0f * inten) * invSr;
    const float thudProb = (4.5f + 7.5f * inten) * invSr;
    const float crackleProb = (12.0f + 14.0f * gust) * invSr;
    const float woodPopProb = (1.6f + 1.8f * gust) * invSr;

    // Gentle stereo wind pan bias from windDirection (-1..+1)
    const float windPanL = std::clamp(1.0f - windDir * 0.22f, 0.72f, 1.25f);
    const float windPanR = std::clamp(1.0f + windDir * 0.22f, 0.72f, 1.25f);

    for (uint32_t i = 0; i < frames; ++i) {
        smoothGain_ += (targetVol - smoothGain_) * gainCoeff;
        smoothDuck_ += (targetDuck - smoothDuck_) * ((targetDuck < smoothDuck_) ? duckDownCoeff : duckUpCoeff);
        mixRain_ += (targetRain - mixRain_) * mixCoeff;
        mixFire_ += (targetFire - mixFire_) * mixCoeff;
        mixWind_ += (targetWind - mixWind_) * mixCoeff;
        mixCrickets_ += (targetCrickets - mixCrickets_) * mixCoeff;
        mixOcean_ += (targetOcean - mixOcean_) * mixCoeff;
        mixFocus_ += (targetFocus - mixFocus_) * mixCoeff;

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
            if (isBlizzard) {
                const float howlHz = 360.0f + 240.0f * swell1 + 120.0f * swell2;
                windHowlL_.SetBandPass(sr, howlHz, 3.6f);
                windHowlR_.SetBandPass(sr, howlHz * 1.05f, 3.6f);
            }
        }

        const float pL = pinkL_.NextPink();
        const float pR = pinkR_.NextPink();

        float sigL = 0.0f;
        float sigR = 0.0f;

        // 1. Authentic Cozy Rain on Windowpane (Broadband Stereo Wash + Filtered Noise Droplet Patter + Distant Thunder)
        if (mixRain_ > 0.001f || thunderEnv_ > 0.002f) {
            const float rainSwell = 0.86f + 0.14f * std::sin(lfoPhase1_);
            const float rainBedL = rainHpL_.Process(rainLpL_.Process(pL)) * (0.50f + 0.28f * inten) * rainSwell;
            const float rainBedR = rainHpR_.Process(rainLpR_.Process(pR)) * (0.50f + 0.28f * inten) * rainSwell;

            // Crisp natural raindrop patter: 1.8 ms filtered broadband noise bursts (ZERO tonal sine beeps!)
            const float rU1 = (pinkL_.NextWhite() + 1.0f) * 0.5f;
            if (rU1 < dropProb) {
                const float mag = (pinkR_.NextWhite() + 1.0f) * 0.5f;
                dropEnvL_ = std::max(dropEnvL_, 0.14f + 0.34f * mag * mag);
            }
            const float rU2 = (pinkR_.NextWhite() + 1.0f) * 0.5f;
            if (rU2 < dropProb) {
                const float mag = (pinkL_.NextWhite() + 1.0f) * 0.5f;
                dropEnvR_ = std::max(dropEnvR_, 0.14f + 0.34f * mag * mag);
            }
            // Occasional heavier raindrop pats on window/roof (~4 ms soft low-mid noise)
            const float tU1 = (pinkL_.NextWhite() + 1.0f) * 0.5f;
            if (tU1 < thudProb) {
                dropThudL_ = std::max(dropThudL_, 0.18f + 0.22f * ((pinkR_.NextWhite() + 1.0f) * 0.5f));
            }
            const float tU2 = (pinkR_.NextWhite() + 1.0f) * 0.5f;
            if (tU2 < thudProb) {
                dropThudR_ = std::max(dropThudR_, 0.18f + 0.22f * ((pinkL_.NextWhite() + 1.0f) * 0.5f));
            }

            dropEnvL_ *= dropDecay;
            dropEnvR_ *= dropDecay;
            dropThudL_ *= dropThudDecay;
            dropThudR_ *= dropThudDecay;
            if (dropEnvL_ < 1.0e-5f) dropEnvL_ = 0.0f;
            if (dropEnvR_ < 1.0e-5f) dropEnvR_ = 0.0f;
            if (dropThudL_ < 1.0e-5f) dropThudL_ = 0.0f;
            if (dropThudR_ < 1.0e-5f) dropThudR_ = 0.0f;

            const float patterL = dropBpL_.Process(pinkL_.NextWhite() * dropEnvL_) * 0.62f +
                                  pL * dropThudL_ * 0.34f;
            const float patterR = dropBpR_.Process(pinkR_.NextWhite() * dropEnvR_) * 0.62f +
                                  pR * dropThudR_ * 0.34f;

            sigL += (rainBedL + patterL + patterR * 0.18f) * mixRain_;
            sigR += (rainBedR + patterR + patterL * 0.18f) * mixRain_;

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

        // 2. Authentic Cozy Cabin Fireplace (Warm Turbulent Hearth Rumble + Crisp Dry-Wood Crackles & Log Pops, ZERO sine!)
        if (mixFire_ > 0.001f) {
            // Organic turbulent flame draft modulation (non-periodic)
            flameTurbL_ += ((0.76f + 0.42f * std::abs(pL)) - flameTurbL_) * flameTurbCoeff;
            flameTurbR_ += ((0.76f + 0.42f * std::abs(pR)) - flameTurbR_) * flameTurbCoeff;

            const float hearthL = fireLpL_.Process(pL) * 1.15f * flameTurbL_ +
                                  fireFlameBpL_.Process(pL) * 0.32f * flameTurbR_;
            const float hearthR = fireLpR_.Process(pR) * 1.15f * flameTurbR_ +
                                  fireFlameBpR_.Process(pR) * 0.32f * flameTurbL_;

            // Ultra-short dry-wood crackles (~0.75 ms high-passed noise spikes -> real "çıt-çıt" wood crackle!)
            const float cU1 = (pinkL_.NextWhite() + 1.0f) * 0.5f;
            if (cU1 < crackleProb) {
                const float r = (pinkR_.NextWhite() + 1.0f) * 0.5f;
                crackleEnvL_ = std::max(crackleEnvL_, 0.18f + 0.82f * r * r);
            }
            const float cU2 = (pinkR_.NextWhite() + 1.0f) * 0.5f;
            if (cU2 < crackleProb) {
                const float r = (pinkL_.NextWhite() + 1.0f) * 0.5f;
                crackleEnvR_ = std::max(crackleEnvR_, 0.18f + 0.82f * r * r);
            }

            // Occasional warm deeper log pop (~3.8 ms woody bandpass noise thump)
            const float pU1 = (pinkL_.NextWhite() + 1.0f) * 0.5f;
            if (pU1 < woodPopProb) {
                woodPopEnvL_ = std::max(woodPopEnvL_, 0.45f + 0.55f * ((pinkR_.NextWhite() + 1.0f) * 0.5f));
            }
            const float pU2 = (pinkR_.NextWhite() + 1.0f) * 0.5f;
            if (pU2 < woodPopProb) {
                woodPopEnvR_ = std::max(woodPopEnvR_, 0.45f + 0.55f * ((pinkL_.NextWhite() + 1.0f) * 0.5f));
            }

            crackleEnvL_ *= crackleDecay;
            crackleEnvR_ *= crackleDecay;
            woodPopEnvL_ *= woodPopDecay;
            woodPopEnvR_ *= woodPopDecay;
            if (crackleEnvL_ < 1.0e-5f) crackleEnvL_ = 0.0f;
            if (crackleEnvR_ < 1.0e-5f) crackleEnvR_ = 0.0f;
            if (woodPopEnvL_ < 1.0e-5f) woodPopEnvL_ = 0.0f;
            if (woodPopEnvR_ < 1.0e-5f) woodPopEnvR_ = 0.0f;

            const float snapL = crackleHpL_.Process(pinkL_.NextWhite() * crackleEnvL_) * 0.65f +
                                woodPopBpL_.Process(pinkL_.NextWhite() * woodPopEnvL_) * 0.58f;
            const float snapR = crackleHpR_.Process(pinkR_.NextWhite() * crackleEnvR_) * 0.65f +
                                woodPopBpR_.Process(pinkR_.NextWhite() * woodPopEnvR_) * 0.58f;

            sigL += (hearthL + snapL + snapR * 0.20f) * mixFire_;
            sigR += (hearthR + snapR + snapL * 0.20f) * mixFire_;
        }

        // 3. Nordic Breeze, Swirling Gusts & Arctic Blizzard Howl
        if (mixWind_ > 0.001f) {
            const float swell = 0.52f + 0.48f * (0.5f + 0.5f * std::sin(lfoPhase1_));
            const float windPower = (0.34f + 0.52f * gust + 0.18f * std::abs(windDir)) * swell;
            float wL = (windBp1L_.Process(pL) * 0.95f + windBp2L_.Process(pL) * 0.45f) * windPower * windPanL;
            float wR = (windBp1R_.Process(pR) * 0.95f + windBp2R_.Process(pR) * 0.45f) * windPower * windPanR;
            if (isBlizzard) {
                const float howlEnv = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(lfoPhase2_ + 0.4f));
                const float howlL = windHowlL_.Process(pL) * 0.58f * howlEnv * windPanL;
                const float howlR = windHowlR_.Process(pR) * 0.58f * howlEnv * windPanR;
                const float hissL = snowHissL_.Process(pL) * 0.14f * (0.5f + 0.5f * gust);
                const float hissR = snowHissR_.Process(pR) * 0.14f * (0.5f + 0.5f * gust);
                wL += howlL + hissL;
                wR += howlR + hissR;
            }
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

        // 5. Coastal Ocean Surf (Dual slow breaking waves + foamy receding shore wash)
        if (mixOcean_ > 0.001f) {
            oceanWavePhaseL_ += (0.105f + 0.035f * gust) * kTwoPi * invSr;
            oceanWavePhaseR_ += (0.088f + 0.030f * gust) * kTwoPi * invSr;
            if (oceanWavePhaseL_ > kTwoPi) oceanWavePhaseL_ -= kTwoPi;
            if (oceanWavePhaseR_ > kTwoPi) oceanWavePhaseR_ -= kTwoPi;

            // Asymmetric ocean surf curve: steep breaking crest + long soothing foam wash-back
            const float rawL = 0.5f + 0.5f * std::sin(oceanWavePhaseL_);
            const float rawR = 0.5f + 0.5f * std::sin(oceanWavePhaseR_);
            const float swellL = 0.24f + 0.76f * (rawL * rawL);
            const float swellR = 0.24f + 0.76f * (rawR * rawR);
            const float foamL = rawL * rawL * rawL;
            const float foamR = rawR * rawR * rawR;

            const float bodyL = oceanLpL_.Process(pL) * 1.15f * swellL;
            const float bodyR = oceanLpR_.Process(pR) * 1.15f * swellR;
            const float washL = oceanFoamBpL_.Process(pinkL_.NextWhite() * 0.42f + pL * 0.58f) * 0.52f * foamL;
            const float washR = oceanFoamBpR_.Process(pinkR_.NextWhite() * 0.42f + pR * 0.58f) * 0.52f * foamR;

            sigL += (bodyL + washL + (bodyR + washR) * 0.22f) * mixOcean_;
            sigR += (bodyR + washR + (bodyL + washL) * 0.22f) * mixOcean_;
        }

        // 6. Warm Brown / Pink Lo-Fi Focus Noise (fatigue-free deep study acoustic bed, sample-rate independent)
        if (mixFocus_ > 0.001f) {
            focusBrownL_ = FlushDenormal(focusBrownL_ * brownPole + pinkL_.NextWhite() * brownIn);
            focusBrownR_ = FlushDenormal(focusBrownR_ * brownPole + pinkR_.NextWhite() * brownIn);
            focusBrownL_ = std::clamp(focusBrownL_, -1.5f, 1.5f);
            focusBrownR_ = std::clamp(focusBrownR_, -1.5f, 1.5f);
            const float warmL = focusHpL_.Process(focusLpL_.Process(focusBrownL_ * 1.10f + pL * 0.26f));
            const float warmR = focusHpR_.Process(focusLpR_.Process(focusBrownR_ * 1.10f + pR * 0.26f));
            sigL += warmL * 0.92f * mixFocus_;
            sigR += warmR * 0.92f * mixFocus_;
        }

        // Warm master gain curve (perceptual quadratic volume * external-audio ducking + soft tanh safety limiter)
        const float master = (smoothGain_ * smoothGain_) * 0.52f * smoothDuck_;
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

            const float att = std::min(1.0f, chimeAge_ / 0.012f);
            chimeAge_ += invSr;
            const float bell = att * (std::sin(chimePhase1_) * chimeEnv1_ * 0.55f +
                                      std::sin(chimePhase2_) * chimeEnv2_ * 0.28f +
                                      std::sin(chimePhase3_) * chimeEnv3_ * 0.14f) * (cGain * 0.42f);
            finalL += bell;
            finalR += bell * 0.96f;
            chimeEnv1_ *= chimeDecay1;
            chimeEnv2_ *= chimeDecay2;
            chimeEnv3_ *= chimeDecay3;
            if (chimeEnv1_ < 0.0008f) chimeEnv1_ = chimeEnv2_ = chimeEnv3_ = 0.0f;
        }

        // 6. Polyphonic Procedural Interactive / Diorama / Easter-Egg SFX Voices
        float sfxL = 0.0f, sfxR = 0.0f;
        if (mainSfxBank_.StepSample(invSr, &sfxL, &sfxR)) {
            finalL += sfxL;
            finalR += sfxR;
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

        // Per-session meter manager on the exact active playback device (auto-follows Headphones <-> Speakers!)
        ComPtr<IAudioSessionManager2> sessionMgr;
        device->Activate(
            kIidIAudioSessionManager2,
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(sessionMgr.ReleaseAndGetAddressOf()));
        const DWORD ownPid = GetCurrentProcessId();

        // Lazy scratch buffer allocated ONLY on rare integer PCM16 devices (saves 64 KB stack on float devices!)
        constexpr uint32_t kMaxChunk = 2048u;
        const uint32_t safeCh = std::min<uint32_t>(channels, 8u);
        std::vector<float> floatScratch;
        if (!isFloat) {
            floatScratch.resize(static_cast<size_t>(kMaxChunk) * safeCh, 0.0f);
        }

        bool deviceLost = false;
        uint32_t devicePollCounter = 0;
        uint32_t duckPollCounter = 0;
        float externalHoldSec = 0.0f;
        while (!stopRequested_.load(std::memory_order_acquire) && !deviceLost) {
            // Drain all available buffer frames in bounded chunks so 96 kHz & 192 kHz DACs never underrun!
            for (int iter = 0; iter < 8 && !stopRequested_.load(std::memory_order_acquire); ++iter) {
                UINT32 padding = 0;
                const HRESULT padHr = client->GetCurrentPadding(&padding);
                if (FAILED(padHr)) {
                    deviceLost = true;
                    break;
                }
                const UINT32 avail = (bufferFrames > padding) ? (bufferFrames - padding) : 0u;
                if (avail == 0u) {
                    break;
                }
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
                    SynthesizeInterleaved(floatScratch.data(), toWrite, safeCh, sampleRate);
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
                if (avail <= kMaxChunk) {
                    break;
                }
            }
            if (deviceLost) break;

            if (wakeEvent_) {
                WaitForSingleObject(wakeEvent_, 10);
            } else {
                Sleep(10);
            }
            // Poll other Windows audio sessions every ~160 ms (0 COM calls when duckMode == Keep!)
            if (++duckPollCounter >= 16u && !stopRequested_.load(std::memory_order_acquire)) {
                duckPollCounter = 0;
                const auto dMode = static_cast<AmbientDuckMode>(duckMode_.load(std::memory_order_relaxed));
                if (dMode == AmbientDuckMode::Keep || !sessionMgr) {
                    externalHoldSec = 0.0f;
                    externalAudioActive_.store(false, std::memory_order_release);
                } else if (QueryExternalAudioPlaying(sessionMgr.Get(), ownPid)) {
                    externalHoldSec = 1.25f;  // Hold smoothly across short speech/track pauses
                    externalAudioActive_.store(true, std::memory_order_release);
                } else {
                    externalHoldSec = std::max(0.0f, externalHoldSec - 0.16f);
                    if (externalHoldSec <= 0.0f) {
                        externalAudioActive_.store(false, std::memory_order_release);
                    }
                }
            }
            // Check every ~2s if Windows default playback device changed (e.g. Headphones <-> Speakers).
            if (++devicePollCounter >= 200u && !stopRequested_.load(std::memory_order_acquire)) {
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

    externalAudioActive_.store(false, std::memory_order_release);
    if (comInited) {
        CoUninitialize();
    }
}

void AmbientSoundEngine::SfxBank::Spawn(SfxEvent ev, float gain) noexcept {
    if (ev == SfxEvent::None) return;

    // Pick first inactive voice, or steal the oldest voice cleanly (zero allocations)
    SfxVoice* slot = nullptr;
    float oldestAge = -1.0f;
    for (auto& v : voices) {
        if (!v.active) {
            slot = &v;
            break;
        }
        if (v.age > oldestAge) {
            oldestAge = v.age;
            slot = &v;
        }
    }
    if (!slot) return;

    // Advance lightweight PRNG for subtle natural pitch & stereo variation
    rngSeed ^= rngSeed << 13;
    rngSeed ^= rngSeed >> 17;
    rngSeed ^= rngSeed << 5;
    const float r01 = static_cast<float>(rngSeed & 0xFFFFu) * (1.0f / 65535.0f);
    const float pan = (r01 - 0.5f) * 0.34f;  // subtle +/-17% stereo offset

    *slot = SfxVoice{};
    slot->active = true;
    slot->kind = ev;
    slot->gain = std::clamp(gain, 0.05f, 1.0f);
    slot->panL = std::clamp(0.74f - pan, 0.45f, 0.95f);
    slot->panR = std::clamp(0.74f + pan, 0.45f, 0.95f);
    slot->rng = rngSeed ^ 0xA5A55A5Au;
    if (slot->rng == 0u) slot->rng = 0x13579BDFu;

    static constexpr float kPentatonic[5] = {1046.5f, 1174.7f, 1318.5f, 1568.0f, 1760.0f};

    switch (ev) {
        case SfxEvent::IcicleSnap:
            slot->duration = 0.34f;
            slot->baseFreq = 2480.0f + r01 * 520.0f;
            break;
        case SfxEvent::WaterPlink:
            slot->duration = 0.20f;
            slot->baseFreq = 580.0f + r01 * 180.0f;
            break;
        case SfxEvent::FrostChime:
            slot->duration = 0.48f;
            slot->baseFreq = kPentatonic[(noteIndex++) % 5u];
            break;
        case SfxEvent::MeltThaw:
            slot->duration = 0.78f;
            slot->baseFreq = 523.25f;
            break;
        case SfxEvent::PomodoroTick:
            slot->duration = 0.075f;
            slot->baseFreq = 720.0f + r01 * 50.0f;
            break;
        case SfxEvent::CampfirePoke:
            slot->duration = 0.44f;
            slot->baseFreq = 1650.0f + r01 * 380.0f;
            break;
        case SfxEvent::PuppyYip:
            slot->duration = 0.30f;
            slot->baseFreq = 370.0f + r01 * 45.0f;
            break;
        case SfxEvent::CatPurr:
            slot->duration = 0.64f;
            slot->baseFreq = 340.0f + r01 * 35.0f;
            break;
        case SfxEvent::MugClink:
            slot->duration = 0.26f;
            slot->baseFreq = 1640.0f + r01 * 120.0f;
            break;
        case SfxEvent::SteamHiss:
            slot->duration = 0.54f;
            slot->baseFreq = 2200.0f;
            break;
        case SfxEvent::WindBell:
            slot->duration = 1.25f;
            slot->baseFreq = 1760.0f + r01 * 90.0f;
            break;
        case SfxEvent::StarSparkle:
            slot->duration = 0.88f;
            slot->baseFreq = 1046.5f;
            break;
        case SfxEvent::Foghorn:
            slot->duration = 1.38f;
            slot->baseFreq = 110.0f;
            break;
        case SfxEvent::SnowCrunch:
            slot->duration = 0.24f;
            slot->baseFreq = 1400.0f;
            break;
        case SfxEvent::LightSwitch:
            slot->duration = 0.065f;
            slot->baseFreq = 1140.0f;
            break;
        case SfxEvent::FrostBrush:
            slot->duration = 0.22f;
            slot->baseFreq = 2650.0f + r01 * 650.0f;
            break;
        case SfxEvent::None:
        default:
            slot->active = false;
            break;
    }
}

bool AmbientSoundEngine::SfxBank::StepSample(float invSr, float* outL, float* outR) noexcept {
    float sumL = 0.0f;
    float sumR = 0.0f;
    bool anyActive = false;

    for (auto& v : voices) {
        if (!v.active) continue;
        const float t = v.age;
        v.age += invSr;
        if (t >= v.duration) {
            v.active = false;
            continue;
        }
        anyActive = true;

        auto nextNoise = [&]() noexcept -> float {
            uint32_t x = v.rng;
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            v.rng = x;
            return (static_cast<float>(x & 0x00FFFFFFu) * (1.0f / 8388608.0f)) - 1.0f;
        };

        auto hp1 = [&](float in, float coeff) noexcept -> float {
            const float y = coeff * (v.hpPrevY + in - v.hpPrevX);
            v.hpPrevX = in;
            v.hpPrevY = FlushDenormal(y);
            return y;
        };

        auto lp1 = [&](float in, float alpha) noexcept -> float {
            v.lpState = FlushDenormal(v.lpState + (in - v.lpState) * alpha);
            return v.lpState;
        };

        float s = 0.0f;
        switch (v.kind) {
            case SfxEvent::IcicleSnap: {
                const float att = std::min(1.0f, t / 0.002f);
                const float e1 = att * std::exp(-t * 14.5f);
                const float e2 = att * std::exp(-t * 24.0f);
                const float crack = (t < 0.022f) ? (hp1(nextNoise(), 0.78f) * std::exp(-t * 170.0f) * 0.45f) : 0.0f;
                v.phase1 += v.baseFreq * kTwoPi * invSr;
                v.phase2 += (v.baseFreq * 1.49f) * kTwoPi * invSr;
                v.phase3 += (v.baseFreq * 2.13f) * kTwoPi * invSr;
                s = (std::sin(v.phase1) * e1 * 0.48f +
                     std::sin(v.phase2) * e2 * 0.34f +
                     std::sin(v.phase3) * e2 * 0.18f + crack) * 0.42f;
                break;
            }
            case SfxEvent::WaterPlink: {
                // Classic rising bubble droplet chirp (600 Hz -> 1480 Hz)
                const float att = std::min(1.0f, t / 0.004f);
                const float env = att * std::exp(-t * 26.0f);
                const float freq = v.baseFreq * (1.0f + 1.38f * (1.0f - std::exp(-t * 36.0f)));
                v.phase1 += freq * kTwoPi * invSr;
                s = std::sin(v.phase1) * env * 0.38f;
                break;
            }
            case SfxEvent::FrostChime: {
                const float att = std::min(1.0f, t / 0.008f);
                const float e1 = att * std::exp(-t * 7.8f);
                const float e2 = att * std::exp(-t * 15.0f);
                v.phase1 += v.baseFreq * kTwoPi * invSr;
                v.phase2 += (v.baseFreq * 2.0f) * kTwoPi * invSr;
                s = (std::sin(v.phase1) * e1 * 0.62f + std::sin(v.phase2) * e2 * 0.24f) * 0.28f;
                break;
            }
            case SfxEvent::MeltThaw: {
                const float u = t / v.duration;
                const float env = std::sin(u * 3.14159265f);
                const float air = lp1(hp1(nextNoise(), 0.85f), 0.14f + 0.16f * u) * env * 0.26f;
                v.phase1 += 523.25f * kTwoPi * invSr;
                v.phase2 += 783.99f * kTwoPi * invSr;
                const float shimmer = (std::sin(v.phase1) * 0.55f + std::sin(v.phase2) * 0.35f) * env * env * 0.16f;
                s = air + shimmer;
                break;
            }
            case SfxEvent::PomodoroTick: {
                const float att = std::min(1.0f, t / 0.0015f);
                const float env = att * std::exp(-t * 78.0f);
                v.phase1 += v.baseFreq * kTwoPi * invSr;
                v.phase2 += (v.baseFreq * 2.08f) * kTwoPi * invSr;
                const float click = (t < 0.004f) ? (nextNoise() * (1.0f - t / 0.004f) * 0.22f) : 0.0f;
                s = (std::sin(v.phase1) * 0.65f + std::sin(v.phase2) * 0.25f) * env * 0.42f + click * 0.25f;
                break;
            }
            case SfxEvent::CampfirePoke: {
                const float whooshEnv = std::sin(std::min(1.0f, t / v.duration) * 3.14159265f);
                const float warmWhoosh = lp1(nextNoise(), 0.032f) * whooshEnv * 0.42f;
                float pops = 0.0f;
                static constexpr float kPopTimes[4] = {0.010f, 0.072f, 0.155f, 0.245f};
                for (float pt : kPopTimes) {
                    if (t >= pt && t < pt + 0.012f) {
                        const float dt = t - pt;
                        pops += hp1(nextNoise(), 0.78f) * std::exp(-dt * 420.0f) * 0.72f;
                    }
                }
                s = (warmWhoosh + pops) * 0.62f;
                break;
            }
            case SfxEvent::PuppyYip: {
                // Soft playful two-syllable puppy yip
                auto yipBurst = [&](float localT, float pitchMult) noexcept -> float {
                    if (localT < 0.0f || localT > 0.095f) return 0.0f;
                    const float u = localT / 0.095f;
                    const float env = std::sin(u * 3.14159265f);
                    const float contour = 1.0f + 0.56f * std::sin(u * 3.14159265f) - 0.16f * u;
                    const float f = v.baseFreq * pitchMult * contour;
                    v.phase1 += f * kTwoPi * invSr;
                    v.phase2 += (f * 2.0f) * kTwoPi * invSr;
                    const float breath = lp1(nextNoise(), 0.18f) * 0.12f;
                    return (std::sin(v.phase1) * 0.68f + std::sin(v.phase2) * 0.24f + breath) * env * env;
                };
                s = (yipBurst(t, 1.0f) * 0.36f + yipBurst(t - 0.125f, 1.12f) * 0.28f);
                break;
            }
            case SfxEvent::CatPurr: {
                // Warm purr + rising friendly cat "mrrp!" trill
                const float u = t / v.duration;
                const float purrEnv = std::sin(u * 3.14159265f);
                v.phase3 += 26.0f * kTwoPi * invSr;  // 26 Hz classic cat purr modulation
                const float purrMod = 0.55f + 0.45f * std::sin(v.phase3);
                v.phase2 += 96.0f * kTwoPi * invSr;
                const float purr = (std::sin(v.phase2) * 0.65f + std::sin(v.phase2 * 2.0f) * 0.25f) * purrMod * purrEnv * 0.22f;

                float trill = 0.0f;
                if (t < 0.28f) {
                    const float tu = t / 0.28f;
                    const float trillEnv = std::sin(tu * 3.14159265f);
                    const float f = v.baseFreq * (0.95f + 0.48f * tu) + 18.0f * std::sin(v.phase3);
                    v.phase1 += f * kTwoPi * invSr;
                    trill = std::sin(v.phase1) * trillEnv * 0.24f;
                }
                s = purr + trill;
                break;
            }
            case SfxEvent::MugClink: {
                const float att = std::min(1.0f, t / 0.0025f);
                const float e1 = att * std::exp(-t * 21.0f);
                const float e2 = att * std::exp(-t * 34.0f);
                v.phase1 += v.baseFreq * kTwoPi * invSr;
                v.phase2 += (v.baseFreq * 1.72f) * kTwoPi * invSr;
                s = (std::sin(v.phase1) * e1 * 0.58f + std::sin(v.phase2) * e2 * 0.34f) * 0.36f;
                break;
            }
            case SfxEvent::SteamHiss: {
                const float att = std::min(1.0f, t / 0.075f);
                const float rel = std::max(0.0f, 1.0f - (t / v.duration));
                const float env = att * rel * rel;
                const float n = hp1(nextNoise(), 0.82f);
                s = lp1(n, 0.32f) * env * 0.38f;
                break;
            }
            case SfxEvent::WindBell: {
                // Independent stateless harmonic phase per chime tap so overlapping taps never share/jump phase!
                auto chimeTap = [&](float lt, float mult) noexcept -> float {
                    if (lt < 0.0f) return 0.0f;
                    const float att = std::min(1.0f, lt / 0.004f);
                    const float e1 = att * std::exp(-lt * 3.2f);
                    const float e2 = att * std::exp(-lt * 5.6f);
                    const float trem = 0.88f + 0.12f * std::sin(lt * 25.0f);
                    const float w0 = (v.baseFreq * mult) * kTwoPi * lt;
                    return (std::sin(w0) * e1 * 0.52f +
                            std::sin(w0 * 1.50f) * e2 * 0.28f +
                            std::sin(w0 * 2.01f) * e2 * 0.16f) * trem;
                };
                s = (chimeTap(t, 1.0f) * 0.24f + chimeTap(t - 0.18f, 1.122f) * 0.16f);
                break;
            }
            case SfxEvent::StarSparkle: {
                auto note = [&](float lt, float freq, float& ph) noexcept -> float {
                    if (lt < 0.0f) return 0.0f;
                    const float att = std::min(1.0f, lt / 0.006f);
                    const float env = att * std::exp(-lt * 5.2f);
                    ph += freq * kTwoPi * invSr;
                    return std::sin(ph) * env;
                };
                s = (note(t, 1046.5f, v.phase1) * 0.32f +
                     note(t - 0.075f, 1567.98f, v.phase2) * 0.28f +
                     note(t - 0.150f, 2349.32f, v.phase3) * 0.22f) * 0.34f;
                break;
            }
            case SfxEvent::Foghorn: {
                const float att = std::min(1.0f, t / 0.26f);
                const float rel = (t > 0.55f) ? std::exp(-(t - 0.55f) * 3.2f) : 1.0f;
                const float tail = (t > v.duration - 0.22f) ? std::max(0.0f, (v.duration - t) / 0.22f) : 1.0f;
                const float env = att * rel * tail;
                const float f = v.baseFreq * (1.0f - 0.012f * (t / v.duration));
                v.phase1 += f * kTwoPi * invSr;
                v.phase2 += (f * 2.002f) * kTwoPi * invSr;
                v.phase3 += (f * 3.005f) * kTwoPi * invSr;
                const float raw = std::sin(v.phase1) * 0.58f + std::sin(v.phase2) * 0.28f + std::sin(v.phase3) * 0.11f;
                s = lp1(raw, 0.085f) * env * 0.34f;
                break;
            }
            case SfxEvent::SnowCrunch: {
                auto burst = [&](float lt) noexcept -> float {
                    if (lt < 0.0f || lt > 0.11f) return 0.0f;
                    const float u = lt / 0.11f;
                    const float env = std::sin(u * 3.14159265f);
                    const float grit = 0.55f + 0.45f * std::sin(lt * 210.0f);
                    return hp1(nextNoise(), 0.72f) * env * grit;
                };
                s = lp1(burst(t) * 0.65f + burst(t - 0.068f) * 0.55f, 0.46f) * 0.44f;
                break;
            }
            case SfxEvent::LightSwitch: {
                const float att = std::min(1.0f, t / 0.001f);
                const float env = att * std::exp(-t * 110.0f);
                v.phase1 += v.baseFreq * kTwoPi * invSr;
                v.phase2 += (v.baseFreq * 1.92f) * kTwoPi * invSr;
                s = (std::sin(v.phase1) * 0.55f + std::sin(v.phase2) * 0.35f) * env * 0.34f;
                break;
            }
            case SfxEvent::FrostBrush: {
                // Soft airy crystalline ice-brush whisper (organic frost texture, no harsh sine beep)
                const float u = t / v.duration;
                const float env = std::sin(u * 3.14159265f);
                const float brush = lp1(hp1(nextNoise(), 0.80f), 0.26f + 0.14f * (1.0f - u)) * env * 0.28f;
                v.phase1 += v.baseFreq * kTwoPi * invSr;
                v.phase2 += (v.baseFreq * 1.37f) * kTwoPi * invSr;
                const float sparkle = (std::sin(v.phase1) * 0.6f + std::sin(v.phase2) * 0.4f) * env * env * 0.045f;
                s = brush + sparkle;
                break;
            }
            case SfxEvent::None:
            default:
                break;
        }

        if (v.phase1 > kTwoPi) v.phase1 -= kTwoPi;
        if (v.phase2 > kTwoPi) v.phase2 -= kTwoPi;
        if (v.phase3 > kTwoPi) v.phase3 -= kTwoPi;

        const float weighted = s * v.gain;
        sumL += weighted * v.panL;
        sumR += weighted * v.panR;
    }

    if (anyActive) {
        *outL = sumL;
        *outR = sumR;
    }
    return anyActive;
}

DWORD WINAPI AmbientSoundEngine::ChimeThreadEntry(LPVOID param) noexcept {
    if (auto* self = static_cast<AmbientSoundEngine*>(param)) {
        self->PlayStandaloneSfxLoop();
    }
    return 0;
}

void AmbientSoundEngine::PlayStandaloneSfxLoop() noexcept {
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInited = SUCCEEDED(comHr);

    // Scope ALL COM interfaces strictly inside this block so Release() runs BEFORE CoUninitialize()!
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioRenderClient> renderClient;
        if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL, kIidIMMDeviceEnumerator,
                                       reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.ReleaseAndGetAddressOf())) && device) {
            const DWORD ownPid = GetCurrentProcessId();
            ComPtr<IAudioSessionManager2> sfxSessionMgr;
            device->Activate(
                kIidIAudioSessionManager2,
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(sfxSessionMgr.ReleaseAndGetAddressOf()));

            auto evalSfxDuckScale = [&]() noexcept -> float {
                const auto dm = static_cast<AmbientDuckMode>(duckMode_.load(std::memory_order_relaxed));
                if (dm == AmbientDuckMode::Keep || !sfxSessionMgr) return 1.0f;
                if (!QueryExternalAudioPlaying(sfxSessionMgr.Get(), ownPid)) return 1.0f;
                return (dm == AmbientDuckMode::Mute) ? 0.0f : 0.45f;
            };

            float sfxDuckScale = evalSfxDuckScale();
            const bool chimePending = (chimeSerial_.load(std::memory_order_acquire) != lastChimeSerial_.load(std::memory_order_acquire));
            if (sfxDuckScale <= 0.01f && !chimePending) {
                // External audio is playing in Mute mode & no chime pending -> drain queued SFX immediately without spinning up WASAPI!
                SfxQueuedCmd dropped{};
                while (PopSfxQueued(&dropped)) {}
            } else if (SUCCEEDED(device->Activate(kIidIAudioClient, CLSCTX_ALL, nullptr,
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
                        const float d1 = std::exp(-1.15f * invSr);
                        const float d2 = std::exp(-1.65f * invSr);
                        const float d3 = std::exp(-2.45f * invSr);

                        SfxBank bank{};
                        uint32_t seenChime = lastChimeSerial_.load(std::memory_order_acquire);
                        float e1 = 0.0f, e2 = 0.0f, e3 = 0.0f;
                        float p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
                        float chimeAge = 0.0f;
                        float idleSec = 0.0f;
                        uint32_t duckPollTicks = 0;

                        while (!chimeStopRequested_.load(std::memory_order_acquire) &&
                               !enabled_.load(std::memory_order_acquire)) {
                            if (++duckPollTicks >= 14u) {
                                duckPollTicks = 0;
                                sfxDuckScale = evalSfxDuckScale();
                            }
                            const uint32_t curChime = chimeSerial_.load(std::memory_order_acquire);
                            if (curChime != seenChime) {
                                seenChime = curChime;
                                lastChimeSerial_.store(curChime, std::memory_order_release);
                                e1 = 1.0f; e2 = 0.72f; e3 = 0.36f;
                                p1 = p2 = p3 = 0.0f;
                                chimeAge = 0.0f;
                                idleSec = 0.0f;
                            }
                            SfxQueuedCmd cmd{};
                            while (PopSfxQueued(&cmd)) {
                                if (sfxDuckScale > 0.01f) {
                                    bank.Spawn(cmd.kind, cmd.gain * sfxDuckScale);
                                    idleSec = 0.0f;
                                }
                            }

                            const bool activeAudio = bank.HasActiveVoices() || (e1 > 0.0008f);
                            if (!activeAudio && idleSec >= 0.30f) {
                                break;  // All tails finished cleanly -> sleep back to 0 threads / 0% CPU!
                            }

                            bool streamErr = false;
                            for (int iter = 0; iter < 6 && !chimeStopRequested_.load(std::memory_order_acquire); ++iter) {
                                UINT32 padding = 0;
                                if (FAILED(client->GetCurrentPadding(&padding))) { streamErr = true; break; }
                                const UINT32 avail = (bufferFrames > padding) ? (bufferFrames - padding) : 0u;
                                if (avail == 0u) break;
                                const UINT32 chunkMax = std::max<UINT32>(256u, sampleRate / 25u);
                                const UINT32 toWrite = std::min<UINT32>(avail, chunkMax);
                                BYTE* data = nullptr;
                                if (FAILED(renderClient->GetBuffer(toWrite, &data)) || !data) { streamErr = true; break; }
                                const float cGain = chimeGain_.load(std::memory_order_relaxed) * 0.42f;
                                for (uint32_t f = 0; f < toWrite; ++f) {
                                    float outL = 0.0f, outR = 0.0f;
                                    if (e1 > 0.0008f) {
                                        p1 += 528.0f * kTwoPi * invSr;
                                        p2 += 792.0f * kTwoPi * invSr;
                                        p3 += 1056.0f * kTwoPi * invSr;
                                        if (p1 > kTwoPi) p1 -= kTwoPi;
                                        if (p2 > kTwoPi) p2 -= kTwoPi;
                                        if (p3 > kTwoPi) p3 -= kTwoPi;
                                        const float att = std::min(1.0f, chimeAge / 0.012f);
                                        chimeAge += invSr;
                                        const float bell = att * cGain * (std::sin(p1) * e1 * 0.55f + std::sin(p2) * e2 * 0.28f + std::sin(p3) * e3 * 0.14f);
                                        outL += bell;
                                        outR += bell * 0.96f;
                                        e1 *= d1; e2 *= d2; e3 *= d3;
                                        if (e1 <= 0.0008f) e1 = e2 = e3 = 0.0f;
                                    }
                                    float sL = 0.0f, sR = 0.0f;
                                    if (bank.StepSample(invSr, &sL, &sR)) {
                                        outL += sL;
                                        outR += sR;
                                    }
                                    outL = std::tanh(outL);
                                    outR = std::tanh(outR);
                                    if (isFloat) {
                                        auto* dst = reinterpret_cast<float*>(data) + static_cast<size_t>(f) * channels;
                                        if (channels == 1u) {
                                            dst[0] = 0.5f * (outL + outR);
                                        } else {
                                            dst[0] = outL;
                                            dst[1] = outR;
                                            for (uint32_t c = 2u; c < channels; ++c) dst[c] = 0.0f;
                                        }
                                    } else {
                                        auto* dst = reinterpret_cast<int16_t*>(data) + static_cast<size_t>(f) * channels;
                                        const int16_t svL = static_cast<int16_t>(std::clamp(outL, -1.0f, 1.0f) * 32767.0f);
                                        const int16_t svR = static_cast<int16_t>(std::clamp(outR, -1.0f, 1.0f) * 32767.0f);
                                        if (channels == 1u) {
                                            dst[0] = static_cast<int16_t>((static_cast<int32_t>(svL) + static_cast<int32_t>(svR)) / 2);
                                        } else {
                                            dst[0] = svL;
                                            dst[1] = svR;
                                            for (uint32_t c = 2u; c < channels; ++c) dst[c] = 0;
                                        }
                                    }
                                }
                                renderClient->ReleaseBuffer(toWrite, 0);
                                if (!activeAudio) {
                                    idleSec += static_cast<float>(toWrite) * invSr;
                                }
                                if (avail <= chunkMax) break;
                            }
                            if (streamErr) break;
                            Sleep(10);
                        }
                        standaloneLoopActive_.store(false, std::memory_order_release);
                        // Drain final hardware buffer tail cleanly before stopping WASAPI client
                        for (int w = 0; w < 5 && !chimeStopRequested_.load(std::memory_order_acquire); ++w) {
                            Sleep(20);
                        }
                        client->Stop();
                    }
                }
            }
        }
    }
    standaloneLoopActive_.store(false, std::memory_order_release);

    if (comInited) {
        CoUninitialize();
    }
}

}  // namespace rime
