#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace rime {

// Lightweight zero-overhead RAII smart pointer for COM / DirectX interfaces.
template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ComPtr(std::nullptr_t) noexcept : ptr_(nullptr) {}

    explicit ComPtr(T* raw) noexcept : ptr_(raw) {
        if (ptr_) {
            ptr_->AddRef();
        }
    }

    ComPtr(const ComPtr& other) noexcept : ptr_(other.ptr_) {
        if (ptr_) {
            ptr_->AddRef();
        }
    }

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }

    ~ComPtr() noexcept {
        Reset();
    }

    ComPtr& operator=(const ComPtr& other) noexcept {
        if (this != &other) {
            if (other.ptr_) {
                other.ptr_->AddRef();
            }
            Reset();
            ptr_ = other.ptr_;
        }
        return *this;
    }

    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    ComPtr& operator=(std::nullptr_t) noexcept {
        Reset();
        return *this;
    }

    void Reset() noexcept {
        T* temp = ptr_;
        ptr_ = nullptr;
        if (temp) {
            temp->Release();
        }
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** GetAddressOf() noexcept { return &ptr_; }
    T* const* GetAddressOf() const noexcept { return &ptr_; }

    T** ReleaseAndGetAddressOf() noexcept {
        Reset();
        return &ptr_;
    }

    template <typename U>
    HRESULT As(ComPtr<U>* out) const noexcept {
        if (!out) {
            return E_POINTER;
        }
        if (!ptr_) {
            out->Reset();
            return E_NOINTERFACE;
        }
        return ptr_->QueryInterface(__uuidof(U), reinterpret_cast<void**>(out->ReleaseAndGetAddressOf()));
    }

private:
    T* ptr_ = nullptr;
};

// RAII wrapper for Win32 kernel HANDLEs (Mutex, WaitableTimer, Process, File, etc.)
class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE h) noexcept : handle_(h) {}
    ~UniqueHandle() noexcept { Reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    void Reset(HANDLE newHandle = nullptr) noexcept {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = newHandle;
    }

    HANDLE Get() const noexcept { return handle_; }
    explicit operator bool() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle_ = nullptr;
};

// Virtual desktop bounds in physical pixels (handles negative secondary monitor coordinates).
struct VirtualScreenBounds {
    int left = 0;
    int top = 0;
    int width = 1920;
    int height = 1080;

    int Right() const noexcept { return left + width; }
    int Bottom() const noexcept { return top + height; }
};

enum class FramePacingMode : uint32_t {
    Fps30 = 30,
    Fps60 = 60,
    Native = 0
};

enum class WeatherKind : uint8_t {
    Snow = 0,
    Rain = 1,
    Leaves = 2,
    Sakura = 3,
    Embers = 4
};

enum class TargetMode : uint8_t {
    DesktopWide = 0,
    SingleWindow = 1
};

enum class PresetId : uint8_t {
    GentleSnow = 0,
    HeavySnow = 1,
    Blizzard = 2,
    LightRain = 3,
    HeavyStorm = 4,
    AutumnLeaves = 5,
    Sakura = 6,
    NightEmbers = 7,
    Custom = 8
};

enum class TargetWindowStatus : uint8_t {
    NoneSelected = 0,
    Active = 1,
    MinimizedOrHidden = 2,
    Closed = 3
};

enum class AudioVizPosition : uint8_t {
    Off = 0,
    TopLeft = 1,
    TopRight = 2,
    BottomLeft = 3,
    BottomRight = 4
};

enum class AudioVizStyle : uint8_t {
    Bars = 0,
    Wave = 1
};

// Real-time 28-band perceptual frequency spectrum + split time-domain bass & transient metrics.
struct AudioFrameData {
    static constexpr size_t kBandCount = 28;
    std::array<float, kBandCount> bands{};  // 2048-pt FFT log-spaced 28 Hz .. 15 kHz [0..1]
    float subBass = 0.0f;                   // 20 .. 65 Hz deep 808 / sub rumble [0..1]
    float kickBass = 0.0f;                  // 65 .. 135 Hz chest-punch kick band [0..1]
    float upperBass = 0.0f;                 // 135 .. 260 Hz bassline / warm low-mids [0..1]
    float bass = 0.0f;                      // Combined dynamic bass [0..1]
    float mid = 0.0f;                       // 260 .. 2400 Hz vocals / instruments [0..1]
    float treble = 0.0f;                    // 2400 .. 15000 Hz hi-hats / air [0..1]
    float energy = 0.0f;                    // Overall perceptual loudness [0..1]
    float beat = 0.0f;                      // Zero-lag time-domain kick impact (intensity-proportional) [0..1]
    float snare = 0.0f;                     // High-mid / snare / clap transient [0..1]
    uint32_t beatSerial = 0;                // Increments on every distinct kick onset so engine never misses a transient
    float lastBeatStrength = 0.0f;          // Exact peak strength [0..1] of the latest beatSerial onset
    bool signalPresent = false;             // True while audio above silence gate
};

