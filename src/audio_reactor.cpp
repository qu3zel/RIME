#include "audio_reactor.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <memory>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace rime {

namespace {
// 1024-pt FFT @ 48 kHz = 21.3 ms window (with right-biased window -> ~6.5 ms effective group delay!)
// while zero-latency time-domain RBJ biquads handle sub-bass / kick / upper-bass with <2 ms latency.
constexpr size_t kFftSize = 1024;
constexpr size_t kFftHalf = kFftSize / 2;
constexpr int kFftLog2 = 10;  // 2^10 = 1024
constexpr float kTwoPi = 6.28318530717958647692f;

// Explicit local GUID definitions avoid any MinGW/MSVC linker symbol mismatch.
constexpr GUID kClsidMMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
};
constexpr GUID kIidIMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}
};
constexpr GUID kIidIAudioClient = {
    0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}
};
constexpr GUID kIidIAudioCaptureClient = {
    0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}
};
constexpr GUID kSubTypeIeeeFloat = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
};
constexpr GUID kSubTypePcm = {
    0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
};

bool GuidsEqual(const GUID& a, const GUID& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

// Zero-latency Direct-Form II Transposed RBJ Biquad Filter for sample-accurate bass separation.
struct BiquadFilter {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void Reset() noexcept {
        z1 = 0.0f;
        z2 = 0.0f;
    }

    void ConfigureLowPass(float sampleRate, float cutoffHz, float q) noexcept {
        const float w0 = kTwoPi * std::clamp(cutoffHz, 15.0f, sampleRate * 0.45f) / sampleRate;
        const float cosW = std::cos(w0);
        const float sinW = std::sin(w0);
        const float alpha = sinW / (2.0f * std::max(0.2f, q));
        const float invA0 = 1.0f / (1.0f + alpha);

        b0 = ((1.0f - cosW) * 0.5f) * invA0;
        b1 = (1.0f - cosW) * invA0;
        b2 = b0;
        a1 = (-2.0f * cosW) * invA0;
        a2 = (1.0f - alpha) * invA0;
        Reset();
    }

    void ConfigureBandPass(float sampleRate, float centerHz, float q) noexcept {
        const float w0 = kTwoPi * std::clamp(centerHz, 20.0f, sampleRate * 0.45f) / sampleRate;
        const float cosW = std::cos(w0);
        const float sinW = std::sin(w0);
        const float alpha = sinW / (2.0f * std::max(0.2f, q));
        const float invA0 = 1.0f / (1.0f + alpha);

        // Constant 0 dB peak gain bandpass
        b0 = alpha * invA0;
        b1 = 0.0f;
        b2 = -alpha * invA0;
        a1 = (-2.0f * cosW) * invA0;
        a2 = (1.0f - alpha) * invA0;
        Reset();
    }

    float Process(float x) noexcept {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    // Flushes IEEE-754 subnormal states after silent packets to prevent x86 FPU denormal stalls.
    void FlushDenormals() noexcept {
        if (std::abs(z1) < 1e-15f) z1 = 0.0f;
        if (std::abs(z2) < 1e-15f) z2 = 0.0f;
    }
};

// Dynamic contrast shaper: suppresses noise floor while keeping soft vs hard hits clearly distinct.
inline float ShapeDynamicContrast(float linearVal, float gamma = 1.18f) noexcept {
    const float gated = std::max(0.0f, linearVal - 0.015f) / 0.985f;
    if (gated <= 0.0f) {
        return 0.0f;
    }
    return std::clamp(std::pow(std::min(gated, 1.40f), gamma), 0.0f, 1.0f);
}

enum class SampleFormat : uint8_t {
    Unsupported = 0,
    Float32 = 1,
    Pcm16 = 2,
    Pcm24 = 3,
    Pcm32 = 4
};

// Pre-allocated 1024-point FFT workspace (zero per-packet heap allocations).
struct FftWorkspace {
    std::array<float, kFftSize> ring{};
    size_t ringWrite = 0;

    std::array<float, kFftSize> window{};
    std::array<uint16_t, kFftSize> bitRev{};
    std::array<float, kFftHalf> cosTable{};
    std::array<float, kFftHalf> sinTable{};

    std::array<float, kFftSize> re{};
    std::array<float, kFftSize> im{};
    std::array<float, kFftHalf> mag{};

    std::array<float, AudioFrameData::kBandCount> bandCenterHz{};
    std::array<float, AudioFrameData::kBandCount> bandTilt{};
    std::array<uint16_t, AudioFrameData::kBandCount> bandBinLo{};
    std::array<uint16_t, AudioFrameData::kBandCount> bandBinHi{};
    std::array<float, AudioFrameData::kBandCount> bandExactBin{};
    std::array<float, AudioFrameData::kBandCount> smoothBands{};
    std::array<float, AudioFrameData::kBandCount> rawBands{};

    void PrecomputeBandBins(float sampleRate) noexcept {
        const float hzPerBin = std::max(1.0f, sampleRate / static_cast<float>(kFftSize));
        for (size_t b = 0; b < AudioFrameData::kBandCount; ++b) {
            const float fCenter = bandCenterHz[b];
            const float fLow = (b == 0) ? (fCenter * 0.82f) : std::sqrt(bandCenterHz[b - 1] * fCenter);
            const float fHigh = (b + 1 == AudioFrameData::kBandCount)
                                    ? (fCenter * 1.18f)
                                    : std::sqrt(fCenter * bandCenterHz[b + 1]);
            bandExactBin[b] = fCenter / hzPerBin;
            const size_t b0 = std::clamp<size_t>(static_cast<size_t>(std::floor(fLow / hzPerBin)), 1u, kFftHalf - 2u);
            const size_t b1 = std::clamp<size_t>(static_cast<size_t>(std::ceil(fHigh / hzPerBin)), b0, kFftHalf - 1u);
            bandBinLo[b] = static_cast<uint16_t>(b0);
            bandBinHi[b] = static_cast<uint16_t>(b1);
        }
    }

    void InitTables() noexcept {
        // Right-biased Hann window emphasizes the newest samples (~6.5 ms effective group delay @ 48 kHz!)
        // while keeping smooth sidelobe roll-off at both ends.
        for (size_t i = 0; i < kFftSize; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kFftSize - 1);
            const float hann = 0.5f * (1.0f - std::cos(kTwoPi * u));
            const float recency = 0.38f + 1.18f * u * u;
            window[i] = hann * recency;

            uint32_t x = static_cast<uint32_t>(i);
            uint32_t r = 0;
            for (int b = 0; b < kFftLog2; ++b) {
                r = (r << 1) | (x & 1u);
                x >>= 1;
            }
            bitRev[i] = static_cast<uint16_t>(r);
        }
        for (size_t i = 0; i < kFftHalf; ++i) {
            const float ang = -kTwoPi * static_cast<float>(i) / static_cast<float>(kFftSize);
            cosTable[i] = std::cos(ang);
            sinTable[i] = std::sin(ang);
        }

        // 28 logarithmically spaced musical bands from 28 Hz (deep 808) to 15,000 Hz (air)
        constexpr float kMinHz = 28.0f;
        constexpr float kMaxHz = 15000.0f;
        const float ratio = kMaxHz / kMinHz;
        for (size_t b = 0; b < AudioFrameData::kBandCount; ++b) {
            const float frac = static_cast<float>(b) / static_cast<float>(AudioFrameData::kBandCount - 1);
            const float hz = kMinHz * std::pow(ratio, frac);
            bandCenterHz[b] = hz;
            bandTilt[b] = std::clamp(std::pow(hz / 150.0f, 0.34f), 0.70f, 2.85f);
        }
    }

    void PushSample(float s) noexcept {
        ring[ringWrite] = s;
        ringWrite = (ringWrite + 1u) & (kFftSize - 1u);
    }

    void ComputeSpectrum() noexcept {
        for (size_t i = 0; i < kFftSize; ++i) {
            const size_t srcIdx = (ringWrite + i) & (kFftSize - 1u);
            const size_t dstIdx = bitRev[i];
            re[dstIdx] = ring[srcIdx] * window[i];
            im[dstIdx] = 0.0f;
        }

        for (size_t len = 2; len <= kFftSize; len <<= 1) {
            const size_t halfLen = len >> 1;
            const size_t step = kFftSize / len;
            for (size_t i = 0; i < kFftSize; i += len) {
                size_t twIdx = 0;
                for (size_t j = 0; j < halfLen; ++j) {
                    const float wr = cosTable[twIdx];
                    const float wi = sinTable[twIdx];
                    twIdx += step;

                    const size_t uIdx = i + j;
                    const size_t vIdx = uIdx + halfLen;
                    const float vr = re[vIdx];
                    const float vi = im[vIdx];
                    const float tr = wr * vr - wi * vi;
                    const float ti = wr * vi + wi * vr;

                    re[vIdx] = re[uIdx] - tr;
                    im[vIdx] = im[uIdx] - ti;
                    re[uIdx] += tr;
                    im[uIdx] += ti;
                }
            }
        }

        constexpr float kNorm = 2.0f / static_cast<float>(kFftSize);
        for (size_t k = 0; k < kFftHalf; ++k) {
            const float r = re[k];
            const float m = im[k];
            mag[k] = std::sqrt(r * r + m * m) * kNorm;
        }
    }
};

}  // namespace

