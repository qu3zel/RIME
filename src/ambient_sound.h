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
        uint32_t particleCount) noexcept;

    // Updates independent 4-channel layered mixer weights [0..1] used in AmbientSoundMode::Mixer.
    void SetMixerLevels(float rain, float fire, float wind, float crickets) noexcept;

    // Triggers a warm rolling distant thunder rumble synced with WeatherEngine lightning strikes.
    void TriggerThunder() noexcept;

    // Plays a gentle Tibetan singing-bowl / wind-chime chord (works both inside active mix and standalone!).
    void TriggerChime(float volume = 0.45f) noexcept;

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

    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept;
    static DWORD WINAPI ChimeThreadEntry(LPVOID param) noexcept;
    void RenderLoop() noexcept;
    void PlayStandaloneChimeLoop() noexcept;
    void ResetDspState(uint32_t sampleRate) noexcept;
    void ResolveTargetMix(
        AmbientSoundMode mode,
        WeatherKind kind,
        float* outRain,
        float* outFire,
        float* outWind,
        float* outCrickets) const noexcept;

    std::atomic<bool> enabled_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> chimeStopRequested_{false};
    std::atomic<uint8_t> mode_{static_cast<uint8_t>(AmbientSoundMode::Auto)};
    std::atomic<uint8_t> weather_{static_cast<uint8_t>(WeatherKind::Snow)};
    std::atomic<float> volume_{0.35f};
    std::atomic<float> mixRainTarget_{0.70f};
    std::atomic<float> mixFireTarget_{0.40f};
    std::atomic<float> mixWindTarget_{0.25f};
    std::atomic<float> mixCricketsTarget_{0.00f};
    std::atomic<float> windDirection_{0.15f};
    std::atomic<float> gustiness_{0.30f};
    std::atomic<float> intensity_{0.60f};
    std::atomic<uint32_t> thunderSerial_{0};
    std::atomic<uint32_t> chimeSerial_{0};
    std::atomic<float> chimeGain_{0.45f};

    HANDLE threadHandle_ = nullptr;
    HANDLE wakeEvent_ = nullptr;
    HANDLE chimeThreadHandle_ = nullptr;

    // DSP state owned strictly by render thread (or single-threaded test caller)
    uint32_t configuredSampleRate_ = 0;
    PinkNoiseState pinkL_{};
    PinkNoiseState pinkR_{};
    SimpleBiquad rainLpL_{}, rainLpR_{};
    SimpleBiquad rainHpL_{}, rainHpR_{};
    SimpleBiquad fireLpL_{}, fireLpR_{};
    SimpleBiquad windBp1L_{}, windBp1R_{};
    SimpleBiquad windBp2L_{}, windBp2R_{};
    SimpleBiquad thunderLp_{};

    float smoothGain_ = 0.0f;
    float mixRain_ = 0.0f;
    float mixFire_ = 0.0f;
    float mixWind_ = 1.0f;
    float mixCrickets_ = 0.0f;

    // Micro-events (raindrop droplets, fireplace crackles, distant thunder)
    float dropEnvL_ = 0.0f;
    float dropEnvR_ = 0.0f;
    float dropPhaseL_ = 0.0f;
    float dropPhaseR_ = 0.0f;
    float dropFreqL_ = 1400.0f;
    float dropFreqR_ = 1750.0f;

    float crackleEnvL_ = 0.0f;
    float crackleEnvR_ = 0.0f;
    float crackleToneL_ = 0.0f;
    float crackleToneR_ = 0.0f;
    float cracklePhaseL_ = 0.0f;
    float cracklePhaseR_ = 0.0f;
    float crackleFreqL_ = 1800.0f;
    float crackleFreqR_ = 2100.0f;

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
    uint32_t lastChimeSerial_ = 0;
    float chimeEnv1_ = 0.0f;
    float chimeEnv2_ = 0.0f;
    float chimeEnv3_ = 0.0f;
    float chimePhase1_ = 0.0f;
    float chimePhase2_ = 0.0f;
    float chimePhase3_ = 0.0f;
};

}  // namespace rime