// Complete user-configurable settings persisted to rime.ini and consumed by WeatherEngine.
struct AppSettings {
    WeatherKind kind = WeatherKind::Snow;
    PresetId preset = PresetId::HeavySnow;
    TargetMode targetMode = TargetMode::DesktopWide;

    uint32_t particleCount = 850;      // 50 .. 1500
    float fallSpeed = 1.00f;           // 0.30 .. 2.50
    float windDirection = 0.16f;       // -1.00 .. +1.00
    float gustiness = 0.30f;           // 0.00 .. 1.00
    float particleSize = 1.00f;        // 0.50 .. 1.80
    float particleOpacity = 0.90f;     // 0.25 .. 1.00
    float accumSpeed = 1.00f;          // 0.20 .. 2.50
    float maxPileScale = 1.00f;        // 0.40 .. 1.80

    bool bottomEdgeSnow = true;
    bool cursorWind = true;
    bool autoPauseFullscreen = true;
    bool hideInCapture = false;
    bool rimeFrost = true;
    bool stormLightning = false;
    bool batterySaver = true;
    bool audioReactive = false;
    float audioSensitivity = 1.00f;    // 0.25 .. 2.50
    AudioVizPosition audioVizPos = AudioVizPosition::BottomRight;
    AudioVizStyle audioVizStyle = AudioVizStyle::Bars;
    bool liveWeather = false;
    wchar_t weatherCity[64]{};
    FramePacingMode fpsCap = FramePacingMode::Fps60;

    bool manualPaused = false;
    HWND targetWindow = nullptr;       // Runtime-selected target HWND (not persisted across reboots as raw pointer)

    void ClampRanges() noexcept {
        auto clampFinite = [](float v, float lo, float hi, float fallback) noexcept -> float {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
        };
        particleCount = std::clamp<uint32_t>(particleCount, 50u, 1500u);
        fallSpeed = clampFinite(fallSpeed, 0.30f, 2.50f, 1.00f);
        windDirection = clampFinite(windDirection, -1.00f, 1.00f, 0.16f);
        gustiness = clampFinite(gustiness, 0.00f, 1.00f, 0.30f);
        particleSize = clampFinite(particleSize, 0.50f, 1.80f, 1.00f);
        particleOpacity = clampFinite(particleOpacity, 0.25f, 1.00f, 0.90f);
        accumSpeed = clampFinite(accumSpeed, 0.20f, 2.50f, 1.00f);
        maxPileScale = clampFinite(maxPileScale, 0.40f, 1.80f, 1.00f);
        audioSensitivity = clampFinite(audioSensitivity, 0.25f, 2.50f, 1.00f);
        if (static_cast<uint8_t>(audioVizPos) > static_cast<uint8_t>(AudioVizPosition::BottomRight)) {
            audioVizPos = AudioVizPosition::BottomRight;
        }
        if (audioVizStyle != AudioVizStyle::Bars && audioVizStyle != AudioVizStyle::Wave) {
            audioVizStyle = AudioVizStyle::Bars;
        }
        if (fpsCap != FramePacingMode::Fps30 &&
            fpsCap != FramePacingMode::Fps60 &&
            fpsCap != FramePacingMode::Native) {
            fpsCap = FramePacingMode::Fps60;
        }
    }
};

// Applies one of the 5 built-in presets while preserving non-weather system preferences (FPS, fullscreen pause, etc.).
inline void ApplyPresetToSettings(PresetId preset, AppSettings& s) noexcept {
    s.preset = preset;
    switch (preset) {
        case PresetId::GentleSnow:
            s.kind = WeatherKind::Snow;
            s.stormLightning = false;
            s.particleCount = 380;
            s.fallSpeed = 0.72f;
            s.windDirection = 0.08f;
            s.gustiness = 0.14f;
            s.particleSize = 0.95f;
            s.particleOpacity = 0.84f;
            s.accumSpeed = 0.70f;
            s.maxPileScale = 0.85f;
            break;

        case PresetId::HeavySnow:
            s.kind = WeatherKind::Snow;
            s.stormLightning = false;
            s.particleCount = 920;
            s.fallSpeed = 1.05f;
            s.windDirection = 0.20f;
            s.gustiness = 0.34f;
            s.particleSize = 1.05f;
            s.particleOpacity = 0.92f;
            s.accumSpeed = 1.15f;
            s.maxPileScale = 1.10f;
            break;

        case PresetId::Blizzard:
            s.kind = WeatherKind::Snow;
            s.stormLightning = false;
            s.particleCount = 1420;
            s.fallSpeed = 1.80f;
            s.windDirection = 0.78f;
            s.gustiness = 0.88f;
            s.particleSize = 1.02f;
            s.particleOpacity = 0.96f;
            s.accumSpeed = 1.65f;
            s.maxPileScale = 1.40f;
            break;

        case PresetId::LightRain:
            s.kind = WeatherKind::Rain;
            s.stormLightning = false;
            s.particleCount = 460;
            s.fallSpeed = 1.15f;
            s.windDirection = 0.12f;
            s.gustiness = 0.20f;
            s.particleSize = 0.92f;
            s.particleOpacity = 0.66f;
            break;

        case PresetId::HeavyStorm:
            s.kind = WeatherKind::Rain;
            s.stormLightning = true;
            s.particleCount = 1380;
            s.fallSpeed = 1.95f;
            s.windDirection = 0.66f;
            s.gustiness = 0.92f;
            s.particleSize = 1.22f;
            s.particleOpacity = 0.88f;
            break;

        case PresetId::AutumnLeaves:
            s.kind = WeatherKind::Leaves;
            s.stormLightning = false;
            s.particleCount = 185;
            s.fallSpeed = 0.85f;
            s.windDirection = 0.34f;
            s.gustiness = 0.56f;
            s.particleSize = 1.05f;
            s.particleOpacity = 0.92f;
            break;

        case PresetId::Sakura:
            s.kind = WeatherKind::Sakura;
            s.stormLightning = false;
            s.particleCount = 260;
            s.fallSpeed = 0.72f;
            s.windDirection = 0.28f;
            s.gustiness = 0.44f;
            s.particleSize = 1.00f;
            s.particleOpacity = 0.90f;
            break;

        case PresetId::NightEmbers:
            s.kind = WeatherKind::Embers;
            s.stormLightning = false;
            s.particleCount = 240;
            s.fallSpeed = 0.85f;
            s.windDirection = 0.14f;
            s.gustiness = 0.48f;
            s.particleSize = 1.00f;
            s.particleOpacity = 0.92f;
            break;

        case PresetId::Custom:
        default:
            break;
    }
    s.ClampRanges();
}