void AudioReactor::SetEnabled(bool enabled) noexcept {
    if (enabled == enabled_) {
        return;
    }

    if (!enabled) {
        Shutdown();
        return;
    }

    stopEvent_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!stopEvent_) {
        return;
    }

    HANDLE hThread = CreateThread(nullptr, 0, &AudioReactor::ThreadProc, this, 0, nullptr);
    if (!hThread) {
        stopEvent_.Reset();
        return;
    }

    // Above-normal priority keeps low-latency audio capture ahead of UI/video rendering.
    SetThreadPriority(hThread, THREAD_PRIORITY_ABOVE_NORMAL);
    threadHandle_.Reset(hThread);
    enabled_ = true;
}

void AudioReactor::Shutdown() noexcept {
    if (stopEvent_) {
        SetEvent(stopEvent_.Get());
    }
    if (threadHandle_) {
        WaitForSingleObject(threadHandle_.Get(), 1500);
        threadHandle_.Reset();
    }
    stopEvent_.Reset();
    enabled_ = false;

    AcquireSRWLockExclusive(&lock_);
    latestFrame_ = AudioFrameData{};
    ReleaseSRWLockExclusive(&lock_);
}

void AudioReactor::CopyAudioFrame(AudioFrameData* outFrame) const noexcept {
    if (!outFrame) {
        return;
    }
    AcquireSRWLockShared(&lock_);
    *outFrame = latestFrame_;
    ReleaseSRWLockShared(&lock_);
}

