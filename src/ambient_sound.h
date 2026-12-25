#pragma once

#include "types.h"

#include <atomic>
#include <cstdint>

namespace rime {

// Zero-asset procedural ambient soundscape engine using native WASAPI shared-mode render.
// Generates relaxing real-time Rain (+ synced distant thunder), Fireplace crackle, and Nordic Wind
// strictly in pure C++17 DSP with 0 audio files, 0 background threads & 0% CPU when disabled or paused.
class AmbientSoundEngine {
public:
    AmbientSoundEngine() noexcept = default;
    ~AmbientSoundEngine() noexcept;

    AmbientSoundEngine(const AmbientSoundEngine&) = delete;
    AmbientSoundEngine& operator=(const AmbientSoundEngine&) = delete;

    // Starts or stops the dedicated WASAPI render thread. Safe to call repeatedly.
    void SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept { return enabled_.load(std::memory_order_acquire); }

    // Updates live acoustic parameters from the main thread (lock-free atomics, zero mutex contention).
    void SetParams(
        AmbientSoundMode mode,
        WeatherKind weather,
        float volume,
        float windDirection,
        float gustiness,
        uint32_t particleCount,
        bool blizzardStorm = false) noexcept;

    // Updates independent 6-channel layered mixer weights [0..1] used in AmbientSoundMode::Mixer.
    void SetMixerLevels(
        float rain,
        float fire,
        float wind,
        float crickets,
        float ocean = 0.0f,
        float focus = 0.0f) noexcept;

    // Configures Wallpaper-Engine-style behavior when another external application plays audio.
    void SetDuckMode(AmbientDuckMode mode) noexcept;
    bool IsExternalAudioDucking() const noexcept {
        return enabled_.load(std::memory_order_acquire) &&
               externalAudioActive_.load(std::memory_order_acquire) &&
               static_cast<AmbientDuckMode>(duckMode_.load(std::memory_order_relaxed)) != AmbientDuckMode::Keep;
    }

    // Triggers a warm rolling distant thunder rumble synced with WeatherEngine lightning strikes.
    void TriggerThunder() noexcept;

    // Plays a gentle Tibetan singing-bowl / wind-chime chord (works both inside active mix and standalone!).
    void TriggerChime(float volume = 0.45f) noexcept;

    // Plays a procedural one-shot tactile / diorama / easter-egg sound effect (0 external audio files!).
    // Mixes directly into active ambient stream when running, or wakes a brief on-demand WASAPI voice.
    void PlaySfx(SfxEvent ev, float volume = 0.42f) noexcept;

    void Shutdown() noexcept;

    // Public stereo DSP render entry point (also directly testable in automated unit/stress tests!).
    void SynthesizeInterleaved(float* outInterleaved, uint32_t frames, uint32_t channels, uint32_t sampleRate) noexcept;

private:
    struct PinkNoiseState {
        float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f, b3 = 0.0f, b4 = 0.0f, b5 = 0.0f, b6 = 0.0f;
        uint32_t rng = 0x12345678u;

        float NextWhite() noexcept;
        float NextPink() noexcept;
    };

    struct SimpleBiquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void Reset() noexcept { z1 = 0.0f; z2 = 0.0f; }
        void SetLowPass(float sr, float cutoffHz, float q) noexcept;
        void SetHighPass(float sr, float cutoffHz, float q) noexcept;
        void SetBandPass(float sr, float centerHz, float q) noexcept;
        float Process(float x) noexcept;
    };

    struct SfxQueuedCmd {
        SfxEvent kind = SfxEvent::None;
        float gain = 0.40f;
    };

    struct SfxVoice {
        bool active = false;
        SfxEvent kind = SfxEvent::None;
        float age = 0.0f;
        float duration = 0.25f;
        float gain = 0.35f;
        float panL = 0.707f;
        float panR = 0.707f;
        float phase1 = 0.0f;
        float phase2 = 0.0f;
        float phase3 = 0.0f;
        float baseFreq = 880.0f;
        uint32_t rng = 0x13579BDFu;
        float lpState = 0.0f;
        float hpPrevX = 0.0f;
        float hpPrevY = 0.0f;
    };

    struct SfxBank {
        static constexpr size_t kMaxVoices = 8;
        std::array<SfxVoice, kMaxVoices> voices{};
        uint32_t rngSeed = 0x9E3779B9u;
        uint32_t noteIndex = 0;

        void Reset() noexcept {
            for (auto& v : voices) v.active = false;
        }
        void Spawn(SfxEvent ev, float gain) noexcept;
        bool StepSample(float invSr, float* outL, float* outR) noexcept;
        bool HasActiveVoices() const noexcept {
            for (const auto& v : voices) {
                if (v.active) return true;
            }
            return false;
        }
    };

    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept;
    static DWORD WINAPI ChimeThreadEntry(LPVOID param) noexcept;
    void EnsureStandaloneSfxThread() noexcept;
    bool PopSfxQueued(SfxQueuedCmd* outCmd) noexcept;
    void RenderLoop() noexcept;
    void PlayStandaloneSfxLoop() noexcept;
    void ResetDspState(uint32_t sampleRate) noexcept;
    void ResolveTargetMix(
        AmbientSoundMode mode,
        WeatherKind kind,
        float* outRain,
        float* outFire,
        float* outWind,
        float* outCrickets,
        float* outOcean,
        float* outFocus) const noexcept;

