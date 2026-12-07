#include "audio_reactor.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>

namespace rime {

namespace {
constexpr size_t kFftSize = 2048;
constexpr size_t kFftHalf = kFftSize / 2;
constexpr int kFftLog2 = 11;  // 2^11 = 2048 (23.4 Hz bin resolution @ 48 kHz!)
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

    // Flushes IEEE-754 subnormal states after silent packets to prevent 10-100x x86 FPU denormal stalls.
    void FlushDenormals() noexcept {
        if (std::abs(z1) < 1e-15f) z1 = 0.0f;
        if (std::abs(z2) < 1e-15f) z2 = 0.0f;
    }
};

// Dynamic contrast shaper: suppresses noise floor and preserves 6x difference between soft & hard bass!
inline float ShapeDynamicContrast(float linearVal, float gamma = 1.28f) noexcept {
    const float gated = std::max(0.0f, linearVal - 0.025f) / 0.975f;
    if (gated <= 0.0f) {
        return 0.0f;
    }
    return std::clamp(std::pow(std::min(gated, 1.35f), gamma), 0.0f, 1.0f);
}

// Pre-allocated 2048-point FFT workspace (zero per-packet heap allocations).
struct FftWorkspace {
    std::array<float, kFftSize> ring{};
    size_t ringWrite = 0;

    std::array<float, kFftSize> hannWindow{};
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
        for (size_t i = 0; i < kFftSize; ++i) {
            hannWindow[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));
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
            // Balanced pink-slope tilt without over-boosting noise or flattening bass contrast
            bandTilt[b] = std::clamp(std::pow(hz / 150.0f, 0.34f), 0.68f, 2.80f);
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
            re[dstIdx] = ring[srcIdx] * hannWindow[i];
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

    // Above-normal priority ensures 4ms audio packets never lag behind video rendering!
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

    auto shouldStop = [&]() noexcept -> bool {
        return !stopEvent_ || WaitForSingleObject(stopEvent_.Get(), 0) == WAIT_OBJECT_0;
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

        bool isFloat = (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT);
        bool isPcm16 = (mixFmt->wFormatTag == WAVE_FORMAT_PCM && mixFmt->wBitsPerSample == 16);
        if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFmt->cbSize >= 22) {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFmt);
            if (GuidsEqual(ext->SubFormat, kSubTypeIeeeFloat) && mixFmt->wBitsPerSample == 32) {
                isFloat = true;
            } else if (GuidsEqual(ext->SubFormat, kSubTypePcm) && mixFmt->wBitsPerSample == 16) {
                isPcm16 = true;
            }
        }

        const uint32_t channels = std::max<uint32_t>(1u, mixFmt->nChannels);
        const uint32_t sampleRate = std::max<uint32_t>(8000u, mixFmt->nSamplesPerSec);
        const float srFloat = static_cast<float>(sampleRate);

