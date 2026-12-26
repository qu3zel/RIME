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
    Embers = 4,
    Starfall = 5,
    Aurora = 6,
    Fireflies = 7,
    Dandelion = 8,
    Bokeh = 9
};

enum class TargetMode : uint8_t {
    DesktopWide = 0,
    SingleWindow = 1,
    DesktopOnly = 2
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
    Starfall = 8,
    Aurora = 9,
    Fireflies = 10,
    Dandelion = 11,
    LoFiBokeh = 12,
    UserSlot1 = 13,
    UserSlot2 = 14,
    Custom = 15
};

enum class ThemePalette : uint8_t {
    Default = 0,
    WindowsAccent = 1,
    Glacier = 2,
    CyberNeon = 3,
    BloodMoon = 4,
    Gold = 5,
    WallpaperAdaptive = 6
};

// Curated full-package signature Mood Scenes (Weather + Diorama + Ambient DSP Mix + Theme + FX).
enum class MoodSceneId : uint8_t {
    TokyoRain = 0,
    AlpineStudy = 1,
    KyotoSpring = 2,
    NordicAurora = 3,
    MidnightCafe = 4,
    CoastalStorm = 5,
    Count = 6
};

enum class AudioProfile : uint8_t {
    Balanced = 0,
    BassFocus = 1,
    Chill = 2
};

enum class AppRuleAction : uint8_t {
    None = 0,
    Pause = 1,
    Gentle = 2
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
    Wave = 1,
    EdgeGlow = 2
};

enum class AmbientSoundMode : uint8_t {
    Auto = 0,
    Rain = 1,
    Fireplace = 2,
    Wind = 3,
    Crickets = 4,
    Mixer = 5,
    Ocean = 6,
    FocusNoise = 7
};

// Wallpaper-Engine-style behavior when another external application plays audio (Spotify, YouTube, Games, Discord).
enum class AmbientDuckMode : uint8_t {
    Keep = 0,   // Keep playing at 100% volume alongside other audio
    Lower = 1,  // Smoothly duck to ~22% volume while other apps play audio (default)
    Mute = 2    // Smoothly mute to 0% while other apps play audio
};

enum class DesktopWidgetPos : uint8_t {
    TopLeft = 0,
    TopCenter = 1,
    TopRight = 2,
    BottomLeft = 3
};

enum class DesktopWidgetStyle : uint8_t {
    Editorial = 0,
    Compact = 1,
    Minimal = 2
};

enum class PomodoroPreset : uint8_t {
    Classic25_5 = 0,
    Deep50_10 = 1,
    Sprint15_3 = 2,
    Custom = 3
};

enum class PomodoroPhase : uint8_t {
    Focus = 0,
    ShortBreak = 1,
    LongBreak = 2
};

struct PomodoroDurations {
    int focusSec = 1500;
    int shortBreakSec = 300;
    int longBreakSec = 900;
};

inline PomodoroDurations GetPomodoroDurations(
    PomodoroPreset preset,
    int customFocusMin = 45,
    int customBreakMin = 10) noexcept {
    switch (preset) {
        case PomodoroPreset::Deep50_10:  return {3000, 600, 1200};
        case PomodoroPreset::Sprint15_3: return {900, 180, 600};
        case PomodoroPreset::Custom: {
            const int fMin = std::clamp(customFocusMin, 5, 120);
            const int bMin = std::clamp(customBreakMin, 1, 30);
            return {fMin * 60, bMin * 60, std::clamp(bMin * 2, 5, 45) * 60};
        }
        case PomodoroPreset::Classic25_5:
        default:                         return {1500, 300, 900};
    }
}