// Live runtime telemetry displayed in the Settings Flyout footer.
struct EngineStats {
    uint32_t activeParticles = 0;
    uint32_t activeClumps = 0;
    uint32_t activeSplashes = 0;
    bool hasAnySnowPiles = false;
    bool isMelting = false;
    TargetWindowStatus targetStatus = TargetWindowStatus::NoneSelected;
};

// Selectable visible top-level window entry for the Target Window dropdown.
struct SelectableWindowEntry {
    HWND hwnd = nullptr;
    wchar_t title[96]{};
    wchar_t exeName[48]{};
    wchar_t displayLabel[152]{};
};

// Exposed (non-occluded) horizontal interval [x0, x1) in physical screen coordinates.
struct HorizontalSpan {
    int x0 = 0;
    int x1 = 0;
};

struct SpanList {
    static constexpr size_t kMaxSpans = 16;
    std::array<HorizontalSpan, kMaxSpans> spans{};
    uint32_t count = 0;

    void Clear() noexcept { count = 0; }

    void ResetSingle(int x0, int x1) noexcept {
        if (x1 > x0) {
            spans[0] = {x0, x1};
            count = 1;
        } else {
            count = 0;
        }
    }

    // Subtracts [occ0, occ1) in-place with zero heap allocations.
    void Subtract(int occ0, int occ1) noexcept {
        if (occ1 <= occ0 || count == 0) {
            return;
        }
        std::array<HorizontalSpan, kMaxSpans> next{};
        uint32_t nextCount = 0;

        for (uint32_t i = 0; i < count; ++i) {
            const int a = spans[i].x0;
            const int b = spans[i].x1;

            if (occ1 <= a || occ0 >= b) {
                if (nextCount < kMaxSpans) {
                    next[nextCount++] = {a, b};
                }
            } else {
                if (occ0 > a && nextCount < kMaxSpans) {
                    next[nextCount++] = {a, occ0};
                }
                if (occ1 < b && nextCount < kMaxSpans) {
                    next[nextCount++] = {occ1, b};
                }
            }
        }

        spans = next;
        count = nextCount;
    }

    bool Contains(int x) const noexcept {
        for (uint32_t i = 0; i < count; ++i) {
            if (x >= spans[i].x0 && x < spans[i].x1) {
                return true;
            }
        }
        return false;
    }

    bool Equals(const SpanList& other) const noexcept {
        if (count != other.count) {
            return false;
        }
        for (uint32_t i = 0; i < count; ++i) {
            if (spans[i].x0 != other.spans[i].x0 || spans[i].x1 != other.spans[i].x1) {
                return false;
            }
        }
        return true;
    }
};

struct TrackedSurface {
    HWND hwnd = nullptr;
    RECT bounds{0, 0, 0, 0};
    SpanList topExposed{};
    SpanList bottomExposed{};
    bool isDesktopFloor = false;
};

enum class WindowDiffType : uint8_t {
    Moved = 0,
    Resized = 1,
    Vanished = 2
};

struct WindowEventDiff {
    WindowDiffType type = WindowDiffType::Moved;
    HWND hwnd = nullptr;
    RECT oldBounds{0, 0, 0, 0};
    RECT newBounds{0, 0, 0, 0};
    int dx = 0;
    int dy = 0;
};

}  // namespace rime