DWORD WINAPI AudioReactor::ThreadProc(LPVOID param) noexcept {
    if (auto* self = static_cast<AudioReactor*>(param)) {
        self->CaptureLoop();
    }
    return 0;
}

void AudioReactor::CaptureLoop() noexcept {
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInit = SUCCEEDED(coHr);

    auto ws = std::make_unique<FftWorkspace>();
    ws->InitTables();

    // High-resolution kernel waitable timer delivers true 2.5 ms wakeups instead of Windows' 15.6 ms default tick!
    HANDLE rawTimer = CreateWaitableTimerExW(
        nullptr,
        nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!rawTimer) {
        rawTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }
    UniqueHandle pollTimer(rawTimer);

    LARGE_INTEGER qpcFreq{};
    QueryPerformanceFrequency(&qpcFreq);
    const double invQpcFreq = (qpcFreq.QuadPart > 0) ? (1.0 / static_cast<double>(qpcFreq.QuadPart)) : 0.0000001;

    auto shouldStop = [&]() noexcept -> bool {
        return !stopEvent_ || WaitForSingleObject(stopEvent_.Get(), 0) == WAIT_OBJECT_0;
    };

    auto waitHighResMs = [&](float ms) noexcept -> bool {
        if (!stopEvent_) {
            return false;
        }
        if (pollTimer) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(std::max(0.5f, ms) * 10000.0f);
            SetWaitableTimer(pollTimer.Get(), &due, 0, nullptr, nullptr, FALSE);
            HANDLE waits[2] = {stopEvent_.Get(), pollTimer.Get()};
            const DWORD res = WaitForMultipleObjects(2, waits, FALSE, static_cast<DWORD>(ms) + 25u);
            return (res != WAIT_OBJECT_0);
        }
        return WaitForSingleObject(stopEvent_.Get(), static_cast<DWORD>(std::max(1.0f, ms))) != WAIT_OBJECT_0;
    };

    uint32_t beatSerial = 0;

    while (!shouldStop()) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(
                kClsidMMDeviceEnumerator,
                nullptr,
                CLSCTX_ALL,
                kIidIMMDeviceEnumerator,
                reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf())))) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
            continue;
        }

        ComPtr<IMMDevice> device;
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.ReleaseAndGetAddressOf())) || !device) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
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

        ComPtr<IAudioClient> audioClient;
        if (FAILED(device->Activate(
                kIidIAudioClient,
                CLSCTX_ALL,
                nullptr,
                reinterpret_cast<void**>(audioClient.ReleaseAndGetAddressOf()))) || !audioClient) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
            continue;
        }

        WAVEFORMATEX* mixFmt = nullptr;
        if (FAILED(audioClient->GetMixFormat(&mixFmt)) || !mixFmt) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
            continue;
        }

        SampleFormat sampleFmt = SampleFormat::Unsupported;
        if (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && mixFmt->wBitsPerSample == 32) {
            sampleFmt = SampleFormat::Float32;
        } else if (mixFmt->wFormatTag == WAVE_FORMAT_PCM) {
            if (mixFmt->wBitsPerSample == 16) sampleFmt = SampleFormat::Pcm16;
            else if (mixFmt->wBitsPerSample == 24) sampleFmt = SampleFormat::Pcm24;
            else if (mixFmt->wBitsPerSample == 32) sampleFmt = SampleFormat::Pcm32;
        } else if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFmt->cbSize >= 22) {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFmt);
            if (GuidsEqual(ext->SubFormat, kSubTypeIeeeFloat) && mixFmt->wBitsPerSample == 32) {
                sampleFmt = SampleFormat::Float32;
            } else if (GuidsEqual(ext->SubFormat, kSubTypePcm)) {
                if (mixFmt->wBitsPerSample == 16) sampleFmt = SampleFormat::Pcm16;
                else if (mixFmt->wBitsPerSample == 24) sampleFmt = SampleFormat::Pcm24;
                else if (mixFmt->wBitsPerSample == 32) sampleFmt = SampleFormat::Pcm32;
            }
        }

        const uint32_t channels = std::max<uint32_t>(1u, mixFmt->nChannels);
        const uint32_t sampleRate = std::max<uint32_t>(8000u, mixFmt->nSamplesPerSec);
        const float srFloat = static_cast<float>(sampleRate);

        // Tight 20 ms loopback buffer minimizes OS audio pipeline latency.
        const REFERENCE_TIME bufferDuration = 200000;
        const HRESULT initHr = audioClient->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK,
            bufferDuration,
            0,
            mixFmt,
            nullptr);
        CoTaskMemFree(mixFmt);

        if (FAILED(initHr) || sampleFmt == SampleFormat::Unsupported) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
            continue;
        }

        ComPtr<IAudioCaptureClient> captureClient;
        if (FAILED(audioClient->GetService(
                kIidIAudioCaptureClient,
                reinterpret_cast<void**>(captureClient.ReleaseAndGetAddressOf()))) || !captureClient) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
            continue;
        }

        if (FAILED(audioClient->Start())) {
            WaitForSingleObject(stopEvent_.Get(), 1000);
            continue;
        }

        // Configure 5 zero-latency time-domain biquad filters:
        // 1) Sub-Bass / 808 (20..62 Hz)
        // 2) Full Low-End Kick (20..145 Hz — catches BOTH deep 45 Hz 808 kicks AND 100 Hz acoustic/EDM kicks!)
        // 3) Chest-Punch Kick (62..145 Hz, centered at 96 Hz)
        // 4) Upper Bassline (145..265 Hz, centered at 195 Hz)
        // 5) Snare / Clap / Crisp Transient (1800..5000 Hz, centered at 3100 Hz)
        BiquadFilter fSub, fLowKick, fKick, fUpper, fSnare;
        fSub.ConfigureLowPass(srFloat, 62.0f, 0.78f);
        fLowKick.ConfigureLowPass(srFloat, 145.0f, 0.74f);
        fKick.ConfigureBandPass(srFloat, 96.0f, 1.15f);
        fUpper.ConfigureBandPass(srFloat, 195.0f, 1.15f);
        fSnare.ConfigureBandPass(srFloat, 3100.0f, 0.95f);

        // Sample-level fast vs slow transient envelope followers (<2 ms attack!)
        const float fastAtt = 1.0f - std::exp(-1.0f / (srFloat * 0.0018f));  // 1.8 ms attack
        const float fastRel = 1.0f - std::exp(-1.0f / (srFloat * 0.0160f));  // 16 ms release
        const float slowCoef = 1.0f - std::exp(-1.0f / (srFloat * 0.0700f)); // 70 ms moving baseline
        float lowFastEnv = 0.0f;
        float lowSlowEnv = 0.002f;
        float punchFastEnv = 0.0f;
        float punchSlowEnv = 0.002f;
        float snareFastEnv = 0.0f;
        float snareSlowEnv = 0.002f;

        // Dual-horizon adaptive loudness calibration (auto-calibrates from 5% quiet lo-fi to 100% EDM!)
        // Recovers quickly across quiet verses and gently resets during silence between tracks.
        float songPeakRef = 0.065f;
        float songRmsLong = 0.025f;
        float envSub = 0.0f;
        float envKick = 0.0f;
        float envUpper = 0.0f;
        float envMid = 0.0f;
        float envTreble = 0.0f;
        float envEnergy = 0.0f;
        float liveBeat = 0.0f;
        float liveSnare = 0.0f;
        float lastBeatStrength = 0.0f;
        float kickCooldownSec = 0.0f;
        float snareCooldownSec = 0.0f;

        float silenceSec = 10.0f;
        float deviceCheckSec = 0.0f;
        ws->PrecomputeBandBins(srFloat);

        ws->ring.fill(0.0f);
        ws->mag.fill(0.0f);
        ws->smoothBands.fill(0.0f);

        LARGE_INTEGER lastTickQpc{};
        QueryPerformanceCounter(&lastTickQpc);

        while (!shouldStop()) {
            // Ultra-low-latency 1.8 ms active polling via high-res kernel timer; relaxes to 35 ms during silence (~0% CPU!).
            // Match WASAPI shared-mode ~10ms packet cadence (8ms active = 4.5x fewer wakeups than 1.8ms spin,
            // while keeping <8ms beat latency; 40ms when silent).
            const float pollMs = (silenceSec > 0.55f) ? 40.0f : 8.0f;
            if (!waitHighResMs(pollMs)) {
                break;
            }

            LARGE_INTEGER nowQpc{};
            QueryPerformanceCounter(&nowQpc);
            const float wallDt = std::clamp(
                static_cast<float>(static_cast<double>(nowQpc.QuadPart - lastTickQpc.QuadPart) * invQpcFreq),
                0.001f,
                0.08f);
            lastTickQpc = nowQpc;

            UINT32 packetFrames = 0;
            HRESULT hr = captureClient->GetNextPacketSize(&packetFrames);
            if (FAILED(hr)) {
                break;  // Re-open WASAPI client cleanly on device invalidation or AudioSrv restart
            }

            float sumSqFull = 0.0f;
            float sumSqSub = 0.0f;
            float sumSqKick = 0.0f;
            float sumSqUpper = 0.0f;
            float peakKickSample = 0.0f;
            float peakLowRatio = 0.0f;
            float peakLowMag = 0.0f;
            float peakPunchRatio = 0.0f;
            float peakPunchMag = 0.0f;
            float peakSnareRatio = 0.0f;
            float peakSnareMag = 0.0f;
            uint32_t totalFrames = 0;
            bool deviceLost = false;

            auto processMonoSample = [&](float mono) noexcept {
                if (!std::isfinite(mono)) {
                    mono = 0.0f;
                } else {
                    mono = std::clamp(mono, -16.0f, 16.0f);  // Prevent finite float overflow to Inf/NaN in AGC!
                }
                ws->PushSample(mono);
                sumSqFull += mono * mono;

                const float sSub = fSub.Process(mono);
                const float sLowKick = fLowKick.Process(mono);
                const float sKick = fKick.Process(mono);
                const float sUpper = fUpper.Process(mono);
                const float sSnare = fSnare.Process(mono);

                sumSqSub += sSub * sSub;
                sumSqKick += sKick * sKick;
                sumSqUpper += sUpper * sUpper;

                const float absLow = std::abs(sLowKick);
                const float absKick = std::abs(sKick);
                peakKickSample = std::max(peakKickSample, std::max(absKick, absLow * 0.85f));

                lowFastEnv += (absLow - lowFastEnv) * ((absLow > lowFastEnv) ? fastAtt : fastRel);
                lowSlowEnv += (absLow - lowSlowEnv) * slowCoef;
                const float lowRatio = lowFastEnv / std::max(0.0015f, lowSlowEnv);
                if (lowRatio > peakLowRatio) {
                    peakLowRatio = lowRatio;
                    peakLowMag = lowFastEnv;
                }

                punchFastEnv += (absKick - punchFastEnv) * ((absKick > punchFastEnv) ? fastAtt : fastRel);
                punchSlowEnv += (absKick - punchSlowEnv) * slowCoef;
                const float punchRatio = punchFastEnv / std::max(0.0012f, punchSlowEnv);
                if (punchRatio > peakPunchRatio) {
                    peakPunchRatio = punchRatio;
                    peakPunchMag = punchFastEnv;
                }

                const float absSnare = std::abs(sSnare);
                snareFastEnv += (absSnare - snareFastEnv) * ((absSnare > snareFastEnv) ? fastAtt : fastRel);
                snareSlowEnv += (absSnare - snareSlowEnv) * slowCoef;
                const float snareRatio = snareFastEnv / std::max(0.0010f, snareSlowEnv);
                if (snareRatio > peakSnareRatio) {
                    peakSnareRatio = snareRatio;
                    peakSnareMag = snareFastEnv;
                }
            };

            while (SUCCEEDED(hr) && packetFrames > 0) {
                BYTE* data = nullptr;
                UINT32 numFrames = 0;
                DWORD flags = 0;
                hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
                if (FAILED(hr)) {
                    deviceLost = true;
                    break;
                }

                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr) {
                    const uint32_t zeroCount = std::min<uint32_t>(numFrames, static_cast<uint32_t>(kFftSize));
                    for (uint32_t f = 0; f < zeroCount; ++f) {
                        processMonoSample(0.0f);
                    }
                    totalFrames += numFrames;
                } else if (numFrames > 0) {
                    const float invCh = 1.0f / static_cast<float>(channels);
                    if (sampleFmt == SampleFormat::Float32) {
                        const auto* samples = reinterpret_cast<const float*>(data);
                        for (UINT32 f = 0; f < numFrames; ++f) {
                            float mono = 0.0f;
                            const size_t base = static_cast<size_t>(f) * channels;
                            for (uint32_t c = 0; c < channels; ++c) {
                                mono += samples[base + c];
                            }
                            processMonoSample(mono * invCh);
                        }
                    } else if (sampleFmt == SampleFormat::Pcm16) {
                        const auto* samples = reinterpret_cast<const int16_t*>(data);
                        constexpr float kInvI16 = 1.0f / 32768.0f;
                        for (UINT32 f = 0; f < numFrames; ++f) {
                            float mono = 0.0f;
                            const size_t base = static_cast<size_t>(f) * channels;
                            for (uint32_t c = 0; c < channels; ++c) {
                                mono += static_cast<float>(samples[base + c]) * kInvI16;
                            }
                            processMonoSample(mono * invCh);
                        }
                    } else if (sampleFmt == SampleFormat::Pcm24) {
                        constexpr float kInvI24 = 1.0f / 8388608.0f;
                        const size_t frameBytes = static_cast<size_t>(channels) * 3u;
                        for (UINT32 f = 0; f < numFrames; ++f) {
                            float mono = 0.0f;
                            const BYTE* fPtr = data + static_cast<size_t>(f) * frameBytes;
                            for (uint32_t c = 0; c < channels; ++c) {
                                const BYTE* p = fPtr + static_cast<size_t>(c) * 3u;
                                const uint32_t u = static_cast<uint32_t>(p[0]) |
                                                   (static_cast<uint32_t>(p[1]) << 8) |
                                                   (static_cast<uint32_t>(p[2]) << 16);
                                const int32_t v = (u & 0x800000u) ? static_cast<int32_t>(u | 0xFF000000u)
                                                                  : static_cast<int32_t>(u);
                                mono += static_cast<float>(v) * kInvI24;
                            }
                            processMonoSample(mono * invCh);
                        }
                    } else if (sampleFmt == SampleFormat::Pcm32) {
                        const auto* samples = reinterpret_cast<const int32_t*>(data);
                        constexpr float kInvI32 = 1.0f / 2147483648.0f;
                        for (UINT32 f = 0; f < numFrames; ++f) {
                            float mono = 0.0f;
                            const size_t base = static_cast<size_t>(f) * channels;
                            for (uint32_t c = 0; c < channels; ++c) {
                                mono += static_cast<float>(samples[base + c]) * kInvI32;
                            }
                            processMonoSample(mono * invCh);
                        }
                    }
                    totalFrames += numFrames;
                }

                captureClient->ReleaseBuffer(numFrames);
                hr = captureClient->GetNextPacketSize(&packetFrames);
                if (FAILED(hr)) {
                    deviceLost = true;
                    break;
                }
            }

            if (deviceLost) {
                break;
            }

            fSub.FlushDenormals();
            fLowKick.FlushDenormals();
            fKick.FlushDenormals();
            fUpper.FlushDenormals();
            fSnare.FlushDenormals();
            if (lowFastEnv < 1e-12f) lowFastEnv = 0.0f;
            if (punchFastEnv < 1e-12f) punchFastEnv = 0.0f;
            if (snareFastEnv < 1e-12f) snareFastEnv = 0.0f;

            const float stepDt = (totalFrames > 0)
                                     ? std::clamp(static_cast<float>(totalFrames) / srFloat, 0.002f, 0.045f)
                                     : wallDt;

            kickCooldownSec = std::max(0.0f, kickCooldownSec - stepDt);
            snareCooldownSec = std::max(0.0f, snareCooldownSec - stepDt);

            if (totalFrames > 0) {
                const float invN = 1.0f / static_cast<float>(totalFrames);
                const float rmsFull = std::sqrt(sumSqFull * invN);
                const float rmsSub = std::sqrt(sumSqSub * invN);
                const float rmsKick = std::sqrt(sumSqKick * invN);
                const float rmsUpper = std::sqrt(sumSqUpper * invN);

                // Ultra-low noise gate (0.00008) ensures quiet Windows volume (5-15%) still calibrates cleanly!
                const bool hasSignal = (rmsFull > 0.00008f);
                if (hasSignal) {
                    silenceSec = 0.0f;

                    // Dual-horizon adaptive loudness AGC:
                    // Tracks both instantaneous peaks and long-term song RMS so quiet lo-fi and loud EDM
                    // both land in the exact same responsive sweet spot without clipping or dead zones!
                    const float rmsAlpha = 1.0f - std::exp(-0.45f * stepDt);
                    songRmsLong += (rmsFull - songRmsLong) * rmsAlpha;
                    const float rmsFloor = std::max(0.0035f, songRmsLong * 1.65f);

                    const float instantPeak = std::max({rmsFull * 1.45f, rmsSub * 1.72f, peakKickSample * 0.86f});
                    songPeakRef = std::max(rmsFloor, songPeakRef * std::exp(-0.42f * stepDt));
                    if (instantPeak > songPeakRef) {
                        songPeakRef += (instantPeak - songPeakRef) * 0.46f;
                    }
                    const float gain = 1.0f / std::max(0.0035f, songPeakRef);

                    const float targetSub    = ShapeDynamicContrast(rmsSub * gain * 1.82f, 1.20f);
                    const float targetKick   = ShapeDynamicContrast((rmsKick * 0.48f + peakKickSample * 0.52f) * gain * 1.68f, 1.22f);
                    const float targetUpper  = ShapeDynamicContrast(rmsUpper * gain * 1.95f, 1.16f);
                    const float targetEnergy = ShapeDynamicContrast(rmsFull * gain * 1.32f, 1.12f);

                    // Instantaneous attack (90%!) + tight musical decay
                    envSub    += (targetSub - envSub)       * ((targetSub > envSub)       ? 0.90f : 0.22f);
                    envKick   += (targetKick - envKick)     * ((targetKick > envKick)     ? 0.94f : 0.28f);
                    envUpper  += (targetUpper - envUpper)   * ((targetUpper > envUpper)   ? 0.85f : 0.24f);
                    envEnergy += (targetEnergy - envEnergy) * ((targetEnergy > envEnergy) ? 0.80f : 0.20f);

                    // ZERO-DELAY VOLUME-INVARIANT DUAL-BAND KICK ONSET DETECTOR:
                    // Adaptive magnitude gates scale with songPeakRef so 8% volume and 100% volume trigger identically!
                    const float adaptiveLowGate   = std::max(0.00042f, songPeakRef * 0.050f);
                    const float adaptivePunchGate = std::max(0.00035f, songPeakRef * 0.042f);
                    const float adaptiveSnareGate = std::max(0.00032f, songPeakRef * 0.038f);

                    const bool lowTriggered   = (peakLowRatio > 1.32f && peakLowMag > adaptiveLowGate);
                    const bool punchTriggered = (peakPunchRatio > 1.36f && peakPunchMag > adaptivePunchGate);
                    if ((lowTriggered || punchTriggered) && kickCooldownSec <= 0.0f) {
                        const float ratioStrength = std::max(
                            lowTriggered ? std::clamp((peakLowRatio - 1.20f) * 0.88f, 0.0f, 1.0f) : 0.0f,
                            punchTriggered ? std::clamp((peakPunchRatio - 1.24f) * 0.88f, 0.0f, 1.0f) : 0.0f);
                        const float magStrength = ShapeDynamicContrast(
                            std::max(peakLowMag * 1.48f, peakPunchMag * 1.78f) * gain, 1.12f);
                        const float hitForce = std::clamp(
                            std::max(magStrength, ratioStrength * 0.65f + magStrength * 0.55f),
                            0.22f,
                            1.0f);

                        // Fire IMMEDIATELY on this exact packet (0 ms extra capture-window delay!)
                        lastBeatStrength = hitForce;
                        liveBeat = std::max(liveBeat, hitForce);
                        ++beatSerial;
                        kickCooldownSec = 0.078f;  // Up to ~12.8 hits/sec for rapid trap/EDM rolls
                    }

                    // Crisp snare / clap onset (volume-invariant ratio + adaptive magnitude)
                    if (peakSnareRatio > 1.46f && peakSnareMag > adaptiveSnareGate && snareCooldownSec <= 0.0f) {
                        const float snareForce = std::clamp(
                            ShapeDynamicContrast(peakSnareMag * gain * 2.25f, 1.15f),
                            0.18f,
                            1.0f);
                        liveSnare = std::max(liveSnare, snareForce);
                        snareCooldownSec = 0.066f;
                    }

                    liveBeat *= std::exp(-13.5f * stepDt);
                    liveSnare *= std::exp(-16.0f * stepDt);
                    if (liveBeat < 0.005f) liveBeat = 0.0f;
                    if (liveSnare < 0.005f) liveSnare = 0.0f;

                    // Run low-latency 1024-pt FFT on EVERY incoming audio packet (~100 Hz)
                    ws->ComputeSpectrum();

                    for (size_t b = 0; b < AudioFrameData::kBandCount; ++b) {
                        const float exactBin = ws->bandExactBin[b];
                        const size_t b0 = ws->bandBinLo[b];
                        const size_t b1 = ws->bandBinHi[b];

                        float bandMag = 0.0f;
                        if (b1 <= b0 + 1u) {
                            const size_t i0 = std::clamp<size_t>(static_cast<size_t>(exactBin), 1u, kFftHalf - 2u);
                            const float frac = std::clamp(exactBin - static_cast<float>(i0), 0.0f, 1.0f);
                            bandMag = ws->mag[i0] * (1.0f - frac) + ws->mag[i0 + 1u] * frac;
                        } else {
                            float sqSum = 0.0f;
                            float peak = 0.0f;
                            for (size_t k = b0; k <= b1; ++k) {
                                const float m = ws->mag[k];
                                sqSum += m * m;
                                peak = std::max(peak, m);
                            }
                            const float bandRms = std::sqrt(sqSum / static_cast<float>(b1 - b0 + 1u));
                            bandMag = bandRms * 0.48f + peak * 0.52f;
                        }

                        const float linearScaled = bandMag * gain * ws->bandTilt[b] * 2.65f;
                        ws->rawBands[b] = ShapeDynamicContrast(linearScaled, 1.18f);
                    }

                    // Inject zero-lag time-domain sub-bass & kick punch directly into low bars (0..6)
                    ws->rawBands[0] = std::max(ws->rawBands[0], envSub * 0.96f);
                    ws->rawBands[1] = std::max(ws->rawBands[1], envSub * 0.92f);
                    ws->rawBands[2] = std::max(ws->rawBands[2], (envSub * 0.52f + envKick * 0.48f));
                    ws->rawBands[3] = std::max(ws->rawBands[3], envKick * 0.98f);
                    ws->rawBands[4] = std::max(ws->rawBands[4], envKick * 0.92f);
                    ws->rawBands[5] = std::max(ws->rawBands[5], (envKick * 0.48f + envUpper * 0.52f));
                    ws->rawBands[6] = std::max(ws->rawBands[6], envUpper * 0.88f);

                    for (size_t b = 0; b < AudioFrameData::kBandCount; ++b) {
                        const float target = ws->rawBands[b];
                        const float prev = ws->smoothBands[b];
                        // Near-instant 88% rise on packet arrival, crisp 30% fall!
                        ws->smoothBands[b] = prev + (target - prev) * ((target > prev) ? 0.88f : 0.30f);
                    }

                    float midAcc = 0.0f;
                    for (size_t b = 9; b < 19; ++b) midAcc += ws->smoothBands[b];
                    const float rawMid = midAcc / 10.0f;

                    float trebAcc = 0.0f;
                    for (size_t b = 19; b < AudioFrameData::kBandCount; ++b) trebAcc += ws->smoothBands[b];
                    const float rawTreble = trebAcc / static_cast<float>(AudioFrameData::kBandCount - 19);

                    envMid    += (rawMid - envMid)       * ((rawMid > envMid)       ? 0.72f : 0.26f);
                    envTreble += (rawTreble - envTreble) * ((rawTreble > envTreble) ? 0.78f : 0.30f);
                } else {
                    silenceSec = std::min(silenceSec + stepDt, 10.0f);
                }
            } else {
                // WASAPI loopback delivers 0 packets when Windows audio stops playing:
                // advance silenceSec on wall-clock time so envelopes decay cleanly instead of freezing!
                silenceSec = std::min(silenceSec + wallDt, 10.0f);
            }

            // Smooth silence decay + gentle AGC re-centering between tracks so quiet next songs react immediately!
            const bool alreadyZeroed = (silenceSec >= 2.0f && envEnergy == 0.0f && envSub == 0.0f &&
                                        envKick == 0.0f && envMid == 0.0f && envTreble == 0.0f &&
                                        liveBeat == 0.0f && liveSnare == 0.0f);
            if (silenceSec > 0.035f && !alreadyZeroed) {
                const float decay = std::exp(-12.5f * wallDt);
                if (silenceSec > 0.45f) {
                    const float recenter = 1.0f - std::exp(-1.2f * wallDt);
                    songPeakRef += (0.055f - songPeakRef) * recenter;
                    songRmsLong += (0.020f - songRmsLong) * recenter;
                }
                for (float& sb : ws->smoothBands) {
                    sb *= decay;
                    if (sb < 0.003f) sb = 0.0f;
                }
                envSub *= decay;
                envKick *= decay;
                envUpper *= decay;
                envMid *= decay;
                envTreble *= decay;
                envEnergy *= decay;
                liveBeat *= decay;
                liveSnare *= decay;
                if (envSub < 0.003f) envSub = 0.0f;
                if (envKick < 0.003f) envKick = 0.0f;
                if (envUpper < 0.003f) envUpper = 0.0f;
                if (envMid < 0.003f) envMid = 0.0f;
                if (envTreble < 0.003f) envTreble = 0.0f;
                if (envEnergy < 0.003f) envEnergy = 0.0f;
                if (liveBeat < 0.003f) liveBeat = 0.0f;
                if (liveSnare < 0.003f) liveSnare = 0.0f;
            }

            // Periodically check if the default Windows output device changed (Headphones <-> Speakers),
            // even while music is playing or faint background audio is present.
            deviceCheckSec += wallDt;
            if (deviceCheckSec >= 2.0f) {
                deviceCheckSec = 0.0f;
                ComPtr<IMMDevice> curDefault;
                if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, curDefault.ReleaseAndGetAddressOf())) && curDefault) {
                    LPWSTR curId = nullptr;
                    if (SUCCEEDED(curDefault->GetId(&curId)) && curId) {
                        const bool switched = (activeDeviceId[0] != L'\0' && std::wcscmp(activeDeviceId, curId) != 0);
                        CoTaskMemFree(curId);
                        if (switched) {
                            break;  // Re-bind immediately to the newly selected default playback device!
                        }
                    }
                }
            }

            if (totalFrames > 0 || !alreadyZeroed) {
                const float combinedBass = std::clamp(std::max({envSub, envKick, (envSub * 0.48f + envKick * 0.52f)}), 0.0f, 1.0f);

                AcquireSRWLockExclusive(&lock_);
                latestFrame_.bands = ws->smoothBands;
                latestFrame_.subBass = envSub;
                latestFrame_.kickBass = envKick;
                latestFrame_.upperBass = envUpper;
                latestFrame_.bass = combinedBass;
                latestFrame_.mid = envMid;
                latestFrame_.treble = envTreble;
                latestFrame_.energy = envEnergy;
                latestFrame_.beat = liveBeat;
                latestFrame_.snare = liveSnare;
                latestFrame_.beatSerial = beatSerial;
                latestFrame_.lastBeatStrength = lastBeatStrength;
                latestFrame_.signalPresent = (silenceSec < 1.2f);
                ReleaseSRWLockExclusive(&lock_);
            }
        }

        audioClient->Stop();
        AcquireSRWLockExclusive(&lock_);
        latestFrame_ = AudioFrameData{};
        ReleaseSRWLockExclusive(&lock_);
    }

    if (comInit) {
        CoUninitialize();
    }
}

}  // namespace rime