// Exact Howard Hinnant civil-date serial day calculation (immune to month/leap-year edge cases).
inline int64_t CivilDaysFromYmd(uint32_t ymd) noexcept {
    const int y0 = static_cast<int>(ymd / 10000u);
    const int m0 = static_cast<int>((ymd / 100u) % 100u);
    const int d0 = static_cast<int>(ymd % 100u);
    if (y0 < 2000 || y0 > 2199 || m0 < 1 || m0 > 12 || d0 < 1) {
        return -1;
    }
    static constexpr int kDaysInMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool isLeap = ((y0 % 4 == 0) && (y0 % 100 != 0)) || (y0 % 400 == 0);
    const int maxDay = (m0 == 2 && isLeap) ? 29 : kDaysInMonth[m0 - 1];
    if (d0 > maxDay) {
        return -1;
    }
    const int y = y0 - (m0 <= 2 ? 1 : 0);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(m0 + (m0 > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d0) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return static_cast<int64_t>(era) * 146097LL + static_cast<int64_t>(doe) - 719468LL;
}

inline uint32_t QueryTodayYmd() noexcept {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return static_cast<uint32_t>(st.wYear) * 10000u +
           static_cast<uint32_t>(st.wMonth) * 100u +
           static_cast<uint32_t>(st.wDay);
}

struct PomodoroState {
    bool active = false;
    bool paused = false;
    bool zenFullscreen = false;
    PomodoroPhase phase = PomodoroPhase::Focus;
    int remainingSec = 1500;
    int totalSec = 1500;
    int completedSessions = 0;  // 0..4 cycle
};

struct MediaNowPlaying {
    bool hasSession = false;
    bool playing = false;
    wchar_t title[96]{};
    wchar_t artist[64]{};
};

enum class UiLanguage : uint8_t {
    Auto = 0,
    English = 1,
    Turkish = 2
};

enum class UiThemeMode : uint8_t {
    Auto = 0,
    Dark = 1,
    Light = 2
};

enum class DioramaScene : uint8_t {
    Off = 0,
    Auto = 1,
    Campfire = 2,
    WinterCabin = 3,
    RainyLamp = 4,
    SakuraShrine = 5,
    Stargazer = 6,
    RamenStall = 7,
    CoffeeWindow = 8,
    Lighthouse = 9
};

enum class DioramaPosition : uint8_t {
    BottomLeft = 0,
    BottomCenter = 1,
    BottomRight = 2
};

struct UserPresetSlot {
    bool valid = false;
    bool hasFullScene = false;  // Backwards-compatible flag for v1.4+ full-scene saves
    WeatherKind kind = WeatherKind::Snow;
    uint32_t particleCount = 850;
    float fallSpeed = 1.00f;
    float windDirection = 0.16f;
    float gustiness = 0.30f;
    float particleSize = 1.00f;
    float particleOpacity = 0.90f;
    float accumSpeed = 1.00f;
    float maxPileScale = 1.00f;
    bool stormLightning = false;
    bool rimeFrost = true;
    bool icicles = true;
    bool windowDroplets = true;
    bool dayNightTint = false;
    ThemePalette themePalette = ThemePalette::Default;
    DioramaScene dioramaScene = DioramaScene::Auto;
    AmbientSoundMode ambientMode = AmbientSoundMode::Auto;
    float mixRain = 0.70f;
    float mixFire = 0.40f;
    float mixWind = 0.25f;
    float mixCrickets = 0.00f;
    float mixOcean = 0.00f;
    float mixFocus = 0.00f;
};

struct MonitorBoundsEntry {
    RECT monitorRect{0, 0, 1920, 1080};
    RECT workRect{0, 0, 1920, 1040};
    int floorY = 1040;
    bool isPrimary = false;
};

inline uint32_t ResolveThemeAccentRgb(
    ThemePalette palette,
    uint32_t winAccentRgb,
    uint32_t wallpaperAccentRgb = 0x7DD3FCu) noexcept {
    switch (palette) {
        case ThemePalette::WindowsAccent:
            return (winAccentRgb != 0u) ? (winAccentRgb & 0x00FFFFFFu) : 0x7DD3FCu;
        case ThemePalette::WallpaperAdaptive:
            return (wallpaperAccentRgb != 0u) ? (wallpaperAccentRgb & 0x00FFFFFFu) : 0x7DD3FCu;
        case ThemePalette::Glacier:
            return 0x67E8F9u;
        case ThemePalette::CyberNeon:
            return 0xE879F9u;
        case ThemePalette::BloodMoon:
            return 0xFB7185u;
        case ThemePalette::Gold:
            return 0xFCD34Du;
        case ThemePalette::Default:
        default:
            return 0x7DD3FCu;
    }
}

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

// Zero-asset procedural one-shot sound effects (synthesized in pure C++17 DSP via WASAPI).
enum class SfxEvent : uint8_t {
    None = 0,
    IcicleSnap = 1,     // Crisp crystalline ice shard break
    WaterPlink = 2,     // Soft water droplet ripple / rain puddle splash
    FrostChime = 3,     // Delicate frosty / sakura / starfall click chime
    MeltThaw = 4,       // Warm airy thaw shimmer on Melt & Clear
    PomodoroTick = 5,   // Minimalist soft wooden/mechanical focus toggle click
    CampfirePoke = 6,   // Warm hearth ember burst / candle flare
    PuppyYip = 7,       // Cute playful soft puppy yip (Campfire dog easter egg)
    CatPurr = 8,        // Cozy gentle cat trill / purr (Coffee / Lamp / Sakura / Ramen cat)
    MugClink = 9,       // Warm ceramic mug clink (Coffee Window)
    SteamHiss = 10,     // Soft hot-steam puff (Ramen bowl / Cabin chimney)
    WindBell = 11,      // Japanese furin temple wind-chime (Sakura Shrine)
    StarSparkle = 12,   // Dreamy harmonic arpeggio (Stargazer shooting star / telescope)
    Foghorn = 13,       // Warm distant coastal lighthouse horn (Lighthouse beacon)
    SnowCrunch = 14,    // Tactile crisp snow crunch (Winter Cabin snowman / snowy pine)
    LightSwitch = 15,   // Subtle cozy cabin / cottage / tent light click
    FrostBrush = 16     // Soft crystalline ice-brush shimmer on corner frost wipe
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
    bool icicles = true;
    bool windowDroplets = true;
    bool dayNightTint = false;
    bool clickRipple = true;
    bool typingBreeze = false;
    bool stormLightning = false;
    bool batterySaver = true;
    bool globalHotkeys = true;
    bool autoCyclePresets = false;
    bool perAppRules = true;
    bool audioReactive = false;
    AudioProfile audioProfile = AudioProfile::Balanced;
    float audioSensitivity = 1.00f;    // 0.25 .. 2.50
    AudioVizPosition audioVizPos = AudioVizPosition::BottomRight;
    AudioVizStyle audioVizStyle = AudioVizStyle::Bars;
    bool ambientSound = false;
    AmbientSoundMode ambientSoundMode = AmbientSoundMode::Auto;
    float ambientSoundVolume = 0.35f;  // 0.05 .. 1.00
    float ambientMixRain = 0.70f;      // 0.00 .. 1.00 (used in Mixer mode)
    float ambientMixFire = 0.40f;      // 0.00 .. 1.00
    float ambientMixWind = 0.25f;      // 0.00 .. 1.00
    float ambientMixCrickets = 0.00f;  // 0.00 .. 1.00
    float ambientMixOcean = 0.00f;     // 0.00 .. 1.00 (Coastal surf waves)
    float ambientMixFocus = 0.00f;     // 0.00 .. 1.00 (Warm brown/pink Lo-Fi focus bed)
    bool ambientChime = true;          // Soft procedural wind chime on Pomodoro completion
    bool interactiveSfx = true;        // Master switch for all interactive SFX
    bool sfxFrostWipe = false;         // Optional: corner frost / rain-mist cursor wipe sound
    bool sfxIcicleSnap = false;        // Optional: hanging icicle cursor break sound
    bool sfxClickRipple = false;       // Optional: desktop click shockwave ripple chime
    bool sfxDiorama = true;            // Optional: pixel-art diorama / companion click sounds
    bool sfxUiFeedback = true;         // Optional: UI, scene switch, melt & focus button clicks
    AmbientDuckMode ambientDuckMode = AmbientDuckMode::Lower;  // Auto-duck Rime audio when other apps play audio

    bool desktopWidget = false;        // Desktop-only minimal Clock / Weather / Now Playing card
    bool widgetShowClock = true;
    bool widgetShowMedia = true;
    DesktopWidgetPos widgetPos = DesktopWidgetPos::TopLeft;
    DesktopWidgetStyle widgetStyle = DesktopWidgetStyle::Editorial;

    bool scheduleEnabled = false;      // Automatic Day/Night atmosphere schedule
    int32_t scheduleDayHour = 7;       // 0 .. 23
    int32_t scheduleNightHour = 20;    // 0 .. 23
    PresetId scheduleDayPreset = PresetId::Sakura;
    PresetId scheduleNightPreset = PresetId::Fireflies;

    PomodoroPreset pomodoroPreset = PomodoroPreset::Classic25_5;
    int32_t pomoCustomFocusMin = 45;   // 5 .. 120 (used in PomodoroPreset::Custom)
    int32_t pomoCustomBreakMin = 10;   // 1 .. 30  (used in PomodoroPreset::Custom)
    bool pomoBreakAtmosphere = true;   // Auto-switch to calm break vibe and restore on Focus resume
    bool zenDimWallpaper = true;       // Softly dim desktop wallpaper in Fullscreen Zen mode
    bool zenAutoAmbient = true;        // Auto-enable cozy Fireplace / Ambient Sound while focusing
    bool zenShowDiorama = true;        // Show active pixel-art diorama in Fullscreen Zen mode
    bool zenBreathingPacer = true;     // Serene 4-4-4-4 box breathing halo during Zen Break phases

    // 100% local Focus Studio telemetry (zero cloud, persisted in rime.ini)
    uint32_t focusTotalMinutes = 0;
    uint32_t focusTodayMinutes = 0;
    uint32_t focusSessionsToday = 0;
    uint32_t focusStreakDays = 0;
    uint32_t focusLastDayYmd = 0;      // YYYYMMDD of last completed focus session

    DioramaScene dioramaScene = DioramaScene::Auto;
    DioramaPosition dioramaPos = DioramaPosition::BottomLeft;
    uint32_t dioramaScale = 3;         // 2 = Small (192x128), 3 = Medium (288x192), 4 = Large (384x256)
    float dioramaOffsetX = 0.0f;       // -1.00 .. +1.00 fine horizontal nudge along the taskbar
    ThemePalette themePalette = ThemePalette::Default;
    int32_t monitorIndex = -1;         // -1 = All Monitors, 0 = Primary Only, 1..4 = Specific Monitor
    bool liveWeather = false;
    wchar_t weatherCity[64]{};
    wchar_t appPauseExes[256]{};       // Comma-separated exe names that auto-pause Rime (0% GPU/CPU)
    wchar_t appGentleExes[256]{};      // Comma-separated exe names that auto-throttle to light mode
    std::array<UserPresetSlot, 2> userPresets{};
    FramePacingMode fpsCap = FramePacingMode::Native;
    UiLanguage uiLanguage = UiLanguage::Auto;
    UiThemeMode uiTheme = UiThemeMode::Auto;

    bool manualPaused = false;
    HWND targetWindow = nullptr;       // Runtime-selected target HWND (not persisted across reboots as raw pointer)
    wchar_t targetWindowExe[64]{};     // Auto-reconnect target window by exe name when relaunched

    bool AnyInteractiveSfxEnabled() const noexcept {
        return interactiveSfx && (sfxFrostWipe || sfxIcicleSnap || sfxClickRipple || sfxDiorama || sfxUiFeedback);
    }

    void ClampRanges() noexcept {
        auto clampFinite = [](float v, float lo, float hi, float fallback) noexcept -> float {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
        };
        if (static_cast<uint8_t>(kind) > static_cast<uint8_t>(WeatherKind::Bokeh)) {
            kind = WeatherKind::Snow;
        }
        if (static_cast<uint8_t>(preset) > static_cast<uint8_t>(PresetId::Custom)) {
            preset = PresetId::Custom;
        }
        particleCount = std::clamp<uint32_t>(particleCount, 50u, 1500u);
        fallSpeed = clampFinite(fallSpeed, 0.30f, 2.50f, 1.00f);
        windDirection = clampFinite(windDirection, -1.00f, 1.00f, 0.16f);
        gustiness = clampFinite(gustiness, 0.00f, 1.00f, 0.30f);
        particleSize = clampFinite(particleSize, 0.50f, 1.80f, 1.00f);
        particleOpacity = clampFinite(particleOpacity, 0.25f, 1.00f, 0.90f);
        accumSpeed = clampFinite(accumSpeed, 0.20f, 2.50f, 1.00f);
        maxPileScale = clampFinite(maxPileScale, 0.40f, 1.80f, 1.00f);
        audioSensitivity = clampFinite(audioSensitivity, 0.25f, 2.50f, 1.00f);
        ambientSoundVolume = clampFinite(ambientSoundVolume, 0.05f, 1.00f, 0.35f);
        ambientMixRain = clampFinite(ambientMixRain, 0.00f, 1.00f, 0.70f);
        ambientMixFire = clampFinite(ambientMixFire, 0.00f, 1.00f, 0.40f);
        ambientMixWind = clampFinite(ambientMixWind, 0.00f, 1.00f, 0.25f);
        ambientMixCrickets = clampFinite(ambientMixCrickets, 0.00f, 1.00f, 0.00f);
        ambientMixOcean = clampFinite(ambientMixOcean, 0.00f, 1.00f, 0.00f);
        ambientMixFocus = clampFinite(ambientMixFocus, 0.00f, 1.00f, 0.00f);
        if (static_cast<uint8_t>(ambientSoundMode) > static_cast<uint8_t>(AmbientSoundMode::FocusNoise)) {
            ambientSoundMode = AmbientSoundMode::Auto;
        }
        if (static_cast<uint8_t>(ambientDuckMode) > static_cast<uint8_t>(AmbientDuckMode::Mute)) {
            ambientDuckMode = AmbientDuckMode::Lower;
        }
        if (static_cast<uint8_t>(widgetPos) > static_cast<uint8_t>(DesktopWidgetPos::BottomLeft)) {
            widgetPos = DesktopWidgetPos::TopLeft;
        }
        if (static_cast<uint8_t>(widgetStyle) > static_cast<uint8_t>(DesktopWidgetStyle::Minimal)) {
            widgetStyle = DesktopWidgetStyle::Editorial;
        }
        scheduleDayHour = std::clamp<int32_t>(scheduleDayHour, 0, 23);
        scheduleNightHour = std::clamp<int32_t>(scheduleNightHour, 0, 23);
        if (static_cast<uint8_t>(scheduleDayPreset) > static_cast<uint8_t>(PresetId::LoFiBokeh)) {
            scheduleDayPreset = PresetId::Sakura;
        }
        if (static_cast<uint8_t>(scheduleNightPreset) > static_cast<uint8_t>(PresetId::LoFiBokeh)) {
            scheduleNightPreset = PresetId::Fireflies;
        }
        if (static_cast<uint8_t>(pomodoroPreset) > static_cast<uint8_t>(PomodoroPreset::Custom)) {
            pomodoroPreset = PomodoroPreset::Classic25_5;
        }
        pomoCustomFocusMin = std::clamp<int32_t>(pomoCustomFocusMin, 5, 120);
        pomoCustomBreakMin = std::clamp<int32_t>(pomoCustomBreakMin, 1, 30);
        if (focusTotalMinutes > 10000000u) focusTotalMinutes = 10000000u;
        if (focusTodayMinutes > 1440u) focusTodayMinutes = 1440u;
        if (focusSessionsToday > 200u) focusSessionsToday = 200u;
        if (focusStreakDays > 36500u) focusStreakDays = 36500u;
        if (static_cast<uint8_t>(audioProfile) > static_cast<uint8_t>(AudioProfile::Chill)) {
            audioProfile = AudioProfile::Balanced;
        }
        if (static_cast<uint8_t>(audioVizPos) > static_cast<uint8_t>(AudioVizPosition::BottomRight)) {
            audioVizPos = AudioVizPosition::BottomRight;
        }
        if (static_cast<uint8_t>(audioVizStyle) > static_cast<uint8_t>(AudioVizStyle::EdgeGlow)) {
            audioVizStyle = AudioVizStyle::Bars;
        }
        if (static_cast<uint8_t>(dioramaScene) > static_cast<uint8_t>(DioramaScene::Lighthouse)) {
            dioramaScene = DioramaScene::Auto;
        }
        if (static_cast<uint8_t>(dioramaPos) > static_cast<uint8_t>(DioramaPosition::BottomRight)) {
            dioramaPos = DioramaPosition::BottomLeft;
        }
        dioramaScale = std::clamp<uint32_t>(dioramaScale, 2u, 4u);
        dioramaOffsetX = clampFinite(dioramaOffsetX, -1.00f, 1.00f, 0.00f);
        if (static_cast<uint8_t>(themePalette) > static_cast<uint8_t>(ThemePalette::WallpaperAdaptive)) {
            themePalette = ThemePalette::Default;
        }
        monitorIndex = std::clamp<int32_t>(monitorIndex, -1, 4);
        if (targetMode != TargetMode::DesktopWide &&
            targetMode != TargetMode::SingleWindow &&
            targetMode != TargetMode::DesktopOnly) {
            targetMode = TargetMode::DesktopWide;
        }
        if (fpsCap != FramePacingMode::Fps30 &&
            fpsCap != FramePacingMode::Fps60 &&
            fpsCap != FramePacingMode::Native) {
            fpsCap = FramePacingMode::Native;
        }
        if (static_cast<uint8_t>(uiLanguage) > static_cast<uint8_t>(UiLanguage::Turkish)) {
            uiLanguage = UiLanguage::Auto;
        }
        if (static_cast<uint8_t>(uiTheme) > static_cast<uint8_t>(UiThemeMode::Light)) {
            uiTheme = UiThemeMode::Auto;
        }
        for (auto& up : userPresets) {
            if (static_cast<uint8_t>(up.kind) > static_cast<uint8_t>(WeatherKind::Bokeh)) {
                up.kind = WeatherKind::Snow;
            }
            up.particleCount = std::clamp<uint32_t>(up.particleCount, 50u, 1500u);
            up.fallSpeed = clampFinite(up.fallSpeed, 0.30f, 2.50f, 1.00f);
            up.windDirection = clampFinite(up.windDirection, -1.00f, 1.00f, 0.16f);
            up.gustiness = clampFinite(up.gustiness, 0.00f, 1.00f, 0.30f);
            up.particleSize = clampFinite(up.particleSize, 0.50f, 1.80f, 1.00f);
            up.particleOpacity = clampFinite(up.particleOpacity, 0.25f, 1.00f, 0.90f);
            up.accumSpeed = clampFinite(up.accumSpeed, 0.20f, 2.50f, 1.00f);
            up.maxPileScale = clampFinite(up.maxPileScale, 0.40f, 1.80f, 1.00f);
            if (static_cast<uint8_t>(up.themePalette) > static_cast<uint8_t>(ThemePalette::WallpaperAdaptive)) {
                up.themePalette = ThemePalette::Default;
            }
            if (static_cast<uint8_t>(up.dioramaScene) > static_cast<uint8_t>(DioramaScene::Lighthouse)) {
                up.dioramaScene = DioramaScene::Auto;
            }
            if (static_cast<uint8_t>(up.ambientMode) > static_cast<uint8_t>(AmbientSoundMode::FocusNoise)) {
                up.ambientMode = AmbientSoundMode::Auto;
            }
            up.mixRain = clampFinite(up.mixRain, 0.00f, 1.00f, 0.70f);
            up.mixFire = clampFinite(up.mixFire, 0.00f, 1.00f, 0.40f);
            up.mixWind = clampFinite(up.mixWind, 0.00f, 1.00f, 0.25f);
            up.mixCrickets = clampFinite(up.mixCrickets, 0.00f, 1.00f, 0.00f);
            up.mixOcean = clampFinite(up.mixOcean, 0.00f, 1.00f, 0.00f);
            up.mixFocus = clampFinite(up.mixFocus, 0.00f, 1.00f, 0.00f);
        }
    }
};

// Updates local daily focus minutes & consecutive-day streak cleanly on Pomodoro focus completion.
inline void RecordCompletedFocusSession(AppSettings& s, uint32_t completedMinutes, uint32_t todayYmd) noexcept {
    if (completedMinutes == 0u || todayYmd == 0u) {
        return;
    }
    const int64_t todaySerial = CivilDaysFromYmd(todayYmd);
    const int64_t prevSerial = CivilDaysFromYmd(s.focusLastDayYmd);
    if (todaySerial < 0) {
        return;
    }
    if (s.focusLastDayYmd == todayYmd) {
        s.focusTodayMinutes += completedMinutes;
        ++s.focusSessionsToday;
        if (s.focusStreakDays == 0u) s.focusStreakDays = 1u;
    } else {
        s.focusTodayMinutes = completedMinutes;
        s.focusSessionsToday = 1u;
        if (prevSerial >= 0 && (todaySerial - prevSerial) == 1LL) {
            ++s.focusStreakDays;
        } else {
            s.focusStreakDays = 1u;
        }
        s.focusLastDayYmd = todayYmd;
    }
    s.focusTotalMinutes += completedMinutes;
    s.ClampRanges();
}

// Normalizes today's focus counters if a new calendar day has started (preserving streak if yesterday was active).
inline void RefreshFocusStatsForDate(AppSettings& s, uint32_t todayYmd) noexcept {
    if (s.focusLastDayYmd == 0u || s.focusLastDayYmd == todayYmd) {
        return;
    }
    const int64_t todaySerial = CivilDaysFromYmd(todayYmd);
    const int64_t prevSerial = CivilDaysFromYmd(s.focusLastDayYmd);
    if (todaySerial < 0 || prevSerial < 0) {
        return;
    }
    if (todaySerial > prevSerial) {
        s.focusTodayMinutes = 0u;
        s.focusSessionsToday = 0u;
        if ((todaySerial - prevSerial) > 1LL) {
            s.focusStreakDays = 0u;
        }
    }
}

// Saves current full weather & scene atmosphere parameters into User Preset Slot 0 or 1.
inline void SaveCurrentToUserPreset(AppSettings& s, int slotIndex) noexcept {
    if (slotIndex < 0 || slotIndex >= static_cast<int>(s.userPresets.size())) {
        return;
    }
    UserPresetSlot& dst = s.userPresets[static_cast<size_t>(slotIndex)];
    dst.valid = true;
    dst.hasFullScene = true;
    dst.kind = s.kind;
    dst.particleCount = s.particleCount;
    dst.fallSpeed = s.fallSpeed;
    dst.windDirection = s.windDirection;
    dst.gustiness = s.gustiness;
    dst.particleSize = s.particleSize;
    dst.particleOpacity = s.particleOpacity;
    dst.accumSpeed = s.accumSpeed;
    dst.maxPileScale = s.maxPileScale;
    dst.stormLightning = s.stormLightning;
    dst.rimeFrost = s.rimeFrost;
    dst.icicles = s.icicles;
    dst.windowDroplets = s.windowDroplets;
    dst.dayNightTint = s.dayNightTint;
    dst.themePalette = s.themePalette;
    dst.dioramaScene = s.dioramaScene;
    dst.ambientMode = s.ambientSoundMode;
    dst.mixRain = s.ambientMixRain;
    dst.mixFire = s.ambientMixFire;
    dst.mixWind = s.ambientMixWind;
    dst.mixCrickets = s.ambientMixCrickets;
    dst.mixOcean = s.ambientMixOcean;
    dst.mixFocus = s.ambientMixFocus;
    s.preset = (slotIndex == 0) ? PresetId::UserSlot1 : PresetId::UserSlot2;
}

// Applies one of the 5 built-in presets while preserving non-weather system preferences (FPS, fullscreen pause, etc.).
inline void ApplyPresetToSettings(PresetId preset, AppSettings& s) noexcept {
    const PresetId prevPreset = s.preset;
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

        case PresetId::Starfall:
            s.kind = WeatherKind::Starfall;
            s.stormLightning = false;
            s.particleCount = 260;
            s.fallSpeed = 0.95f;
            s.windDirection = 0.22f;
            s.gustiness = 0.35f;
            s.particleSize = 1.00f;
            s.particleOpacity = 0.92f;
            break;

        case PresetId::Aurora:
            s.kind = WeatherKind::Aurora;
            s.stormLightning = false;
            s.particleCount = 160;
            s.fallSpeed = 0.78f;
            s.windDirection = 0.25f;
            s.gustiness = 0.50f;
            s.particleSize = 1.00f;
            s.particleOpacity = 0.88f;
            break;

        case PresetId::Fireflies:
            s.kind = WeatherKind::Fireflies;
            s.stormLightning = false;
            s.particleCount = 135;
            s.fallSpeed = 0.65f;
            s.windDirection = 0.08f;
            s.gustiness = 0.28f;
            s.particleSize = 1.05f;
            s.particleOpacity = 0.90f;
            break;

        case PresetId::Dandelion:
            s.kind = WeatherKind::Dandelion;
            s.stormLightning = false;
            s.particleCount = 130;
            s.fallSpeed = 0.58f;
            s.windDirection = 0.26f;
            s.gustiness = 0.44f;
            s.particleSize = 1.08f;
            s.particleOpacity = 0.88f;
            break;

        case PresetId::LoFiBokeh:
            s.kind = WeatherKind::Bokeh;
            s.stormLightning = false;
            s.particleCount = 75;
            s.fallSpeed = 0.52f;
            s.windDirection = 0.06f;
            s.gustiness = 0.18f;
            s.particleSize = 1.15f;
            s.particleOpacity = 0.66f;
            break;

        case PresetId::UserSlot1:
        case PresetId::UserSlot2: {
            const size_t idx = (preset == PresetId::UserSlot1) ? 0u : 1u;
            const UserPresetSlot& up = s.userPresets[idx];
            if (!up.valid) {
                s.preset = prevPreset;
                return;
            }
            s.preset = preset;
            s.kind = up.kind;
            s.particleCount = up.particleCount;
            s.fallSpeed = up.fallSpeed;
            s.windDirection = up.windDirection;
            s.gustiness = up.gustiness;
            s.particleSize = up.particleSize;
            s.particleOpacity = up.particleOpacity;
            s.accumSpeed = up.accumSpeed;
            s.maxPileScale = up.maxPileScale;
            s.stormLightning = up.stormLightning;
            s.rimeFrost = up.rimeFrost;
            s.icicles = up.icicles;
            s.windowDroplets = up.windowDroplets;
            if (up.hasFullScene) {
                s.dayNightTint = up.dayNightTint;
                s.themePalette = up.themePalette;
                s.dioramaScene = up.dioramaScene;
                s.ambientSoundMode = up.ambientMode;
                s.ambientMixRain = up.mixRain;
                s.ambientMixFire = up.mixFire;
                s.ambientMixWind = up.mixWind;
                s.ambientMixCrickets = up.mixCrickets;
                s.ambientMixOcean = up.mixOcean;
                s.ambientMixFocus = up.mixFocus;
            }
            break;
        }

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