    std::atomic<bool> enabled_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> chimeStopRequested_{false};
    std::atomic<bool> standaloneLoopActive_{false};
    std::atomic<uint8_t> mode_{static_cast<uint8_t>(AmbientSoundMode::Auto)};
    std::atomic<uint8_t> weather_{static_cast<uint8_t>(WeatherKind::Snow)};
    std::atomic<float> volume_{0.35f};
    std::atomic<float> mixRainTarget_{0.70f};
    std::atomic<float> mixFireTarget_{0.40f};
    std::atomic<float> mixWindTarget_{0.25f};
    std::atomic<float> mixCricketsTarget_{0.00f};
    std::atomic<float> mixOceanTarget_{0.00f};
    std::atomic<float> mixFocusTarget_{0.00f};
    std::atomic<float> windDirection_{0.15f};
    std::atomic<float> gustiness_{0.30f};
    std::atomic<float> intensity_{0.60f};
    std::atomic<bool> blizzardStorm_{false};
    std::atomic<uint8_t> duckMode_{static_cast<uint8_t>(AmbientDuckMode::Lower)};
    std::atomic<bool> externalAudioActive_{false};
    std::atomic<uint32_t> thunderSerial_{0};
    std::atomic<uint32_t> chimeSerial_{0};
    std::atomic<float> chimeGain_{0.45f};

    SRWLOCK sfxLock_ = SRWLOCK_INIT;
    static constexpr size_t kSfxQueueCap = 16;
    std::array<SfxQueuedCmd, kSfxQueueCap> sfxQueue_{};
    size_t sfxHead_ = 0;
    size_t sfxCount_ = 0;
    std::array<uint64_t, 16> lastSfxTickMs_{};
    SfxBank mainSfxBank_{};

    HANDLE threadHandle_ = nullptr;
    HANDLE wakeEvent_ = nullptr;
    HANDLE chimeThreadHandle_ = nullptr;

    // DSP state owned strictly by render thread (or single-threaded test caller)
    uint32_t configuredSampleRate_ = 0;
    PinkNoiseState pinkL_{};
    PinkNoiseState pinkR_{};
    SimpleBiquad rainLpL_{}, rainLpR_{};
    SimpleBiquad rainHpL_{}, rainHpR_{};
    SimpleBiquad dropBpL_{}, dropBpR_{};
    SimpleBiquad fireLpL_{}, fireLpR_{};
    SimpleBiquad fireFlameBpL_{}, fireFlameBpR_{};
    SimpleBiquad crackleHpL_{}, crackleHpR_{};
    SimpleBiquad woodPopBpL_{}, woodPopBpR_{};
    SimpleBiquad windBp1L_{}, windBp1R_{};
    SimpleBiquad windBp2L_{}, windBp2R_{};
    SimpleBiquad windHowlL_{}, windHowlR_{};
    SimpleBiquad snowHissL_{}, snowHissR_{};
    SimpleBiquad thunderLp_{};
    SimpleBiquad oceanLpL_{}, oceanLpR_{};
    SimpleBiquad oceanFoamBpL_{}, oceanFoamBpR_{};
    SimpleBiquad focusLpL_{}, focusLpR_{};
    SimpleBiquad focusHpL_{}, focusHpR_{};

    float smoothGain_ = 0.0f;
    float smoothDuck_ = 1.0f;
    float mixRain_ = 0.0f;
    float mixFire_ = 0.0f;
    float mixWind_ = 1.0f;
    float mixCrickets_ = 0.0f;
    float mixOcean_ = 0.0f;
    float mixFocus_ = 0.0f;
    float oceanWavePhaseL_ = 0.0f;
    float oceanWavePhaseR_ = 1.35f;
    float focusBrownL_ = 0.0f;
    float focusBrownR_ = 0.0f;

    // Pure noise-transient micro-events (zero tonal sine oscillators -> 100% organic Rain & Fireplace!)
    float dropEnvL_ = 0.0f;
    float dropEnvR_ = 0.0f;
    float dropThudL_ = 0.0f;
    float dropThudR_ = 0.0f;

    float crackleEnvL_ = 0.0f;
    float crackleEnvR_ = 0.0f;
    float woodPopEnvL_ = 0.0f;
    float woodPopEnvR_ = 0.0f;
    float flameTurbL_ = 0.85f;
    float flameTurbR_ = 0.85f;

    float lfoPhase1_ = 0.0f;
    float lfoPhase2_ = 1.7f;
    float lfoPhase3_ = 3.1f;
    uint32_t filterUpdateCounter_ = 0;

    uint32_t lastThunderSerial_ = 0;
    float thunderEnv_ = 0.0f;
    float thunderDelaySec_ = 0.0f;
    float thunderPhase_ = 0.0f;

    // Night crickets dual-voice stereo chirp state
    float cricketPhaseL_ = 0.0f;
    float cricketPhaseR_ = 0.0f;
    float cricketPulseL_ = 0.0f;
    float cricketPulseR_ = 0.0f;
    float cricketCycleL_ = 0.0f;
    float cricketCycleR_ = 0.55f;

    // Gentle wind-chime / Tibetan singing-bowl harmonic bell state
    std::atomic<uint32_t> lastChimeSerial_{0};
    float chimeEnv1_ = 0.0f;
    float chimeEnv2_ = 0.0f;
    float chimeEnv3_ = 0.0f;
    float chimePhase1_ = 0.0f;
    float chimePhase2_ = 0.0f;
    float chimePhase3_ = 0.0f;
    float chimeAge_ = 0.0f;
};

}  // namespace rime