        // Tight 35 ms loopback buffer minimizes OS audio pipeline latency
        const REFERENCE_TIME bufferDuration = 350000;
        const HRESULT initHr = audioClient->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK,
            bufferDuration,
            0,
            mixFmt,
            nullptr);
        CoTaskMemFree(mixFmt);

        if (FAILED(initHr) || (!isFloat && !isPcm16)) {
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

        // Configure 4 zero-latency time-domain biquad filters:
        // 1) Sub-Bass / 808 (20..62 Hz)
        // 2) Chest-Punch Kick (62..138 Hz, centered at 94 Hz)
        // 3) Upper Bassline (138..265 Hz, centered at 190 Hz)
        // 4) Snare / Clap / Crisp Transient (1800..5000 Hz, centered at 3100 Hz)
        BiquadFilter fSub, fKick, fUpper, fSnare;
        fSub.ConfigureLowPass(srFloat, 62.0f, 0.78f);
        fKick.ConfigureBandPass(srFloat, 94.0f, 1.30f);
        fUpper.ConfigureBandPass(srFloat, 190.0f, 1.15f);
        fSnare.ConfigureBandPass(srFloat, 3100.0f, 0.95f);

        // Sample-level fast vs slow kick envelope followers for <3 ms kick transient capture
        const float fastKickAtt = 1.0f - std::exp(-1.0f / (srFloat * 0.0022f));  // 2.2 ms attack
        const float fastKickRel = 1.0f - std::exp(-1.0f / (srFloat * 0.0180f));  // 18 ms release
        const float slowKickCoef = 1.0f - std::exp(-1.0f / (srFloat * 0.0850f)); // 85 ms baseline
        float kickFastEnv = 0.0f;
        float kickSlowEnv = 0.005f;
        float snareFastEnv = 0.0f;
        float snareSlowEnv = 0.004f;

        // Long-horizon song reference peak (~8s half-life) preserves soft vs medium vs hard bass contrast!
        float songPeakRef = 0.22f;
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

        // 8 ms peak-capture window right after kick onset ensures lastBeatStrength reflects true hit crest!
        bool capturingKickPeak = false;
        float kickCaptureTimerSec = 0.0f;
        float kickCapturedPeak = 0.0f;

        float silenceSec = 10.0f;
        uint32_t fftTickCounter = 0;
        ws->PrecomputeBandBins(srFloat);

        ws->ring.fill(0.0f);
        ws->mag.fill(0.0f);
        ws->smoothBands.fill(0.0f);

        while (!shouldStop()) {
            // Adaptive polling: 4 ms (~250 Hz) during active audio for <6 ms latency,
            // relaxing to 25 ms (40 Hz) during silence for 6x lower idle CPU & battery wakeups!
            const DWORD pollMs = (silenceSec > 0.6f) ? 25u : 4u;
            if (WaitForSingleObject(stopEvent_.Get(), pollMs) == WAIT_OBJECT_0) {
                break;
            }
            const float tickDt = static_cast<float>(pollMs) * 0.001f;

            UINT32 packetFrames = 0;
            HRESULT hr = captureClient->GetNextPacketSize(&packetFrames);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                break;
            }

            float sumSqFull = 0.0f;
            float sumSqSub = 0.0f;
            float sumSqKick = 0.0f;
            float sumSqUpper = 0.0f;
            float peakKickSample = 0.0f;
            float peakKickOnsetRatio = 0.0f;
            float peakSnareOnsetRatio = 0.0f;
            uint32_t totalFrames = 0;
            bool deviceLost = false;

            auto processMonoSample = [&](float mono) noexcept {
                if (!std::isfinite(mono)) {
                    mono = 0.0f;
                }
                ws->PushSample(mono);
                sumSqFull += mono * mono;

                const float sSub = fSub.Process(mono);
                const float sKick = fKick.Process(mono);
                const float sUpper = fUpper.Process(mono);
                const float sSnare = fSnare.Process(mono);

                sumSqSub += sSub * sSub;
                sumSqKick += sKick * sKick;
                sumSqUpper += sUpper * sUpper;

                const float absKick = std::abs(sKick);
                peakKickSample = std::max(peakKickSample, absKick);
                kickFastEnv += (absKick - kickFastEnv) * ((absKick > kickFastEnv) ? fastKickAtt : fastKickRel);
                kickSlowEnv += (absKick - kickSlowEnv) * slowKickCoef;

                const float kickExcess = kickFastEnv - (kickSlowEnv * 1.42f + 0.004f);
                if (kickExcess > 0.0f) {
                    peakKickOnsetRatio = std::max(peakKickOnsetRatio, kickFastEnv);
                }

                const float absSnare = std::abs(sSnare);
                snareFastEnv += (absSnare - snareFastEnv) * ((absSnare > snareFastEnv) ? fastKickAtt : fastKickRel);
                snareSlowEnv += (absSnare - snareSlowEnv) * slowKickCoef;
                const float snareExcess = snareFastEnv - (snareSlowEnv * 1.55f + 0.003f);
                if (snareExcess > 0.0f) {
                    peakSnareOnsetRatio = std::max(peakSnareOnsetRatio, snareFastEnv);
                }
            };

            while (SUCCEEDED(hr) && packetFrames > 0) {
                BYTE* data = nullptr;
                UINT32 numFrames = 0;
                DWORD flags = 0;
                hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                    deviceLost = true;
                    break;
                }
                if (FAILED(hr)) {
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
                    if (isFloat) {
                        const auto* samples = reinterpret_cast<const float*>(data);
                        for (UINT32 f = 0; f < numFrames; ++f) {
                            float mono = 0.0f;
                            const size_t base = static_cast<size_t>(f) * channels;
                            for (uint32_t c = 0; c < channels; ++c) {
                                mono += samples[base + c];
                            }
                            processMonoSample(mono * invCh);
                        }
                    } else if (isPcm16) {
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
                    }
                    totalFrames += numFrames;
                }

                captureClient->ReleaseBuffer(numFrames);
                hr = captureClient->GetNextPacketSize(&packetFrames);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                    deviceLost = true;
                    break;
                }
            }

            if (deviceLost) {
                break;
            }

            const float actualDt = (totalFrames > 0)
                                       ? std::clamp(static_cast<float>(totalFrames) / srFloat, 0.002f, 0.045f)
                                       : tickDt;

            fSub.FlushDenormals();
            fKick.FlushDenormals();
            fUpper.FlushDenormals();
            fSnare.FlushDenormals();
            if (kickFastEnv < 1e-12f) kickFastEnv = 0.0f;
            if (snareFastEnv < 1e-12f) snareFastEnv = 0.0f;

            kickCooldownSec = std::max(0.0f, kickCooldownSec - actualDt);
            snareCooldownSec = std::max(0.0f, snareCooldownSec - actualDt);

            if (totalFrames > 0) {
                const float invN = 1.0f / static_cast<float>(totalFrames);
                const float rmsFull = std::sqrt(sumSqFull * invN);
                const float rmsSub = std::sqrt(sumSqSub * invN);
                const float rmsKick = std::sqrt(sumSqKick * invN);
                const float rmsUpper = std::sqrt(sumSqUpper * invN);

                const bool hasSignal = (rmsFull > 0.00035f);
                if (hasSignal) {
                    silenceSec = 0.0f;
                } else {
                    silenceSec = std::min(silenceSec + actualDt, 10.0f);
                }

                if (hasSignal) {
                    // Slow song-level reference peak (~8s release) so quiet bass vs loud bass drop keeps full contrast!
                    const float instantPeak = std::max({rmsFull * 1.55f, rmsSub * 1.85f, peakKickSample * 0.92f});
                    songPeakRef = std::max(0.045f, songPeakRef * (1.0f - 0.09f * actualDt));
                    if (instantPeak > songPeakRef) {
                        songPeakRef += (instantPeak - songPeakRef) * 0.35f;
                    }
                    const float gain = 1.0f / std::max(0.045f, songPeakRef);

                    // Contrast-expanded time-domain bass bands (zero FFT window delay!)
                    const float targetSub   = ShapeDynamicContrast(rmsSub * gain * 1.72f, 1.32f);
                    const float targetKick  = ShapeDynamicContrast((rmsKick * 0.55f + peakKickSample * 0.45f) * gain * 1.55f, 1.35f);
                    const float targetUpper = ShapeDynamicContrast(rmsUpper * gain * 1.95f, 1.25f);
                    const float targetEnergy = ShapeDynamicContrast(rmsFull * gain * 1.30f, 1.18f);

                    // Instantaneous attack (~85% in 4ms!) + tight musical release (~55ms)
                    envSub    += (targetSub - envSub)       * ((targetSub > envSub)       ? 0.82f : 0.20f);
                    envKick   += (targetKick - envKick)     * ((targetKick > envKick)     ? 0.88f : 0.26f);
                    envUpper  += (targetUpper - envUpper)   * ((targetUpper > envUpper)   ? 0.78f : 0.22f);
                    envEnergy += (targetEnergy - envEnergy) * ((targetEnergy > envEnergy) ? 0.70f : 0.18f);

                    // True peak-capturing zero-lag kick onset detector (proportional to actual drum hit force!)
                    const float normKickOnset = ShapeDynamicContrast(peakKickOnsetRatio * gain * 1.68f, 1.26f);
                    if (!capturingKickPeak && normKickOnset > 0.14f && kickCooldownSec <= 0.0f) {
                        capturingKickPeak = true;
                        kickCaptureTimerSec = 0.006f;  // 6 ms crest capture so light vs heavy kick peaks accurately
                        kickCapturedPeak = std::max(normKickOnset, targetKick);
                    } else if (capturingKickPeak) {
                        kickCapturedPeak = std::max({kickCapturedPeak, normKickOnset, targetKick});
                        kickCaptureTimerSec -= actualDt;
                        if (kickCaptureTimerSec <= 0.0f) {
                            capturingKickPeak = false;
                            lastBeatStrength = std::clamp(kickCapturedPeak, 0.16f, 1.0f);
                            liveBeat = std::max(liveBeat, lastBeatStrength);
                            ++beatSerial;
                            kickCooldownSec = 0.088f;  // Allows fast double-kick & trap rolls up to ~11 hits/sec!
                        }
                    }

                    // Snare / high transient detector
                    const float normSnareOnset = ShapeDynamicContrast(peakSnareOnsetRatio * gain * 2.35f, 1.22f);
                    if (normSnareOnset > 0.18f && snareCooldownSec <= 0.0f) {
                        liveSnare = std::max(liveSnare, normSnareOnset);
                        snareCooldownSec = 0.075f;
                    }

                    liveBeat *= std::exp(-13.5f * actualDt);
                    liveSnare *= std::exp(-16.0f * actualDt);
                    if (liveBeat < 0.005f) liveBeat = 0.0f;
                    if (liveSnare < 0.005f) liveSnare = 0.0f;

                    // Run 2048-pt FFT every 2nd 4ms tick (~8 ms = 125 Hz!) for razor-sharp 23.4 Hz spectrum bars
                    if ((++fftTickCounter & 1u) == 0u) {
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
                                bandMag = bandRms * 0.50f + peak * 0.50f;
                            }

                            // Power-law dynamic contrast (NO log1p flattening!)
                            const float linearScaled = bandMag * gain * ws->bandTilt[b] * 2.85f;
                            ws->rawBands[b] = ShapeDynamicContrast(linearScaled, 1.24f);
                        }

                        // Inject zero-lag time-domain sub-bass & kick punch directly into low bars (0..6)
                        // so bass bars react with <4 ms latency while keeping 23.4 Hz spectral separation!
                        ws->rawBands[0] = std::max(ws->rawBands[0], envSub * 0.96f);
                        ws->rawBands[1] = std::max(ws->rawBands[1], envSub * 0.92f);
                        ws->rawBands[2] = std::max(ws->rawBands[2], (envSub * 0.55f + envKick * 0.45f));
                        ws->rawBands[3] = std::max(ws->rawBands[3], envKick * 0.96f);
                        ws->rawBands[4] = std::max(ws->rawBands[4], envKick * 0.92f);
                        ws->rawBands[5] = std::max(ws->rawBands[5], (envKick * 0.50f + envUpper * 0.50f));
                        ws->rawBands[6] = std::max(ws->rawBands[6], envUpper * 0.88f);

                        for (size_t b = 0; b < AudioFrameData::kBandCount; ++b) {
                            const float target = ws->rawBands[b];
                            const float prev = ws->smoothBands[b];
                            // Snappy 78% rise, crisp 28% fall (zero mush!)
                            ws->smoothBands[b] = prev + (target - prev) * ((target > prev) ? 0.78f : 0.28f);
                        }

                        float midAcc = 0.0f;
                        for (size_t b = 9; b < 19; ++b) midAcc += ws->smoothBands[b];
                        const float rawMid = midAcc / 10.0f;

                        float trebAcc = 0.0f;
                        for (size_t b = 19; b < AudioFrameData::kBandCount; ++b) trebAcc += ws->smoothBands[b];
                        const float rawTreble = trebAcc / static_cast<float>(AudioFrameData::kBandCount - 19);

                        envMid    += (rawMid - envMid)       * ((rawMid > envMid)       ? 0.65f : 0.24f);
                        envTreble += (rawTreble - envTreble) * ((rawTreble > envTreble) ? 0.72f : 0.28f);
                    }
                } else {
                    const float decay = std::exp(-12.0f * actualDt);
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
                    capturingKickPeak = false;
                }
            }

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
            latestFrame_.signalPresent = (silenceSec < 1.5f);
            ReleaseSRWLockExclusive(&lock_);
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
