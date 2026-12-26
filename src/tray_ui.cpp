#include "tray_ui.h"
#include "config.h"
#include "i18n.h"
#include "resource.h"
#include "scene_codec.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace rime {

namespace {
constexpr wchar_t kTrayHostClass[] = L"RimeTrayHostWindowClass";
constexpr wchar_t kFlyoutClass[] = L"RimeSettingsFlyoutWindowClass";

constexpr UINT kWmTrayCallback = WM_APP + 1;
constexpr UINT kTrayIconId = 1001;

constexpr int kHotkeyPauseResume       = 101;
constexpr int kHotkeyMeltSnow          = 102;
constexpr int kHotkeyNextPreset        = 103;
constexpr int kHotkeyToggleDesktopOnly = 104;

constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpRound = 2;
constexpr DWORD kDwmwaSystemBackdropType = 38;
constexpr DWORD kDwmsbtTransientWindow = 3;  // Windows 11 native Acrylic translucent backdrop

// Context menu command IDs
constexpr UINT_PTR kCmdPauseResume        = 2001;
constexpr UINT_PTR kCmdModeDesktop        = 2010;
constexpr UINT_PTR kCmdModeTarget         = 2011;
constexpr UINT_PTR kCmdModeDesktopOnly    = 2012;
constexpr UINT_PTR kCmdPresetGentleSnow   = 2020;
constexpr UINT_PTR kCmdPresetHeavySnow    = 2021;
constexpr UINT_PTR kCmdPresetBlizzard     = 2022;
constexpr UINT_PTR kCmdPresetLightRain    = 2023;
constexpr UINT_PTR kCmdPresetHeavyStorm   = 2024;
constexpr UINT_PTR kCmdPresetLeaves       = 2025;
constexpr UINT_PTR kCmdPresetSakura       = 2026;
constexpr UINT_PTR kCmdPresetEmbers       = 2027;
constexpr UINT_PTR kCmdPresetStarfall     = 2028;
constexpr UINT_PTR kCmdPresetAurora       = 2029;
constexpr UINT_PTR kCmdMeltSnow           = 2030;
constexpr UINT_PTR kCmdPresetFireflies    = 2031;
constexpr UINT_PTR kCmdPresetDandelion    = 2032;
constexpr UINT_PTR kCmdPresetBokeh        = 2033;
constexpr UINT_PTR kCmdToggleFullscreen   = 2040;
constexpr UINT_PTR kCmdToggleCursorWind   = 2041;
constexpr UINT_PTR kCmdToggleHideCapture  = 2042;
constexpr UINT_PTR kCmdToggleRimeFrost    = 2043;
constexpr UINT_PTR kCmdToggleLightning    = 2044;
constexpr UINT_PTR kCmdToggleAudioSync    = 2045;
constexpr UINT_PTR kCmdToggleLiveWeather  = 2046;
constexpr UINT_PTR kCmdToggleBatterySaver = 2047;
constexpr UINT_PTR kCmdToggleStartWindows = 2048;
constexpr UINT_PTR kCmdToggleIcicles      = 2049;
constexpr UINT_PTR kCmdToggleAmbientSound = 2051;
constexpr UINT_PTR kCmdToggleDesktopWidget= 2052;
constexpr UINT_PTR kCmdZenFullscreen      = 2053;
constexpr UINT_PTR kCmdOpenSettings       = 2050;
constexpr UINT_PTR kCmdVizOff             = 2060;
constexpr UINT_PTR kCmdVizTopLeft         = 2061;
constexpr UINT_PTR kCmdVizTopRight        = 2062;
constexpr UINT_PTR kCmdVizBottomLeft      = 2063;
constexpr UINT_PTR kCmdVizBottomRight     = 2064;
constexpr UINT_PTR kCmdVizStyleBars       = 2065;
constexpr UINT_PTR kCmdVizStyleWave       = 2066;
constexpr UINT_PTR kCmdVizStyleEdgeGlow   = 2067;
constexpr UINT_PTR kCmdDioramaOff         = 2070;
constexpr UINT_PTR kCmdDioramaAuto        = 2071;
constexpr UINT_PTR kCmdDioramaCampfire    = 2072;
constexpr UINT_PTR kCmdDioramaCabin       = 2073;
constexpr UINT_PTR kCmdDioramaLamp        = 2074;
constexpr UINT_PTR kCmdDioramaSakura      = 2075;
constexpr UINT_PTR kCmdDioramaStargazer   = 2076;
constexpr UINT_PTR kCmdDioramaRamen       = 2077;
constexpr UINT_PTR kCmdDioramaCoffee      = 2081;
constexpr UINT_PTR kCmdDioramaLighthouse  = 2082;
constexpr UINT_PTR kCmdDioramaPosLeft     = 2078;
constexpr UINT_PTR kCmdDioramaPosCenter   = 2079;
constexpr UINT_PTR kCmdDioramaPosRight    = 2080;
constexpr UINT_PTR kCmdExit               = 2099;

// Warm Nordic Obsidian & Windows 11 Fluent 2 Neutral Palette (replaces harsh cyan-slate grids)
D2D1_COLOR_F HexColor(uint32_t rgb, float alpha = 1.0f) noexcept {
    const float r = static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgb & 0xFFu) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

constexpr uint32_t kColTextPrimary  = 0xF5F6F8u;
constexpr uint32_t kColWarning      = 0xF5C26Bu;

bool QuerySystemLightTheme() noexcept {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_QUERY_VALUE,
            &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD val = 0;
    DWORD sz = sizeof(val);
    const LSTATUS st = RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &sz);
    RegCloseKey(hKey);
    return (st == ERROR_SUCCESS) && (val != 0u);
}

bool ResolveThemeMode(UiThemeMode mode, bool sysLight) noexcept {
    if (mode == UiThemeMode::Light) return true;
    if (mode == UiThemeMode::Dark)  return false;
    return sysLight;
}

uint32_t AdjustAccentForLightTheme(uint32_t rgb, bool isLight) noexcept {
    if (!isLight) return rgb;
    // Deepen bright pastel accents in Light mode so switches, sliders & active text meet crisp WCAG contrast.
    const float r = static_cast<float>((rgb >> 16) & 0xFFu);
    const float g = static_cast<float>((rgb >> 8) & 0xFFu);
    const float b = static_cast<float>(rgb & 0xFFu);
    const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
    if (lum > 165.0f) {
        const float s = 148.0f / lum;
        const uint32_t nr = static_cast<uint32_t>(std::clamp(r * s, 18.0f, 220.0f));
        const uint32_t ng = static_cast<uint32_t>(std::clamp(g * s, 18.0f, 210.0f));
        const uint32_t nb = static_cast<uint32_t>(std::clamp(b * s, 18.0f, 225.0f));
        return (nr << 16) | (ng << 8) | nb;
    }
    return rgb;
}

inline float ExpApproach(float current, float target, float speed, float dt) noexcept {
    const float t = 1.0f - std::exp(-speed * std::max(0.0f, dt));
    return current + (target - current) * t;
}

inline bool PtInRectDip(float x, float y, const D2D1_RECT_F& r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

void GetWeatherMoodRgb(WeatherKind kind, float* outR, float* outG, float* outB) noexcept {
    switch (kind) {
        case WeatherKind::Rain:      *outR = 0.10f; *outG = 0.16f; *outB = 0.24f; break;
        case WeatherKind::Leaves:    *outR = 0.22f; *outG = 0.14f; *outB = 0.11f; break;
        case WeatherKind::Sakura:    *outR = 0.22f; *outG = 0.13f; *outB = 0.19f; break;
        case WeatherKind::Embers:    *outR = 0.23f; *outG = 0.13f; *outB = 0.09f; break;
        case WeatherKind::Starfall:  *outR = 0.10f; *outG = 0.13f; *outB = 0.25f; break;
        case WeatherKind::Aurora:    *outR = 0.08f; *outG = 0.20f; *outB = 0.20f; break;
        case WeatherKind::Fireflies: *outR = 0.12f; *outG = 0.19f; *outB = 0.11f; break;
        case WeatherKind::Dandelion: *outR = 0.15f; *outG = 0.19f; *outB = 0.16f; break;
        case WeatherKind::Bokeh:     *outR = 0.20f; *outG = 0.14f; *outB = 0.19f; break;
        case WeatherKind::Snow:
        default:                     *outR = 0.12f; *outG = 0.17f; *outB = 0.24f; break;
    }
}

uint32_t ResolveAdaptiveUiAccentRgb(
    ThemePalette palette,
    WeatherKind kind,
    uint32_t winAccentRgb,
    uint32_t wallpaperAccentRgb = 0x7DD3FCu) noexcept {
    if (palette == ThemePalette::Default) {
        switch (kind) {
            case WeatherKind::Rain:      return 0x60A5FAu;
            case WeatherKind::Leaves:    return 0xFB923Cu;
            case WeatherKind::Sakura:    return 0xF472B6u;
            case WeatherKind::Embers:    return 0xF97316u;
            case WeatherKind::Starfall:  return 0xA5B4FCu;
            case WeatherKind::Aurora:    return 0x34D399u;
            case WeatherKind::Fireflies: return 0xBEF264u;
            case WeatherKind::Dandelion: return 0xEAB308u;
            case WeatherKind::Bokeh:     return 0xFDBA74u;
            case WeatherKind::Snow:
            default:                     return 0x7DD3FCu;
        }
    }
    return ResolveThemeAccentRgb(palette, winAccentRgb, wallpaperAccentRgb);
}

uint32_t GetPresetDotColor(int idx) noexcept {
    static constexpr uint32_t kDots[13] = {
        0xCBE6FBu,  // Gentle Snow
        0x93C5FDu,  // Heavy Snow
        0xE2E8F0u,  // Blizzard
        0x60A5FAu,  // Light Rain
        0x818CF8u,  // Heavy Storm
        0xF59E0Bu,  // Autumn
        0xF472B6u,  // Sakura
        0xFB923Cu,  // Embers
        0xA5B4FCu,  // Starfall
        0x34D399u,  // Aurora
        0xBEF264u,  // Fireflies
        0xF5F5DCu,  // Dandelion
        0xFDBA74u   // Lo-Fi Bokeh
    };
    return (idx >= 0 && idx < 13) ? kDots[idx] : 0xCBD5E1u;
}

const wchar_t* GetPresetDisplayName(PresetId preset, WeatherKind kind, bool tr = false) noexcept {
    switch (preset) {
        case PresetId::GentleSnow:   return Tr(tr, L"Gentle Snow",     L"Hafif Kar");
        case PresetId::HeavySnow:    return Tr(tr, L"Heavy Snow",      L"Yoğun Kar");
        case PresetId::Blizzard:     return Tr(tr, L"Blizzard",        L"Tipi");
        case PresetId::LightRain:    return Tr(tr, L"Light Rain",      L"Hafif Yağmur");
        case PresetId::HeavyStorm:   return Tr(tr, L"Heavy Storm",     L"Sağanak Fırtına");
        case PresetId::AutumnLeaves: return Tr(tr, L"Autumn Leaves",   L"Sonbahar");
        case PresetId::Sakura:       return Tr(tr, L"Sakura",          L"Sakura");
        case PresetId::NightEmbers:  return Tr(tr, L"Night Embers",    L"Gece Közleri");
        case PresetId::Starfall:     return Tr(tr, L"Starfall",        L"Yıldız Yağmuru");
        case PresetId::Aurora:       return Tr(tr, L"Aurora Borealis", L"Kuzey Işıkları");
        case PresetId::Fireflies:    return Tr(tr, L"Fireflies",       L"Ateş Böcekleri");
        case PresetId::Dandelion:    return Tr(tr, L"Dandelion",       L"Karahindiba");
        case PresetId::LoFiBokeh:    return Tr(tr, L"Lo-Fi Bokeh",     L"Lo-Fi Bokeh");
        case PresetId::UserSlot1:    return Tr(tr, L"Custom 1",        L"Özel 1");
        case PresetId::UserSlot2:    return Tr(tr, L"Custom 2",        L"Özel 2");
        case PresetId::Custom:
        default:
            switch (kind) {
                case WeatherKind::Rain:      return Tr(tr, L"Custom Rain",      L"Özel Yağmur");
                case WeatherKind::Leaves:    return Tr(tr, L"Custom Autumn",    L"Özel Sonbahar");
                case WeatherKind::Sakura:    return Tr(tr, L"Custom Sakura",    L"Özel Sakura");
                case WeatherKind::Embers:    return Tr(tr, L"Custom Embers",    L"Özel Közler");
                case WeatherKind::Starfall:  return Tr(tr, L"Custom Starfall",  L"Özel Yıldızlar");
                case WeatherKind::Aurora:    return Tr(tr, L"Custom Aurora",    L"Özel Aurora");
                case WeatherKind::Fireflies: return Tr(tr, L"Custom Fireflies", L"Özel Ateş Böceği");
                case WeatherKind::Dandelion: return Tr(tr, L"Custom Dandelion", L"Özel Karahindiba");
                case WeatherKind::Bokeh:     return Tr(tr, L"Custom Bokeh",     L"Özel Bokeh");
                case WeatherKind::Snow:
                default:                     return Tr(tr, L"Custom Snow",      L"Özel Kar");
            }
    }
}

// -----------------------------------------------------------------------------
// Single-Source-of-Truth Layout Geometry (388 x 668 DIP)
// Shared by RenderFlyout, ComputeHoveredControlId, and OnFlyoutMouseDown!
// -----------------------------------------------------------------------------
constexpr float kPadX = 16.0f;
constexpr float kContentR = TrayUI::kFlyoutWidthDip - kPadX;  // 372.0f
constexpr float kContentW = kContentR - kPadX;                // 356.0f
constexpr float kSliderTrackLeft = 128.0f;
constexpr float kSliderTrackRight = 306.0f;
constexpr int kDropdownMaxVisibleRows = 6;
constexpr float kDropdownRowHeight = 27.0f;

// Hero Header + Top Action Icon Buttons (Pomodoro Focus, Pause/Play, Pin, Close)
constexpr D2D1_RECT_F kRectHeroCard  = {16.0f, 14.0f, 372.0f, 106.0f};
constexpr D2D1_RECT_F kRectFocusBtn  = {234.0f, 26.0f, 262.0f, 54.0f};
constexpr D2D1_RECT_F kRectPauseBtn  = {268.0f, 26.0f, 296.0f, 54.0f};
constexpr D2D1_RECT_F kRectPinBtn    = {302.0f, 26.0f, 330.0f, 54.0f};
constexpr D2D1_RECT_F kRectCloseBtn  = {336.0f, 26.0f, 364.0f, 54.0f};

// 5-Tab Liquid Segmented Rail (Weather | Effects | Scene | Focus | System)
constexpr D2D1_RECT_F kRectTabRail   = {16.0f, 116.0f, 372.0f, 148.0f};
D2D1_RECT_F RectTab(int idx) noexcept {
    constexpr float innerPad = 3.0f;
    constexpr float w = (kContentW - innerPad * 2.0f) / 5.0f;  // 70.0f
    const float x = kPadX + innerPad + static_cast<float>(idx) * w;
    return D2D1::RectF(x, 119.0f, x + w, 145.0f);
}

// Footer
constexpr D2D1_RECT_F kRectMeltBtn   = {16.0f, 626.0f, 134.0f, 654.0f};

// --- Tab 0: Weather (5x3 clean preset grid + spacious physics card) ---
constexpr D2D1_RECT_F kRectAutoCycleBtn = {216.0f, 156.0f, 315.0f, 175.0f};
constexpr D2D1_RECT_F kRectResetPhysBtn = {319.0f, 156.0f, 372.0f, 175.0f};
D2D1_RECT_F RectPresetPill(int idx) noexcept {
    constexpr float gap = 5.0f;
    constexpr float w = (kContentW - gap * 2.0f) / 3.0f;  // 115.33f
    const int row = idx / 3;
    const int col = idx % 3;
    const float x = kPadX + static_cast<float>(col) * (w + gap);
    const float y = 180.0f + static_cast<float>(row) * 28.0f;
    return D2D1::RectF(x, y, x + w, y + 24.0f);
}
// Row 4 cols 1 & 2 hold Custom Slot 1 (+★) and Custom Slot 2 (+★) right beside Lo-Fi Bokeh!
constexpr D2D1_RECT_F kRectUserSlot1 = {136.33f, 292.0f, 227.5f, 316.0f};
constexpr D2D1_RECT_F kRectUserSave1 = {230.0f,  292.0f, 251.67f, 316.0f};
constexpr D2D1_RECT_F kRectUserSlot2 = {256.67f, 292.0f, 348.0f, 316.0f};
constexpr D2D1_RECT_F kRectUserSave2 = {350.5f,  292.0f, 372.0f, 316.0f};

constexpr D2D1_RECT_F kRectPhysicsCard = {16.0f, 324.0f, 372.0f, 602.0f};
D2D1_RECT_F RectWeatherSlider(int row) noexcept {
    const float y = 332.0f + static_cast<float>(row) * 28.0f;
    return D2D1::RectF(28.0f, y, 360.0f, y + 24.0f);
}
constexpr D2D1_RECT_F kRectBottomSnowRow = {22.0f, 568.0f, 366.0f, 596.0f};

// --- Tab 1: Effects (Color Mood + Visual FX + Audio-Reactive + Layered Ambient Sound Mixer) ---
D2D1_RECT_F RectThemeSwatch(int idx) noexcept {
    constexpr float gap = 3.0f;
    constexpr float w = (kContentW - gap * 6.0f) / 7.0f;  // 48.285f
    const float x = kPadX + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 173.0f, x + w, 198.0f);
}
constexpr D2D1_RECT_F kRectEffectsCard = {16.0f, 202.0f, 372.0f, 359.0f};
D2D1_RECT_F RectEffectRow(int idx) noexcept {
    const float y = 204.0f + static_cast<float>(idx) * 19.2f;
    return D2D1::RectF(22.0f, y, 366.0f, y + 18.8f);
}
constexpr D2D1_RECT_F kRectAudioCard   = {16.0f, 364.0f, 372.0f, 478.0f};
constexpr D2D1_RECT_F kRectAudioRow    = {22.0f, 367.0f, 366.0f, 387.0f};
D2D1_RECT_F RectAudioProfile(int idx) noexcept {
    constexpr float w = 108.0f;
    constexpr float gap = 4.0f;
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 390.0f, x + w, 409.0f);
}
constexpr D2D1_RECT_F kRectAudioGainSlider = {28.0f, 412.0f, 360.0f, 431.0f};
D2D1_RECT_F RectVizPos(int idx) noexcept {
    constexpr float w = 63.2f;
    constexpr float gap = 4.0f;
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 434.0f, x + w, 453.0f);
}
D2D1_RECT_F RectVizStyle(int idx) noexcept {
    constexpr float w = 108.0f;
    constexpr float gap = 4.0f;
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 456.0f, x + w, 474.0f);
}
constexpr D2D1_RECT_F kRectAmbientCard   = {16.0f, 483.0f, 372.0f, 610.0f};
constexpr D2D1_RECT_F kRectAmbientRow    = {22.0f, 486.0f, 366.0f, 506.0f};
constexpr D2D1_RECT_F kRectAmbientSfxBtn = {210.0f, 487.0f, 318.0f, 505.0f};
constexpr D2D1_RECT_F kRectSfxPopover    = {104.0f, 294.0f, 360.0f, 481.0f};
D2D1_RECT_F RectSfxPopoverRow(int idx) noexcept {
    if (idx <= 0) {
        return D2D1::RectF(110.0f, 300.0f, 354.0f, 326.0f);
    }
    const float y = 335.0f + static_cast<float>(idx - 1) * 28.0f;
    return D2D1::RectF(110.0f, y, 354.0f, y + 26.0f);
}
D2D1_RECT_F RectAmbientMode(int idx) noexcept {
    constexpr float gap = 2.0f;
    constexpr float w = (332.0f - gap * 7.0f) / 8.0f;  // 39.75f
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 509.0f, x + w, 528.0f);
}
D2D1_RECT_F RectMixerFader(int ch) noexcept {
    // 3x2 compact layered 6-channel mixer (0=Rain, 1=Fire, 2=Wind, 3=Night, 4=Ocean, 5=Focus)
    const int row = ch / 3;
    const int col = ch % 3;
    constexpr float gap = 6.0f;
    constexpr float w = (332.0f - gap * 2.0f) / 3.0f;  // 106.66f
    const float x = 28.0f + static_cast<float>(col) * (w + gap);
    const float y = 531.0f + static_cast<float>(row) * 16.0f;
    return D2D1::RectF(x, y, x + w, y + 14.5f);
}
constexpr D2D1_RECT_F kRectAmbientVolSlider = {28.0f, 565.0f, 360.0f, 583.0f};
D2D1_RECT_F RectAmbientDuck(int idx) noexcept {
    constexpr float gap = 4.0f;
    constexpr float w = (216.0f - gap * 2.0f) / 3.0f;  // 69.33f (x = 144..360)
    const float x = 144.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 587.0f, x + w, 605.0f);
}

// --- Tab 2: Scene (Curated Mood Scenes & RIME1 Share + 10 Pixel-Art Companions + Placement + Desktop Widget) ---
constexpr D2D1_RECT_F kRectMoodScenesCard = {16.0f, 154.0f, 372.0f, 234.0f};
constexpr D2D1_RECT_F kRectSceneCopyBtn   = {230.0f, 159.0f, 293.0f, 176.0f};
constexpr D2D1_RECT_F kRectScenePasteBtn  = {297.0f, 159.0f, 360.0f, 176.0f};
D2D1_RECT_F RectMoodScenePill(int idx) noexcept {
    constexpr float gap = 4.0f;
    constexpr float w = (332.0f - gap * 2.0f) / 3.0f;  // 108.0f
    const int row = idx / 3;
    const int col = idx % 3;
    const float x = 28.0f + static_cast<float>(col) * (w + gap);
    const float y = 180.0f + static_cast<float>(row) * 25.0f;
    return D2D1::RectF(x, y, x + w, y + 21.5f);
}
D2D1_RECT_F RectDioramaCard(int idx) noexcept {
    constexpr float w = 174.0f;
    constexpr float gap = 8.0f;
    const int row = idx / 2;
    const int col = idx % 2;
    const float x = kPadX + static_cast<float>(col) * (w + gap);
    const float y = 241.0f + static_cast<float>(row) * 36.0f;
    return D2D1::RectF(x, y, x + w, y + 32.5f);
}
constexpr D2D1_RECT_F kRectScenePlacementCard = {16.0f, 425.0f, 372.0f, 513.0f};
D2D1_RECT_F RectDioramaPos(int idx) noexcept {
    constexpr float w = 108.0f;
    constexpr float gap = 4.0f;
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 431.0f, x + w, 451.0f);
}
D2D1_RECT_F RectDioramaScale(int idx) noexcept {
    constexpr float w = 108.0f;
    constexpr float gap = 4.0f;
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 455.0f, x + w, 475.0f);
}
constexpr D2D1_RECT_F kRectDioramaOffsetSlider = {28.0f, 480.0f, 360.0f, 502.0f};

constexpr D2D1_RECT_F kRectWidgetCard      = {16.0f, 518.0f, 372.0f, 608.0f};
constexpr D2D1_RECT_F kRectWidgetMasterRow = {22.0f, 521.0f, 366.0f, 542.0f};
constexpr D2D1_RECT_F kRectWidgetClockBtn  = {28.0f, 546.0f, 136.0f, 567.0f};
constexpr D2D1_RECT_F kRectWidgetMediaBtn  = {140.0f, 546.0f, 248.0f, 567.0f};
constexpr D2D1_RECT_F kRectWidgetStyleBtn  = {252.0f, 546.0f, 360.0f, 567.0f};
D2D1_RECT_F RectWidgetPos(int idx) noexcept {
    constexpr float gap = 4.0f;
    constexpr float w = (332.0f - gap * 3.0f) / 4.0f;  // 80.0f
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 573.0f, x + w, 596.0f);
}

// --- Tab 3: Focus (Focus Studio 2.0: Custom Rhythms, Streaks, Zen Breathing & Break Atmosphere) ---
constexpr D2D1_RECT_F kRectFocusHeroCard   = {16.0f, 156.0f, 372.0f, 326.0f};
constexpr D2D1_RECT_F kRectPomoStartBtn    = {28.0f, 286.0f, 196.0f, 316.0f};
constexpr D2D1_RECT_F kRectPomoResetBtn    = {202.0f, 286.0f, 278.0f, 316.0f};
constexpr D2D1_RECT_F kRectPomoSkipBtn     = {284.0f, 286.0f, 360.0f, 316.0f};

constexpr D2D1_RECT_F kRectZenCard         = {16.0f, 332.0f, 372.0f, 470.0f};
constexpr D2D1_RECT_F kRectZenLaunchBtn    = {28.0f, 340.0f, 360.0f, 374.0f};
constexpr D2D1_RECT_F kRectZenDimRow       = {22.0f, 396.0f, 366.0f, 419.0f};
constexpr D2D1_RECT_F kRectZenDioramaRow   = {22.0f, 420.0f, 366.0f, 443.0f};
constexpr D2D1_RECT_F kRectZenBreathRow    = {22.0f, 444.0f, 366.0f, 467.0f};

constexpr D2D1_RECT_F kRectRhythmCard      = {16.0f, 476.0f, 372.0f, 610.0f};
D2D1_RECT_F RectPomoPreset(int idx) noexcept {
    constexpr float gap = 4.0f;
    constexpr float w = (332.0f - gap * 3.0f) / 4.0f;  // 80.0f
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 496.0f, x + w, 518.0f);
}
constexpr D2D1_RECT_F kRectCustomFocusMinus = {112.0f, 522.0f, 134.0f, 540.0f};
constexpr D2D1_RECT_F kRectCustomFocusPlus  = {168.0f, 522.0f, 190.0f, 540.0f};
constexpr D2D1_RECT_F kRectCustomBreakMinus = {280.0f, 522.0f, 302.0f, 540.0f};
constexpr D2D1_RECT_F kRectCustomBreakPlus  = {338.0f, 522.0f, 360.0f, 540.0f};
constexpr D2D1_RECT_F kRectPomoChimeRow     = {22.0f, 544.0f, 366.0f, 565.0f};
constexpr D2D1_RECT_F kRectPomoAutoAmbRow   = {22.0f, 566.0f, 366.0f, 587.0f};
constexpr D2D1_RECT_F kRectPomoBreakAtmoRow = {22.0f, 588.0f, 366.0f, 608.0f};

// --- Tab 4: System (Display Mode + FPS + Automation/Schedule + Lang/Theme/Updater + Per-App Rules) ---
constexpr D2D1_RECT_F kRectDisplayCard     = {16.0f, 156.0f, 372.0f, 226.0f};
constexpr D2D1_RECT_F kRectModeDesktop     = {28.0f, 162.0f, 136.0f, 186.0f};
constexpr D2D1_RECT_F kRectModeDesktopOnly = {140.0f, 162.0f, 248.0f, 186.0f};
constexpr D2D1_RECT_F kRectModeTarget      = {252.0f, 162.0f, 360.0f, 186.0f};
constexpr D2D1_RECT_F kRectTargetDrop      = {28.0f, 192.0f, 326.0f, 218.0f};
constexpr D2D1_RECT_F kRectTargetRefr      = {330.0f, 192.0f, 360.0f, 218.0f};

D2D1_RECT_F RectMonitorBtn(int idx, int count) noexcept {
    const int n = std::max(1, count);
    constexpr float gap = 4.0f;
    const float totalW = 332.0f - gap * static_cast<float>(n - 1);
    const float w = totalW / static_cast<float>(n);
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 192.0f, x + w, 218.0f);
}

constexpr D2D1_RECT_F kRectFpsCard     = {16.0f, 232.0f, 372.0f, 282.0f};
D2D1_RECT_F RectFpsBtn(int idx) noexcept {
    constexpr float w = 108.0f;
    constexpr float gap = 4.0f;
    const float x = 28.0f + static_cast<float>(idx) * (w + gap);
    return D2D1::RectF(x, 253.0f, x + w, 276.0f);
}

constexpr D2D1_RECT_F kRectAutoCard    = {16.0f, 288.0f, 372.0f, 474.0f};
D2D1_RECT_F RectSystemRow(int idx) noexcept {
    const float y = 291.0f + static_cast<float>(idx) * 21.5f;
    return D2D1::RectF(22.0f, y, 366.0f, y + 20.5f);
}
constexpr D2D1_RECT_F kRectCityChip    = {194.0f, 378.0f, 314.0f, 397.0f};
constexpr D2D1_RECT_F kRectSchedRow    = {22.0f, 444.0f, 366.0f, 470.0f};
constexpr D2D1_RECT_F kRectSchedDayBtn   = {170.0f, 447.0f, 240.0f, 467.0f};
constexpr D2D1_RECT_F kRectSchedNightBtn = {244.0f, 447.0f, 314.0f, 467.0f};

constexpr D2D1_RECT_F kRectPrefsCard   = {16.0f, 480.0f, 372.0f, 514.0f};
constexpr D2D1_RECT_F kRectLangBtn     = {28.0f, 485.0f, 124.0f, 509.0f};
constexpr D2D1_RECT_F kRectThemeBtn    = {129.0f, 485.0f, 236.0f, 509.0f};
constexpr D2D1_RECT_F kRectUpdateBtn   = {241.0f, 485.0f, 360.0f, 509.0f};

constexpr D2D1_RECT_F kRectRulesCard   = {16.0f, 520.0f, 372.0f, 606.0f};
constexpr D2D1_RECT_F kRectRulePause   = {28.0f, 547.0f, 136.0f, 571.0f};
constexpr D2D1_RECT_F kRectRuleGentle  = {140.0f, 547.0f, 248.0f, 571.0f};
constexpr D2D1_RECT_F kRectRuleClear   = {252.0f, 547.0f, 360.0f, 571.0f};

static constexpr const wchar_t* kQuickCities[7] = {
    L"", L"Istanbul", L"Ankara", L"Izmir", L"London", L"Tokyo", L"New York"
};

uint32_t CountCsvItems(const wchar_t* csv) noexcept {
    if (!csv || csv[0] == L'\0') {
        return 0u;
    }
    uint32_t count = 0u;
    bool inToken = false;
    for (const wchar_t* p = csv; *p != L'\0'; ++p) {
        if (*p == L',' || *p == L';') {
            inToken = false;
        } else if (*p != L' ' && *p != L'\t') {
            if (!inToken) {
                ++count;
                inToken = true;
            }
        }
    }
    return count;
}

}  // namespace

TrayUI::~TrayUI() noexcept {
    Shutdown();
}

HICON TrayUI::CreateCrispWeatherTrayIcon() noexcept {
    constexpr int kSize = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!colorBmp || !bits) {
        if (colorBmp) DeleteObject(colorBmp);
        return nullptr;
    }

    auto* px = static_cast<uint32_t*>(bits);
    std::memset(px, 0, kSize * kSize * sizeof(uint32_t));

    auto putPixel = [&](int x, int y, uint32_t argb) {
        if (x >= 0 && x < kSize && y >= 0 && y < kSize) {
            px[y * kSize + x] = argb;
        }
    };

    const float cx = 15.5f;
    const float cy = 15.5f;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float dx = static_cast<float>(x) - cx;
            const float dy = static_cast<float>(y) - cy;
            const float r = std::sqrt(dx * dx + dy * dy);
            if (r <= 14.2f) {
                const float edgeA = std::clamp((14.2f - r) * 1.4f, 0.0f, 1.0f);
                const uint32_t a8 = static_cast<uint32_t>(edgeA * 248.0f);
                putPixel(x, y, (a8 << 24) | 0x161A24u);
            }
        }
    }

    auto drawLine = [&](float x0, float y0, float x1, float y1, uint32_t rgb) {
        const float steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0)) * 2.0f + 1.0f;
        for (int i = 0; i <= static_cast<int>(steps); ++i) {
            const float t = static_cast<float>(i) / steps;
            const int ix = static_cast<int>(std::lround(x0 + (x1 - x0) * t));
            const int iy = static_cast<int>(std::lround(y0 + (y1 - y0) * t));
            putPixel(ix, iy, 0xFF000000u | rgb);
        }
    };

    for (int arm = 0; arm < 6; ++arm) {
        const float ang = static_cast<float>(arm) * (3.14159265f / 3.0f);
        const float dx = std::cos(ang);
        const float dy = std::sin(ang);
        drawLine(cx, cy, cx + dx * 9.5f, cy + dy * 9.5f, 0xD4ECFFu);
        const float bx = cx + dx * 5.8f;
        const float by = cy + dy * 5.8f;
        drawLine(bx, by, bx + std::cos(ang + 0.85f) * 3.1f, by + std::sin(ang + 0.85f) * 3.1f, 0x8CCBF8u);
        drawLine(bx, by, bx + std::cos(ang - 0.85f) * 3.1f, by + std::sin(ang - 0.85f) * 3.1f, 0x8CCBF8u);
    }

    std::array<uint8_t, (kSize * kSize) / 8> maskBits{};
    HBITMAP maskBmp = CreateBitmap(kSize, kSize, 1, 1, maskBits.data());
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = colorBmp;
    ii.hbmMask = maskBmp;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    if (maskBmp) DeleteObject(maskBmp);
    return icon;
}

bool TrayUI::Initialize(HINSTANCE hInstance, ID2D1Factory1* sharedD2DFactory, ITrayUIHost* host) noexcept {
    hInstance_ = hInstance;
    d2dFactory_ = sharedD2DFactory;
    host_ = host;

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    wcsncpy_s(selectedWindowLabel_, L"Select an open window...", _TRUNCATE);

    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory_.ReleaseAndGetAddressOf())))) {
        return false;
    }

    // Prefer Windows 11 native "Segoe UI Variable Display" / "Segoe UI Variable Text"
    // (DirectWrite automatically falls back gracefully to Segoe UI on Windows 10).
    auto makeFmt = [&](ComPtr<IDWriteTextFormat>& out, const wchar_t* face, DWRITE_FONT_WEIGHT weight,
                       float size, DWRITE_TEXT_ALIGNMENT align) -> bool {
        if (FAILED(dwriteFactory_->CreateTextFormat(
                face, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                size, L"en-us", out.ReleaseAndGetAddressOf()))) {
            return false;
        }
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };

    if (!makeFmt(fmtHero_,       L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD,   18.0f, DWRITE_TEXT_ALIGNMENT_LEADING) ||
        !makeFmt(fmtFocusClock_, L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_EXTRA_LIGHT, 52.0f, DWRITE_TEXT_ALIGNMENT_CENTER)  ||
        !makeFmt(fmtSection_,    L"Segoe UI Variable Text",    DWRITE_FONT_WEIGHT_SEMI_BOLD,   11.5f, DWRITE_TEXT_ALIGNMENT_LEADING) ||
        !makeFmt(fmtBody_,       L"Segoe UI Variable Text",    DWRITE_FONT_WEIGHT_REGULAR,     12.0f, DWRITE_TEXT_ALIGNMENT_LEADING) ||
        !makeFmt(fmtBodyMed_,    L"Segoe UI Variable Text",    DWRITE_FONT_WEIGHT_MEDIUM,      11.5f, DWRITE_TEXT_ALIGNMENT_LEADING) ||
        !makeFmt(fmtCenter_,     L"Segoe UI Variable Text",    DWRITE_FONT_WEIGHT_MEDIUM,      11.5f, DWRITE_TEXT_ALIGNMENT_CENTER)  ||
        !makeFmt(fmtRight_,      L"Segoe UI Variable Text",    DWRITE_FONT_WEIGHT_MEDIUM,      11.0f, DWRITE_TEXT_ALIGNMENT_TRAILING)||
        !makeFmt(fmtCaption_,    L"Segoe UI Variable Text",    DWRITE_FONT_WEIGHT_REGULAR,     10.5f, DWRITE_TEXT_ALIGNMENT_LEADING)) {
        return false;
    }

    ComPtr<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(fmtBody_.Get(), ellipsis.ReleaseAndGetAddressOf()))) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        fmtHero_->SetTrimming(&trim, ellipsis.Get());
        fmtBody_->SetTrimming(&trim, ellipsis.Get());
        fmtBodyMed_->SetTrimming(&trim, ellipsis.Get());
        fmtCaption_->SetTrimming(&trim, ellipsis.Get());
    }

    InitHeaderParticles();
    cachedSysLightTheme_ = QuerySystemLightTheme();

    if (!CreateTrayWindow() || !CreateFlyoutWindow()) {
        Shutdown();
        return false;
    }
    // Best-effort tray icon install (resilient on Windows boot before Explorer or on a locked desktop;
    // retried automatically via TaskbarCreated and EnsureTrayIconInstalled()).
    InstallTrayIcon();
    return true;
}

void TrayUI::Shutdown() noexcept {
    UpdateGlobalHotkeys(false);
    UpdateTypingRawInput(false);
    HideFlyout();
    FinalizeClose();
    RemoveTrayIcon();
    ReleaseFlyoutRenderResources();

    fmtHero_.Reset();
    fmtFocusClock_.Reset();
    fmtSection_.Reset();
    fmtBody_.Reset();
    fmtBodyMed_.Reset();
    fmtCenter_.Reset();
    fmtRight_.Reset();
    fmtCaption_.Reset();
    dwriteFactory_.Reset();

    if (flyoutHwnd_) {
        DestroyWindow(flyoutHwnd_);
        flyoutHwnd_ = nullptr;
    }
    if (trayHwnd_) {
        DestroyWindow(trayHwnd_);
        trayHwnd_ = nullptr;
    }
    if (flyoutClassAtom_ != 0 && hInstance_) {
        UnregisterClassW(kFlyoutClass, hInstance_);
        flyoutClassAtom_ = 0;
    }
    if (trayClassAtom_ != 0 && hInstance_) {
        UnregisterClassW(kTrayHostClass, hInstance_);
        trayClassAtom_ = 0;
    }
    if (trayIcon_) {
        DestroyIcon(trayIcon_);
        trayIcon_ = nullptr;
    }
    if (appLargeIcon_) {
        DestroyIcon(appLargeIcon_);
        appLargeIcon_ = nullptr;
    }
}

void TrayUI::UpdateGlobalHotkeys(bool enabled) noexcept {
    if (!trayHwnd_) {
        return;
    }
    if (enabled && !hotkeysRegistered_) {
        RegisterHotKey(trayHwnd_, kHotkeyPauseResume,       MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P');
        RegisterHotKey(trayHwnd_, kHotkeyMeltSnow,          MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M');
        RegisterHotKey(trayHwnd_, kHotkeyNextPreset,        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N');
        RegisterHotKey(trayHwnd_, kHotkeyToggleDesktopOnly, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D');
        hotkeysRegistered_ = true;
    } else if (!enabled && hotkeysRegistered_) {
        UnregisterHotKey(trayHwnd_, kHotkeyPauseResume);
        UnregisterHotKey(trayHwnd_, kHotkeyMeltSnow);
        UnregisterHotKey(trayHwnd_, kHotkeyNextPreset);
        UnregisterHotKey(trayHwnd_, kHotkeyToggleDesktopOnly);
        hotkeysRegistered_ = false;
    }
}

void TrayUI::UpdateTypingRawInput(bool enabled) noexcept {
    if (!trayHwnd_) {
        return;
    }
    if (enabled && !rawTypingRegistered_) {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x06;
        rid.dwFlags = RIDEV_INPUTSINK;
        rid.hwndTarget = trayHwnd_;
        if (RegisterRawInputDevices(&rid, 1, sizeof(rid)) != FALSE) {
            rawTypingRegistered_ = true;
        }
    } else if (!enabled && rawTypingRegistered_) {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x06;
        rid.dwFlags = RIDEV_REMOVE;
        rid.hwndTarget = nullptr;
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
        rawTypingRegistered_ = false;
    }
}

bool TrayUI::CreateTrayWindow() noexcept {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &TrayUI::StaticTrayWndProc;
    wc.hInstance = hInstance_;
    wc.lpszClassName = kTrayHostClass;

    trayClassAtom_ = RegisterClassExW(&wc);
    if (trayClassAtom_ == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    trayHwnd_ = CreateWindowExW(
        0, kTrayHostClass, L"Rime Tray Host", WS_OVERLAPPED,
        0, 0, 0, 0, nullptr, nullptr, hInstance_, this);
    return trayHwnd_ != nullptr;
}

bool TrayUI::CreateFlyoutWindow() noexcept {
    appLargeIcon_ = static_cast<HICON>(LoadImageW(
        hInstance_, MAKEINTRESOURCEW(IDI_RIME_APP), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &TrayUI::StaticFlyoutWndProc;
    wc.hInstance = hInstance_;
    wc.hIcon = appLargeIcon_;
    wc.hIconSm = appLargeIcon_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kFlyoutClass;

    flyoutClassAtom_ = RegisterClassExW(&wc);
    if (flyoutClassAtom_ == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    flyoutHwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kFlyoutClass,
        L"Rime",
        WS_POPUP,
        0, 0,
        static_cast<int>(kFlyoutWidthDip),
        static_cast<int>(kFlyoutHeightDip),
        nullptr, nullptr, hInstance_, this);

    if (!flyoutHwnd_) {
        return false;
    }

    const BOOL darkMode = TRUE;
    DwmSetWindowAttribute(flyoutHwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
    const DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(flyoutHwnd_, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    // Enable genuine Windows 11 Fluent Acrylic backdrop when available; gracefully fallback on Win10.
    const DWORD backdrop = kDwmsbtTransientWindow;
    if (SUCCEEDED(DwmSetWindowAttribute(flyoutHwnd_, kDwmwaSystemBackdropType, &backdrop, sizeof(backdrop)))) {
        const MARGINS margins{-1, -1, -1, -1};
        if (SUCCEEDED(DwmExtendFrameIntoClientArea(flyoutHwnd_, &margins))) {
            hasSystemBackdrop_ = true;
        }
    }

    return true;
}

bool TrayUI::InstallTrayIcon() noexcept {
    if (!trayIcon_) {
        trayIcon_ = static_cast<HICON>(LoadImageW(
            hInstance_, MAKEINTRESOURCEW(IDI_RIME_APP), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        if (!trayIcon_) {
            trayIcon_ = CreateCrispWeatherTrayIcon();
        }
    }
    HICON iconToUse = trayIcon_ ? trayIcon_ : LoadIconW(nullptr, IDI_APPLICATION);

    std::memset(&nid_, 0, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = trayHwnd_;
    nid_.uID = kTrayIconId;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = kWmTrayCallback;
    nid_.hIcon = iconToUse;
    wcsncpy_s(nid_.szTip, L"Rime — Desktop Atmosphere", _TRUNCATE);

    trayInstalled_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);
    if (trayInstalled_) {
        UpdateTrayTooltip();
    }
    return trayInstalled_;
}

void TrayUI::RemoveTrayIcon() noexcept {
    if (trayInstalled_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayInstalled_ = false;
    }
}

void TrayUI::ShowContextMenu() noexcept {
    if (!host_) return;

    const AppSettings& s = host_->GetAppSettings();
    const bool tr = IsTurkishUi(s.uiLanguage);
    startWithWindowsCached_ = ConfigManager::IsStartWithWindowsEnabled();

    HMENU rootMenu = CreatePopupMenu();
    if (!rootMenu) return;

    HMENU modeMenu = CreatePopupMenu();
    HMENU presetsMenu = CreatePopupMenu();
    HMENU vizMenu = CreatePopupMenu();
    HMENU dioramaMenu = CreatePopupMenu();

    if (dioramaMenu) {
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::Off          ? MF_CHECKED : 0), kCmdDioramaOff,       Tr(tr, L"Off",                     L"Kapalı"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::Auto         ? MF_CHECKED : 0), kCmdDioramaAuto,      Tr(tr, L"Auto (Match Weather)",    L"Otomatik (Havaya Göre)"));
        AppendMenuW(dioramaMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::Campfire     ? MF_CHECKED : 0), kCmdDioramaCampfire,  Tr(tr, L"Cozy Campfire & Campers", L"Kamp Ateşi & Kampçılar"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::WinterCabin  ? MF_CHECKED : 0), kCmdDioramaCabin,     Tr(tr, L"Snowy Winter Cabin",      L"Karlı Kış Kulübesi"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::RainyLamp    ? MF_CHECKED : 0), kCmdDioramaLamp,      Tr(tr, L"Rainy Streetlamp & Cat",  L"Yağmurlu Sokak Lambası"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::SakuraShrine ? MF_CHECKED : 0), kCmdDioramaSakura,    Tr(tr, L"Sakura Shrine & Cat",     L"Sakura Tapınağı & Kedi"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::Stargazer    ? MF_CHECKED : 0), kCmdDioramaStargazer, Tr(tr, L"Stargazer Camp & Tent",   L"Yıldız Gözlem Çadırı"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::RamenStall   ? MF_CHECKED : 0), kCmdDioramaRamen,     Tr(tr, L"Midnight Ramen Stall",    L"Gece Ramen Tezgahı"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::CoffeeWindow ? MF_CHECKED : 0), kCmdDioramaCoffee,    Tr(tr, L"Cozy Coffee Window",      L"Lo-Fi Kahve Penceresi"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaScene == DioramaScene::Lighthouse   ? MF_CHECKED : 0), kCmdDioramaLighthouse,Tr(tr, L"Stormy Lighthouse",       L"Deniz Feneri"));
        AppendMenuW(dioramaMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaPos == DioramaPosition::BottomLeft   ? MF_CHECKED : 0), kCmdDioramaPosLeft,   Tr(tr, L"Position: Bottom Left",   L"Konum: Sol Alt"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaPos == DioramaPosition::BottomCenter ? MF_CHECKED : 0), kCmdDioramaPosCenter, Tr(tr, L"Position: Bottom Center", L"Konum: Orta Alt"));
        AppendMenuW(dioramaMenu, MF_STRING | (s.dioramaPos == DioramaPosition::BottomRight  ? MF_CHECKED : 0), kCmdDioramaPosRight,  Tr(tr, L"Position: Bottom Right",  L"Konum: Sağ Alt"));
    }

    if (vizMenu) {
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::Off         ? MF_CHECKED : 0), kCmdVizOff,           Tr(tr, L"Off",                      L"Kapalı"));
        AppendMenuW(vizMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::TopLeft     ? MF_CHECKED : 0), kCmdVizTopLeft,       Tr(tr, L"Top Left",                 L"Sol Üst"));
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::TopRight    ? MF_CHECKED : 0), kCmdVizTopRight,      Tr(tr, L"Top Right",                L"Sağ Üst"));
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::BottomLeft  ? MF_CHECKED : 0), kCmdVizBottomLeft,    Tr(tr, L"Bottom Left",              L"Sol Alt"));
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::BottomRight ? MF_CHECKED : 0), kCmdVizBottomRight,   Tr(tr, L"Bottom Right",             L"Sağ Alt"));
        AppendMenuW(vizMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizStyle == AudioVizStyle::Bars     ? MF_CHECKED : 0), kCmdVizStyleBars,     Tr(tr, L"Style: Equalizer Bars",    L"Stil: Ekolayzır Çubukları"));
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizStyle == AudioVizStyle::Wave     ? MF_CHECKED : 0), kCmdVizStyleWave,     Tr(tr, L"Style: Mirrored Wave",     L"Stil: Dalga Formu"));
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizStyle == AudioVizStyle::EdgeGlow ? MF_CHECKED : 0), kCmdVizStyleEdgeGlow, Tr(tr, L"Style: Ambient Edge Glow", L"Stil: Kenar Işığı"));
    }

    if (modeMenu) {
        AppendMenuW(modeMenu, MF_STRING | (s.targetMode == TargetMode::DesktopWide  ? MF_CHECKED : 0), kCmdModeDesktop,     Tr(tr, L"Full Desktop",             L"Tüm Masaüstü"));
        AppendMenuW(modeMenu, MF_STRING | (s.targetMode == TargetMode::DesktopOnly  ? MF_CHECKED : 0), kCmdModeDesktopOnly, Tr(tr, L"Desktop Only (Wallpaper)", L"Sadece Masaüstü"));
        AppendMenuW(modeMenu, MF_STRING | (s.targetMode == TargetMode::SingleWindow ? MF_CHECKED : 0), kCmdModeTarget,      Tr(tr, L"Target Window",            L"Hedef Pencere"));
    }

    if (presetsMenu) {
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::GentleSnow   ? MF_CHECKED : 0), kCmdPresetGentleSnow, Tr(tr, L"Gentle Snow",     L"Hafif Kar"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::HeavySnow    ? MF_CHECKED : 0), kCmdPresetHeavySnow,  Tr(tr, L"Heavy Snow",      L"Yoğun Kar"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Blizzard     ? MF_CHECKED : 0), kCmdPresetBlizzard,   Tr(tr, L"Blizzard",        L"Tipi"));
        AppendMenuW(presetsMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::LightRain    ? MF_CHECKED : 0), kCmdPresetLightRain,  Tr(tr, L"Light Rain",      L"Hafif Yağmur"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::HeavyStorm   ? MF_CHECKED : 0), kCmdPresetHeavyStorm, Tr(tr, L"Heavy Storm",     L"Sağanak Fırtına"));
        AppendMenuW(presetsMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::AutumnLeaves ? MF_CHECKED : 0), kCmdPresetLeaves,     Tr(tr, L"Autumn Leaves",   L"Sonbahar"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Sakura       ? MF_CHECKED : 0), kCmdPresetSakura,     L"Sakura");
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::NightEmbers  ? MF_CHECKED : 0), kCmdPresetEmbers,     Tr(tr, L"Night Embers",    L"Gece Közleri"));
        AppendMenuW(presetsMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Starfall     ? MF_CHECKED : 0), kCmdPresetStarfall,   Tr(tr, L"Starfall",        L"Yıldız Yağmuru"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Aurora       ? MF_CHECKED : 0), kCmdPresetAurora,     Tr(tr, L"Aurora Borealis", L"Kuzey Işıkları"));
        AppendMenuW(presetsMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Fireflies    ? MF_CHECKED : 0), kCmdPresetFireflies,  Tr(tr, L"Fireflies",       L"Ateş Böcekleri"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Dandelion    ? MF_CHECKED : 0), kCmdPresetDandelion,  Tr(tr, L"Dandelion",       L"Karahindiba"));
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::LoFiBokeh    ? MF_CHECKED : 0), kCmdPresetBokeh,      L"Lo-Fi Bokeh");
    }

    AppendMenuW(rootMenu, MF_STRING | (s.manualPaused ? MF_CHECKED : 0), kCmdPauseResume, Tr(tr, L"Pause / Resume  (Ctrl+Alt+P)", L"Duraklat / Devam  (Ctrl+Alt+P)"));
    if (modeMenu)    AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(modeMenu),    Tr(tr, L"Mode",    L"Mod"));
    if (presetsMenu) AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(presetsMenu), Tr(tr, L"Presets", L"Atmosferler"));
    AppendMenuW(rootMenu, MF_STRING, kCmdMeltSnow, Tr(tr, L"Melt & Clear  (Ctrl+Alt+M)", L"Erit & Temizle  (Ctrl+Alt+M)"));
    AppendMenuW(rootMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rootMenu, MF_STRING | (s.autoPauseFullscreen ? MF_CHECKED : 0), kCmdToggleFullscreen,   Tr(tr, L"Auto-Pause in Fullscreen", L"Tam Ekranda Duraklat"));
    AppendMenuW(rootMenu, MF_STRING | (s.batterySaver        ? MF_CHECKED : 0), kCmdToggleBatterySaver, Tr(tr, L"Battery Saver",            L"Pil Tasarrufu"));
    AppendMenuW(rootMenu, MF_STRING | (s.cursorWind          ? MF_CHECKED : 0), kCmdToggleCursorWind,   Tr(tr, L"Cursor Wind & Plow",       L"İmleç Rüzgarı & Kar Küreme"));
    AppendMenuW(rootMenu, MF_STRING | (s.rimeFrost           ? MF_CHECKED : 0), kCmdToggleRimeFrost,    Tr(tr, L"Corner Frost",             L"Köşe Kırağısı"));
    AppendMenuW(rootMenu, MF_STRING | (s.icicles             ? MF_CHECKED : 0), kCmdToggleIcicles,      Tr(tr, L"Window Icicles",           L"Buz Sarkıtları"));
    AppendMenuW(rootMenu, MF_STRING | (s.stormLightning      ? MF_CHECKED : 0), kCmdToggleLightning,    Tr(tr, L"Storm Lightning",          L"Şimşek & Fırtına"));
    AppendMenuW(rootMenu, MF_STRING | (s.audioReactive       ? MF_CHECKED : 0), kCmdToggleAudioSync,    Tr(tr, L"Audio-Reactive Sync",      L"Müzik Senkronizasyonu"));
    AppendMenuW(rootMenu, MF_STRING | (s.ambientSound        ? MF_CHECKED : 0), kCmdToggleAmbientSound,  Tr(tr, L"Ambient Soundscape",       L"Ortam Sesleri"));
    AppendMenuW(rootMenu, MF_STRING | (s.desktopWidget       ? MF_CHECKED : 0), kCmdToggleDesktopWidget, Tr(tr, L"Desktop Clock & Media",    L"Masaüstü Saat & Müzik"));
    AppendMenuW(rootMenu, MF_STRING | (host_->GetPomodoroState().zenFullscreen ? MF_CHECKED : 0), kCmdZenFullscreen, Tr(tr, L"Fullscreen Zen Pomodoro", L"Tam Ekran Zen Pomodoro"));
    if (vizMenu)     AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(vizMenu),     Tr(tr, L"Audio Visualizer (Desktop)", L"Ses Görselleştirici"));
    if (dioramaMenu) AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(dioramaMenu), Tr(tr, L"Cozy Desktop Scene",         L"Masaüstü Sahnesi"));
    AppendMenuW(rootMenu, MF_STRING | (s.liveWeather         ? MF_CHECKED : 0), kCmdToggleLiveWeather,  Tr(tr, L"Live Weather Sync",        L"Canlı Hava Durumu"));
    AppendMenuW(rootMenu, MF_STRING | (s.hideInCapture       ? MF_CHECKED : 0), kCmdToggleHideCapture,  Tr(tr, L"Hide in Screen Capture",   L"Ekran Kaydında Gizle"));
    AppendMenuW(rootMenu, MF_STRING | (startWithWindowsCached_ ? MF_CHECKED : 0), kCmdToggleStartWindows, Tr(tr, L"Start with Windows",     L"Windows ile Başlat"));
    AppendMenuW(rootMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rootMenu, MF_STRING, kCmdOpenSettings, Tr(tr, L"Open Rime...", L"Rime'ı Aç..."));
    AppendMenuW(rootMenu, MF_STRING, kCmdExit,         Tr(tr, L"Exit",         L"Çıkış"));

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(trayHwnd_);
    TrackPopupMenu(rootMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, trayHwnd_, nullptr);
    PostMessageW(trayHwnd_, WM_NULL, 0, 0);
    DestroyMenu(rootMenu);
}

void TrayUI::InitHeaderParticles() noexcept {
    uint32_t seed = 0x51A7BEEFu;
    auto rng = [&]() -> float {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<float>(seed & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    };
    for (auto& p : headerParticles_) {
        p.x = kRectHeroCard.left + rng() * (kRectHeroCard.right - kRectHeroCard.left);
        p.y = kRectHeroCard.top + rng() * (kRectHeroCard.bottom - kRectHeroCard.top);
        p.vx = 8.0f + rng() * 14.0f;
        p.vy = 16.0f + rng() * 24.0f;
        p.size = 1.0f + rng() * 2.0f;
        p.phase = rng() * 6.283185f;
        p.alpha = 0.20f + rng() * 0.45f;
    }
}

void TrayUI::SyncAnimationTargetsImmediate() noexcept {
    if (!host_) return;
    const AppSettings& s = host_->GetAppSettings();
    UpdateDwmThemeMode(ResolveThemeMode(s.uiTheme, cachedSysLightTheme_));
    const uint32_t acc = AdjustAccentForLightTheme(
        ResolveAdaptiveUiAccentRgb(s.themePalette, s.kind, host_->GetWindowsAccentRgb(), host_->GetWallpaperAccentRgb()),
        isLightTheme_);
    accentR_ = static_cast<float>((acc >> 16) & 0xFFu) / 255.0f;
    accentG_ = static_cast<float>((acc >> 8) & 0xFFu) / 255.0f;
    accentB_ = static_cast<float>(acc & 0xFFu) / 255.0f;
    GetWeatherMoodRgb(s.kind, &moodTopR_, &moodTopG_, &moodTopB_);
    tabIndicatorPos_ = static_cast<float>(activeTab_);
    tabSlideOffset_ = 0.0f;
    tabFadeAlpha_ = 1.0f;

    const bool toggles[32] = {
        s.bottomEdgeSnow,
        s.dayNightTint, s.rimeFrost, s.icicles, s.windowDroplets,
        s.cursorWind, s.clickRipple, s.typingBreeze, s.stormLightning,
        s.audioReactive,
        s.autoPauseFullscreen, s.batterySaver, s.globalHotkeys, s.perAppRules,
        s.liveWeather, s.hideInCapture, startWithWindowsCached_, s.ambientSound,
        s.desktopWidget, s.zenDimWallpaper, s.zenShowDiorama, s.ambientChime,
        s.zenAutoAmbient, s.scheduleEnabled, s.zenBreathingPacer, s.pomoBreakAtmosphere,
        s.interactiveSfx, s.sfxFrostWipe, s.sfxIcicleSnap, s.sfxClickRipple,
        s.sfxDiorama, s.sfxUiFeedback
    };
    for (size_t i = 0; i < 32; ++i) toggleAnim_[i] = toggles[i] ? 1.0f : 0.0f;

    sliderVisual_[0]  = (static_cast<float>(s.particleCount) - 50.0f) / 1450.0f;
    sliderVisual_[1]  = (s.fallSpeed - 0.30f) / 2.20f;
    sliderVisual_[2]  = (s.windDirection + 1.00f) * 0.5f;
    sliderVisual_[3]  = s.gustiness;
    sliderVisual_[4]  = (s.particleSize - 0.50f) / 1.30f;
    sliderVisual_[5]  = (s.particleOpacity - 0.25f) / 0.75f;
    sliderVisual_[6]  = (s.accumSpeed - 0.20f) / 2.30f;
    sliderVisual_[7]  = (s.maxPileScale - 0.40f) / 1.40f;
    sliderVisual_[8]  = (s.audioSensitivity - 0.25f) / 2.25f;
    sliderVisual_[9]  = (s.ambientSoundVolume - 0.05f) / 0.95f;
    sliderVisual_[10] = (s.dioramaOffsetX + 1.00f) * 0.5f;
    sliderVisual_[11] = s.ambientMixRain;
    sliderVisual_[12] = s.ambientMixFire;
    sliderVisual_[13] = s.ambientMixWind;
    sliderVisual_[14] = s.ambientMixCrickets;
    sliderVisual_[15] = s.ambientMixOcean;
    sliderVisual_[16] = s.ambientMixFocus;
    sliderHoverAnim_.fill(0.0f);
    animInitialized_ = true;
}

void TrayUI::PositionFlyoutNearTray() noexcept {
    if (!flyoutHwnd_) return;

    POINT anchor{};
    if (!GetCursorPos(&anchor)) {
        anchor.x = GetSystemMetrics(SM_CXSCREEN) - 40;
        anchor.y = GetSystemMetrics(SM_CYSCREEN) - 40;
    }

    const HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
        mi.rcMonitor = mi.rcWork;
    }

    SetWindowPos(flyoutHwnd_, nullptr, mi.rcWork.right - 10, mi.rcWork.bottom - 10, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    const UINT dpi = GetDpiForWindow(flyoutHwnd_);
    const float rawDpiScale = (dpi > 0) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;
    const float workW = static_cast<float>(std::max<LONG>(340, mi.rcWork.right - mi.rcWork.left));
    const float workH = static_cast<float>(std::max<LONG>(500, mi.rcWork.bottom - mi.rcWork.top));
    const float maxFitScaleW = (workW - 24.0f) / kFlyoutWidthDip;
    const float maxFitScaleH = (workH - 24.0f) / kFlyoutHeightDip;
    dpiScale_ = std::clamp(std::min({rawDpiScale, maxFitScaleW, maxFitScaleH}), 0.65f, 3.0f);

    const int winW = static_cast<int>(std::lround(kFlyoutWidthDip * dpiScale_));
    const int winH = static_cast<int>(std::lround(kFlyoutHeightDip * dpiScale_));
    const int margin = static_cast<int>(std::lround(12.0f * dpiScale_));

    int x = anchor.x - winW / 2;
    int y = anchor.y - winH - margin;
    if (mi.rcWork.top > mi.rcMonitor.top + 8 && anchor.y < (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2) {
        y = mi.rcWork.top + margin;
    } else if (y < mi.rcWork.top + margin) {
        y = mi.rcWork.bottom - winH - margin;
    }

    x = std::clamp<int>(x, mi.rcWork.left + margin, std::max<int>(mi.rcWork.left + margin, mi.rcWork.right - winW - margin));
    y = std::clamp<int>(y, mi.rcWork.top + margin, std::max<int>(mi.rcWork.top + margin, mi.rcWork.bottom - winH - margin));
    flyoutRestX_ = x;
    flyoutRestY_ = y;

    ReleaseFlyoutRenderResources();
    SetWindowPos(flyoutHwnd_, HWND_TOPMOST, x, y, winW, winH, SWP_NOACTIVATE);
}

void TrayUI::ShowFlyout() noexcept {
    if (!flyoutHwnd_ || !host_) return;

    cachedSysLightTheme_ = QuerySystemLightTheme();
    startWithWindowsCached_ = ConfigManager::IsStartWithWindowsEnabled();
    host_->RefreshTargetWindows();

    const AppSettings& s = host_->GetAppSettings();
    if (s.targetWindow != nullptr) {
        uint32_t count = 0;
        const SelectableWindowEntry* list = host_->GetTargetWindows(&count);
        bool found = false;
        for (uint32_t i = 0; i < count; ++i) {
            if (list[i].hwnd == s.targetWindow) {
                wcsncpy_s(selectedWindowLabel_, list[i].displayLabel, _TRUNCATE);
                found = true;
                break;
            }
        }
        if (!found && !IsWindow(s.targetWindow)) {
            wcsncpy_s(selectedWindowLabel_, L"Target window closed", _TRUNCATE);
        }
    }

    dropdownOpen_ = false;
    sfxPopoverOpen_ = false;
    editingCity_ = false;
    activeSlider_ = SliderId::None;
    closingAnim_ = false;

    PositionFlyoutNearTray();
    SyncAnimationTargetsImmediate();
    openAnim_ = 0.02f;
    flyoutVisible_ = true;

    const int slidePx = static_cast<int>(std::lround(10.0f * dpiScale_));
    SetWindowPos(flyoutHwnd_, HWND_TOPMOST, flyoutRestX_, flyoutRestY_ + slidePx, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(flyoutHwnd_, SW_SHOW);
    SetForegroundWindow(flyoutHwnd_);
    if (host_) {
        host_->OnFlyoutBoundsChanged();
    }
    RenderFlyout();
}

void TrayUI::HideFlyout() noexcept {
    if (!flyoutHwnd_ || (!flyoutVisible_ && !closingAnim_)) return;
    if (activeSlider_ != SliderId::None) {
        ReleaseCapture();
        activeSlider_ = SliderId::None;
    }
    dropdownOpen_ = false;
    sfxPopoverOpen_ = false;
    editingCity_ = false;
    flyoutVisible_ = false;
    closingAnim_ = true;
}

void TrayUI::FinalizeClose() noexcept {
    closingAnim_ = false;
    flyoutVisible_ = false;
    openAnim_ = 0.0f;
    if (flyoutHwnd_) {
        ShowWindow(flyoutHwnd_, SW_HIDE);
    }
    ReleaseFlyoutRenderResources();
    if (host_) {
        host_->OnFlyoutClosed();
    }
}

void TrayUI::ToggleFlyout() noexcept {
    if (flyoutVisible_ || closingAnim_) {
        HideFlyout();
        return;
    }
    // If clicking the tray icon just deactivated & auto-hid an unpinned flyout moments ago,
    // keep it closed instead of immediately flashing it right back open on mouse-up!
    if ((GetTickCount64() - lastAutoHideTickMs_) < 280ULL) {
        lastAutoHideTickMs_ = 0;
        return;
    }
    ShowFlyout();
}

void TrayUI::RequestFlyoutRedraw() noexcept {
    if ((flyoutVisible_ || closingAnim_) && flyoutHwnd_) {
        flyoutDirty_ = true;
        InvalidateRect(flyoutHwnd_, nullptr, FALSE);
    }
}

void TrayUI::SetSelectedWindowLabel(const wchar_t* label) noexcept {
    if (label && label[0] != L'\0') {
        wcsncpy_s(selectedWindowLabel_, label, _TRUNCATE);
    } else {
        wcsncpy_s(selectedWindowLabel_, L"Select an open window...", _TRUNCATE);
    }
}

void TrayUI::UpdateDwmThemeMode(bool isLight) noexcept {
    isLightTheme_ = isLight;
    const int wantDark = isLight ? 0 : 1;
    if (flyoutHwnd_ && cachedDwmDark_ != wantDark) {
        cachedDwmDark_ = wantDark;
        const BOOL darkMode = isLight ? FALSE : TRUE;
        DwmSetWindowAttribute(flyoutHwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
        heroGradBrush_.Reset();
    }
}

void TrayUI::CommitCityEdit(bool apply, bool explicitSubmit) noexcept {
    if (!editingCity_) return;
    editingCity_ = false;
    if (apply && host_) {
        // Trim leading/trailing spaces
        wchar_t trimmed[64]{};
        const wchar_t* start = cityEditBuf_;
        while (*start == L' ' || *start == L'\t') ++start;
        size_t len = std::wcslen(start);
        while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t')) --len;
        if (len >= std::size(trimmed)) len = std::size(trimmed) - 1;
        if (len > 0) std::wmemcpy(trimmed, start, len);
        trimmed[len] = L'\0';

        AppSettings s = host_->GetAppSettings();
        const bool textChanged = (_wcsicmp(s.weatherCity, trimmed) != 0);
        if (explicitSubmit || textChanged) {
            wcsncpy_s(s.weatherCity, trimmed, _TRUNCATE);
            s.liveWeather = true;
            host_->OnSettingsChanged(s, true);
        }
    }
    RequestFlyoutRedraw();
}

void TrayUI::SwitchTab(int targetIdx) noexcept {
    const int clamped = std::clamp(targetIdx, 0, 4);
    const int prevT = static_cast<int>(activeTab_);
    if (prevT != clamped) {
        CommitCityEdit(true);
        activeTab_ = static_cast<FlyoutTab>(clamped);
        tabSlideOffset_ = (clamped > prevT) ? 18.0f : -18.0f;
        tabFadeAlpha_ = 0.25f;
        dropdownOpen_ = false;
        sfxPopoverOpen_ = false;
        flyoutDirty_ = true;
    }
}

void TrayUI::UpdateTrayTooltip() noexcept {
    if (!trayInstalled_ || !host_ || !trayHwnd_) {
        return;
    }
    const AppSettings& s = host_->GetAppSettings();
    const bool tr = IsTurkishUi(s.uiLanguage);
    wchar_t tip[128]{};
    if (s.manualPaused) {
        wcsncpy_s(tip, Tr(tr, L"Rime — Paused (0% GPU)", L"Rime — Duraklatıldı (%0 GPU)"), _TRUNCATE);
    } else {
        const wchar_t* name = GetPresetDisplayName(s.preset, s.kind, tr);
        if (s.targetMode == TargetMode::DesktopOnly) {
            swprintf_s(tip, Tr(tr, L"Rime — %s (Desktop Only)", L"Rime — %s (Sadece Masaüstü)"), name);
        } else if (s.targetMode == TargetMode::SingleWindow) {
            swprintf_s(tip, Tr(tr, L"Rime — %s (Target Window)", L"Rime — %s (Hedef Pencere)"), name);
        } else {
            swprintf_s(tip, L"Rime — %s", name);
        }
    }
    if (std::wcscmp(nid_.szTip, tip) != 0) {
        wcsncpy_s(nid_.szTip, tip, _TRUNCATE);
        nid_.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
}

// =============================================================================
// Native-Hz Spring & Atmosphere Animation Engine (called at 60/120/144/165/240Hz)
// =============================================================================
bool TrayUI::StepAnimation(float dt) noexcept {
    if (!host_ || !flyoutHwnd_ || (!flyoutVisible_ && !closingAnim_)) {
        return false;
    }
    if (!animInitialized_) {
        SyncAnimationTargetsImmediate();
    }

    const float cDt = std::clamp(dt, 0.001f, 0.05f);
    animClock_ += cDt;
    if (sceneToastTimer_ > 0.0f) {
        sceneToastTimer_ = std::max(0.0f, sceneToastTimer_ - cDt);
        if (sceneToastTimer_ <= 0.0f) {
            sceneToastKind_ = 0;
            flyoutDirty_ = true;
        }
    }

    bool anySpringMoved = false;
    auto approachTrack = [&](float& val, float target, float speed) noexcept {
        if (std::abs(val - target) <= 0.0006f) {
            val = target;
            return;
        }
        val = ExpApproach(val, target, speed, cDt);
        if (std::abs(val - target) <= 0.0006f) {
            val = target;
        }
        anySpringMoved = true;
    };

    // 1. Open / Close crisp Fluent rise & dismiss synced to Native Hz (avoids empty Acrylic ghost box!)
    const float openTarget = flyoutVisible_ ? 1.0f : 0.0f;
    const float openSpeed = flyoutVisible_ ? 26.0f : 38.0f;
    const float prevOpen = openAnim_;
    openAnim_ = ExpApproach(openAnim_, openTarget, openSpeed, cDt);
    if (closingAnim_ && openAnim_ <= 0.12f) {
        FinalizeClose();
        return false;
    }
    if (flyoutVisible_ && openAnim_ > 0.996f) {
        openAnim_ = 1.0f;
    }

    if (std::abs(openAnim_ - prevOpen) > 0.0005f) {
        anySpringMoved = true;
        const float ease = 1.0f - (1.0f - openAnim_) * (1.0f - openAnim_);
        const int yOff = static_cast<int>(std::lround((1.0f - ease) * 10.0f * dpiScale_));
        SetWindowPos(flyoutHwnd_, HWND_TOPMOST, flyoutRestX_, flyoutRestY_ + yOff, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        // Once open slide snaps cleanly to rest position, refresh WindowTracker's occluder rect!
        if (flyoutVisible_ && openAnim_ >= 1.0f && prevOpen < 1.0f) {
            host_->OnFlyoutBoundsChanged();
        }
    }

    const AppSettings& s = host_->GetAppSettings();

    // Close orphaned Target Window dropdown immediately if target mode switched externally (e.g. Ctrl+Alt+D).
    if (dropdownOpen_ && s.targetMode != TargetMode::SingleWindow) {
        dropdownOpen_ = false;
        sfxPopoverOpen_ = false;
        flyoutDirty_ = true;
    }

    // 2. Liquid Tab Pill & Tab Content Crossfade/Slide
    approachTrack(tabIndicatorPos_, static_cast<float>(activeTab_), 20.0f);
    approachTrack(tabSlideOffset_, 0.0f, 18.0f);
    approachTrack(tabFadeAlpha_, 1.0f, 16.0f);

    // 3. Smooth Theme Accent & Hero Mood Color Crossfade
    UpdateDwmThemeMode(ResolveThemeMode(s.uiTheme, cachedSysLightTheme_));
    const uint32_t acc = AdjustAccentForLightTheme(
        ResolveAdaptiveUiAccentRgb(s.themePalette, s.kind, host_->GetWindowsAccentRgb(), host_->GetWallpaperAccentRgb()),
        isLightTheme_);
    approachTrack(accentR_, static_cast<float>((acc >> 16) & 0xFFu) / 255.0f, 12.0f);
    approachTrack(accentG_, static_cast<float>((acc >> 8) & 0xFFu) / 255.0f, 12.0f);
    approachTrack(accentB_, static_cast<float>(acc & 0xFFu) / 255.0f, 12.0f);

    float tR = 0.12f, tG = 0.17f, tB = 0.24f;
    GetWeatherMoodRgb(s.kind, &tR, &tG, &tB);
    approachTrack(moodTopR_, tR, 7.0f);
    approachTrack(moodTopG_, tG, 7.0f);
    approachTrack(moodTopB_, tB, 7.0f);

    // 4. Individual Spring Toggle Switch Knobs
    const bool toggles[32] = {
        s.bottomEdgeSnow,
        s.dayNightTint, s.rimeFrost, s.icicles, s.windowDroplets,
        s.cursorWind, s.clickRipple, s.typingBreeze, s.stormLightning,
        s.audioReactive,
        s.autoPauseFullscreen, s.batterySaver, s.globalHotkeys, s.perAppRules,
        s.liveWeather, s.hideInCapture, startWithWindowsCached_, s.ambientSound,
        s.desktopWidget, s.zenDimWallpaper, s.zenShowDiorama, s.ambientChime,
        s.zenAutoAmbient, s.scheduleEnabled, s.zenBreathingPacer, s.pomoBreakAtmosphere,
        s.interactiveSfx, s.sfxFrostWipe, s.sfxIcicleSnap, s.sfxClickRipple,
        s.sfxDiorama, s.sfxUiFeedback
    };
    for (size_t i = 0; i < 32; ++i) {
        approachTrack(toggleAnim_[i], toggles[i] ? 1.0f : 0.0f, 22.0f);
    }

    // 5. Smooth Spring Sliders + Thumb Hover Expansion
    const float sliderTargets[17] = {
        (static_cast<float>(s.particleCount) - 50.0f) / 1450.0f,
        (s.fallSpeed - 0.30f) / 2.20f,
        (s.windDirection + 1.00f) * 0.5f,
        s.gustiness,
        (s.particleSize - 0.50f) / 1.30f,
        (s.particleOpacity - 0.25f) / 0.75f,
        (s.accumSpeed - 0.20f) / 2.30f,
        (s.maxPileScale - 0.40f) / 1.40f,
        (s.audioSensitivity - 0.25f) / 2.25f,
        (s.ambientSoundVolume - 0.05f) / 0.95f,
        (s.dioramaOffsetX + 1.00f) * 0.5f,
        s.ambientMixRain,
        s.ambientMixFire,
        s.ambientMixWind,
        s.ambientMixCrickets,
        s.ambientMixOcean,
        s.ambientMixFocus
    };
    for (int i = 0; i < 17; ++i) {
        const float spd = (activeSlider_ == static_cast<SliderId>(i)) ? 42.0f : 18.0f;
        approachTrack(sliderVisual_[i], std::clamp(sliderTargets[i], 0.0f, 1.0f), spd);
        if (i < 11) {
            const bool hov = (activeSlider_ == static_cast<SliderId>(i)) ||
                             (activeTab_ == FlyoutTab::Weather && i < 8 && hoveredControlId_ == 140 + i) ||
                             (activeTab_ == FlyoutTab::Effects && i == 8 && hoveredControlId_ == 228) ||
                             (activeTab_ == FlyoutTab::Effects && i == 9 && hoveredControlId_ == 260) ||
                             (activeTab_ == FlyoutTab::Scene && i == 10 && hoveredControlId_ == 288);
            approachTrack(sliderHoverAnim_[i], hov ? 1.0f : 0.0f, 20.0f);
        }
    }

    // 6. Live Audio Calibration Meter smoothing (only actively animates when audio signal or decay is present)
    {
        float rawEnergy = 0.0f;
        float rawBeat = 0.0f;
        bool sig = false;
        if (s.audioReactive && !s.manualPaused) {
            host_->GetLiveAudioMeter(&rawEnergy, &rawBeat, &sig);
        }
        const bool newSig = s.audioReactive && !s.manualPaused && sig;
        if (newSig != audioUiSignal_) {
            audioUiSignal_ = newSig;
            anySpringMoved = true;
        }
        approachTrack(audioUiLevel_, audioUiSignal_ ? rawEnergy : 0.0f, 24.0f);
        approachTrack(audioUiBeat_, audioUiSignal_ ? rawBeat : 0.0f, 22.0f);
    }

    // 7. Live Micro-Particles inside Hero Atmosphere Card (scaled to active weather & paused state)
    if (!s.manualPaused) {
        const float hL = kRectHeroCard.left;
        const float hR = kRectHeroCard.right;
        const float hT = kRectHeroCard.top;
        const float hB = kRectHeroCard.bottom;
        const float hW = hR - hL;
        const float hH = hB - hT;
        const bool isEmbers = (s.kind == WeatherKind::Embers || s.kind == WeatherKind::Bokeh);
        const bool isFireflies = (s.kind == WeatherKind::Fireflies);
        const bool isRain = (s.kind == WeatherKind::Rain);
        const bool isNight = (s.kind == WeatherKind::Starfall || s.kind == WeatherKind::Aurora);
        const float speedMul = isRain ? 3.8f : (isNight ? 0.16f : (isFireflies ? 0.25f : 0.95f));

        for (auto& p : headerParticles_) {
            const float sway = isRain ? 0.0f : (std::sin(animClock_ * 1.9f + p.phase) * 9.0f);
            p.x += (s.windDirection * 34.0f + sway) * cDt;
            const float dy = isFireflies ? (std::cos(animClock_ * 1.4f + p.phase) * 14.0f)
                                         : (isEmbers ? -p.vy * (s.kind == WeatherKind::Bokeh ? 0.35f : 0.85f) : p.vy * speedMul);
            p.y += dy * cDt;
            if (p.x < hL) p.x += hW;
            if (p.x > hR) p.x -= hW;
            if (p.y < hT) p.y += hH;
            if (p.y > hB) p.y -= hH;
        }
    }

    springsActive_ = anySpringMoved;

    bool caretFlipped = false;
    if (editingCity_) {
        const bool caretOn = (static_cast<int>(animClock_ * 2.2f) & 1) == 0;
        if (caretOn != lastCaretOn_) {
            lastCaretOn_ = caretOn;
            caretFlipped = true;
        }
    }

    // Repaint immediately at Native Hz during interactive transitions/drags/hovers/edits;
    // throttle pure background hero-particle repainting to 60 Hz; and emit 0 repaints when paused & settled!
    const bool immediatePaint = flyoutDirty_ || anySpringMoved || closingAnim_ ||
                                (activeSlider_ != SliderId::None) || caretFlipped;
    bool shouldPaint = immediatePaint;
    if (!shouldPaint && !s.manualPaused) {
        ambientPaintAccum_ += cDt;
        if (ambientPaintAccum_ >= (1.0f / 60.0f)) {
            ambientPaintAccum_ = 0.0f;
            shouldPaint = true;
        }
    }

    if (shouldPaint) {
        flyoutDirty_ = false;
        ambientPaintAccum_ = 0.0f;
        RenderFlyout();
        return true;
    }
    return false;
}

bool TrayUI::EnsureFlyoutRenderResources() noexcept {
    if (renderTarget_ && brush_) return true;
    if (!d2dFactory_ || !flyoutHwnd_) return false;

    RECT rc{};
    GetClientRect(flyoutHwnd_, &rc);
    const UINT widthPx = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    const UINT heightPx = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          hasSystemBackdrop_ ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE),
        96.0f * dpiScale_,
        96.0f * dpiScale_);

    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        flyoutHwnd_,
        D2D1::SizeU(widthPx, heightPx),
        D2D1_PRESENT_OPTIONS_IMMEDIATELY);

    HRESULT hr = d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, renderTarget_.ReleaseAndGetAddressOf());
    if (FAILED(hr) && hasSystemBackdrop_) {
        // Automatic fallback to opaque D2D if GPU driver rejects premultiplied HwndRenderTarget.
        hasSystemBackdrop_ = false;
        rtProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
        hr = d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, renderTarget_.ReleaseAndGetAddressOf());
    }
    if (FAILED(hr)) {
        return false;
    }

    renderTarget_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    renderTarget_->SetTextAntialiasMode(hasSystemBackdrop_ ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE
                                                           : D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    if (FAILED(renderTarget_->CreateSolidColorBrush(HexColor(kColTextPrimary), brush_.ReleaseAndGetAddressOf()))) {
        renderTarget_.Reset();
        return false;
    }
    return true;
}

void TrayUI::ReleaseFlyoutRenderResources() noexcept {
    heroGradBrush_.Reset();
    heroGradR_ = -1.0f;
    heroGradG_ = -1.0f;
    heroGradB_ = -1.0f;
    brush_.Reset();
    renderTarget_.Reset();
}

D2D1_POINT_2F TrayUI::ClientPxToDip(int pxX, int pxY) const noexcept {
    const float inv = (dpiScale_ > 0.01f) ? (1.0f / dpiScale_) : 1.0f;
    return D2D1::Point2F(static_cast<float>(pxX) * inv, static_cast<float>(pxY) * inv);
}

void TrayUI::DrawWeatherHeroIcon(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, WeatherKind kind, bool lightning, D2D1_COLOR_F col, bool isLight) noexcept {
    br->SetColor(isLight ? D2D1::ColorF(0.08f, 0.12f, 0.22f, 0.08f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 19.0f, 19.0f), br);
    br->SetColor(isLight ? D2D1::ColorF(0.08f, 0.12f, 0.22f, 0.16f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 19.0f, 19.0f), br, 1.0f);

    br->SetColor(col);
    if (kind == WeatherKind::Snow) {
        for (int arm = 0; arm < 3; ++arm) {
            const float ang = static_cast<float>(arm) * (3.14159265f / 3.0f);
            const float dx = std::cos(ang) * 9.0f;
            const float dy = std::sin(ang) * 9.0f;
            rt->DrawLine(D2D1::Point2F(cx - dx, cy - dy), D2D1::Point2F(cx + dx, cy + dy), br, 1.6f);
        }
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.2f, 2.2f), br);
    } else if (kind == WeatherKind::Rain) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 9.0f, cy - 6.0f, cx + 9.0f, cy + 1.0f), 3.5f, 3.5f), br);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.0f, cy - 5.5f), 5.0f, 4.5f), br);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 4.0f, cy - 3.5f), 3.8f, 3.5f), br);
        if (lightning) {
            br->SetColor(HexColor(0xFDE047u));
            rt->DrawLine(D2D1::Point2F(cx + 1.0f, cy + 1.0f), D2D1::Point2F(cx - 2.0f, cy + 6.0f), br, 1.6f);
            rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy + 6.0f), D2D1::Point2F(cx + 2.0f, cy + 10.5f), br, 1.5f);
        } else {
            for (int d = -1; d <= 1; ++d) {
                const float rx = cx + static_cast<float>(d) * 5.0f;
                rt->DrawLine(D2D1::Point2F(rx + 1.0f, cy + 4.0f), D2D1::Point2F(rx - 1.0f, cy + 9.5f), br, 1.5f);
            }
        }
    } else if (kind == WeatherKind::Leaves) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - 1.0f), 7.5f, 5.2f), br);
        br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f));
        rt->DrawLine(D2D1::Point2F(cx - 5.0f, cy + 4.0f), D2D1::Point2F(cx + 5.5f, cy - 5.5f), br, 1.3f);
    } else if (kind == WeatherKind::Sakura) {
        for (int p = 0; p < 5; ++p) {
            const float ang = static_cast<float>(p) * (6.283185f / 5.0f) - 1.5708f;
            const float px = cx + std::cos(ang) * 5.2f;
            const float py = cy + std::sin(ang) * 5.2f;
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), 3.3f, 3.3f), br);
        }
        br->SetColor(HexColor(0xFEF3C7u));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.1f, 2.1f), br);
    } else if (kind == WeatherKind::Embers) {
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 2.0f), 5.5f, 7.2f), br);
        br->SetColor(HexColor(0xFEF08Au));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 3.5f), 2.8f, 3.8f), br);
    } else if (kind == WeatherKind::Aurora) {
        for (int w = 0; w < 3; ++w) {
            const float yOff = static_cast<float>(w - 1) * 4.2f;
            br->SetColor(D2D1::ColorF(col.r, col.g, col.b, 0.92f - static_cast<float>(w) * 0.22f));
            rt->DrawLine(D2D1::Point2F(cx - 9.0f, cy + yOff + 2.0f), D2D1::Point2F(cx, cy + yOff - 3.0f), br, 1.8f);
            rt->DrawLine(D2D1::Point2F(cx, cy + yOff - 3.0f), D2D1::Point2F(cx + 9.0f, cy + yOff + 1.5f), br, 1.8f);
        }
    } else if (kind == WeatherKind::Fireflies) {
        br->SetColor(D2D1::ColorF(col.r, col.g, col.b, 0.30f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 3.5f, cy - 2.0f), 6.2f, 6.2f), br);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 5.0f, cy + 3.5f), 4.2f, 4.2f), br);
        br->SetColor(HexColor(0xFEF9C3u));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 3.5f, cy - 2.0f), 2.5f, 2.5f), br);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 5.0f, cy + 3.5f), 1.8f, 1.8f), br);
    } else if (kind == WeatherKind::Dandelion) {
        rt->DrawLine(D2D1::Point2F(cx, cy - 1.5f), D2D1::Point2F(cx, cy + 8.5f), br, 1.4f);
        for (int k = -2; k <= 2; ++k) {
            const float ang = -1.5708f + static_cast<float>(k) * 0.42f;
            rt->DrawLine(D2D1::Point2F(cx, cy - 1.5f), D2D1::Point2F(cx + std::cos(ang) * 7.8f, cy - 1.5f + std::sin(ang) * 7.8f), br, 1.15f);
        }
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 8.5f), 1.8f, 2.5f), br);
    } else if (kind == WeatherKind::Bokeh) {
        br->SetColor(D2D1::ColorF(col.r, col.g, col.b, 0.32f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 3.5f, cy - 1.5f), 6.5f, 6.5f), br);
        br->SetColor(D2D1::ColorF(col.r, col.g, col.b, 0.72f));
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 3.5f, cy - 1.5f), 6.5f, 6.5f), br, 1.1f);
        br->SetColor(HexColor(0xF9A8D4u, 0.36f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 4.5f, cy + 3.5f), 4.5f, 4.5f), br);
        br->SetColor(HexColor(0xF9A8D4u, 0.75f));
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 4.5f, cy + 3.5f), 4.5f, 4.5f), br, 1.0f);
    } else {
        rt->DrawLine(D2D1::Point2F(cx - 8.5f, cy), D2D1::Point2F(cx + 8.5f, cy), br, 1.6f);
        rt->DrawLine(D2D1::Point2F(cx, cy - 8.5f), D2D1::Point2F(cx, cy + 8.5f), br, 1.6f);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.6f, 2.6f), br);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 6.5f, cy - 6.0f), 1.4f, 1.4f), br);
    }
}

void TrayUI::RenderFlyout() noexcept {
    if (!host_ || !EnsureFlyoutRenderResources()) return;
    RenderFlyoutTo(renderTarget_.Get(), brush_.Get());
}

void TrayUI::RenderFlyoutTo(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br) noexcept {
    if (!host_ || !rt || !br) return;

    const AppSettings& s = host_->GetAppSettings();
    const bool tr = IsTurkishUi(s.uiLanguage);
    const bool light = ResolveThemeMode(s.uiTheme, cachedSysLightTheme_);
    UpdateDwmThemeMode(light);

    const EngineStats stats = host_->GetEngineStats();
    const bool autoPausedFs = host_->IsFullscreenAutoPaused();
    const uint32_t nativeHz = host_->GetNativeRefreshHz();
    const PomodoroState pomoState = host_->GetPomodoroState();
    const D2D1_COLOR_F accentCol = D2D1::ColorF(accentR_, accentG_, accentB_, 1.0f);
    const float openEase = 1.0f - (1.0f - std::clamp(openAnim_, 0.0f, 1.0f)) * (1.0f - std::clamp(openAnim_, 0.0f, 1.0f));

    // Handcrafted Warm Stone / Obsidian Fluent 2 Acrylic Theme Tokens (Zero generic slate/purple slop)
    const uint32_t colTextPrimary   = light ? 0x18171Cu : 0xF6F5F2u;
    const uint32_t colTextSecondary = light ? 0x4A4852u : 0xB8B5BEu;
    const uint32_t colTextMuted     = light ? 0x6B6874u : 0x8A8792u;
    const uint32_t colWarn          = light ? 0xB45309u : kColWarning;
    const uint32_t colDropdownBg    = light ? 0xF8F7F4u : 0x18181Cu;
    const D2D1_COLOR_F colCardFill  = light ? D2D1::ColorF(1.0f, 0.996f, 0.988f, 0.68f)
                                            : D2D1::ColorF(1.0f, 0.99f, 0.98f, 0.036f);
    const D2D1_COLOR_F colCardStroke= light ? D2D1::ColorF(0.11f, 0.10f, 0.09f, 0.095f)
                                            : D2D1::ColorF(1.0f, 0.99f, 0.98f, 0.068f);
    const D2D1_COLOR_F colHairline  = light ? D2D1::ColorF(0.11f, 0.10f, 0.09f, 0.068f)
                                            : D2D1::ColorF(1.0f, 0.99f, 0.98f, 0.052f);

    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    // Warm Alabaster Paper (Light) vs. Warm Charcoal Obsidian (Dark) Acrylic surface
    if (light) {
        rt->Clear(hasSystemBackdrop_
                      ? D2D1::ColorF(0.958f, 0.953f, 0.941f, 0.86f)
                      : D2D1::ColorF(0.955f, 0.950f, 0.938f, 1.00f));
    } else {
        rt->Clear(hasSystemBackdrop_
                      ? D2D1::ColorF(0.072f, 0.072f, 0.082f, 0.84f)
                      : D2D1::ColorF(0.078f, 0.078f, 0.088f, 1.00f));
    }

    bool pushedOpenFade = false;
    const float contentAlpha = 0.68f + 0.32f * openEase;
    if (contentAlpha < 0.995f) {
        const D2D1_LAYER_PARAMETERS lp = D2D1::LayerParameters(
            D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::Matrix3x2F::Identity(), std::clamp(contentAlpha, 0.68f, 1.0f), nullptr, D2D1_LAYER_OPTIONS_NONE);
        rt->PushLayer(&lp, nullptr);
        pushedOpenFade = true;
    }

    auto fillRR = [&](const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c) {
        br->SetColor(c);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br);
    };
    auto strokeRR = [&](const D2D1_RECT_F& r, float rad, D2D1_COLOR_F c, float w = 1.0f) {
        br->SetColor(c);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br, w);
    };
    auto drawTxt = [&](const wchar_t* text, IDWriteTextFormat* fmt, const D2D1_RECT_F& r, D2D1_COLOR_F c) {
        if (!text || !fmt) return;
        br->SetColor(c);
        rt->DrawText(text, static_cast<UINT32>(std::wcslen(text)), fmt, r, br);
    };
    auto drawCard = [&](const D2D1_RECT_F& r, float rad = 12.0f) {
        fillRR(r, rad, colCardFill);
        strokeRR(r, rad, colCardStroke, 1.0f);
    };
    auto drawHairline = [&](float x0, float x1, float y) {
        br->SetColor(colHairline);
        rt->DrawLine(D2D1::Point2F(x0, y), D2D1::Point2F(x1, y), br, 1.0f);
    };

    const bool anyPopoverOpen = dropdownOpen_ || sfxPopoverOpen_;

    // Tactile Fluent Pill Button (soft frosted elevation when selected — crisp in both Dark & Light!)
    auto drawPill = [&](const D2D1_RECT_F& r, const wchar_t* label, bool selected, uint32_t dotRgb = 0u, bool softAccent = false) {
        const bool hov = !anyPopoverOpen && PtInRectDip(hoverDip_.x, hoverDip_.y, r);
        if (selected) {
            if (light) {
                fillRR(r, 8.0f, softAccent ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.16f)
                                           : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.92f));
                strokeRR(r, 8.0f, softAccent ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.52f)
                                             : D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.18f), 1.0f);
            } else {
                fillRR(r, 8.0f, softAccent ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.22f)
                                           : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.135f));
                strokeRR(r, 8.0f, softAccent ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.50f)
                                             : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f), 1.0f);
            }
        } else {
            if (light) {
                fillRR(r, 8.0f, D2D1::ColorF(0.08f, 0.11f, 0.18f, hov ? 0.085f : 0.042f));
                if (hov) strokeRR(r, 8.0f, D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.12f), 1.0f);
            } else {
                fillRR(r, 8.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.085f : 0.032f));
                if (hov) strokeRR(r, 8.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f), 1.0f);
            }
        }
        if (dotRgb != 0u) {
            const float cy = 0.5f * (r.top + r.bottom);
            const uint32_t visDot = AdjustAccentForLightTheme(dotRgb, light);
            br->SetColor(HexColor(visDot, selected ? 1.0f : 0.78f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(r.left + 10.0f, cy), selected ? 3.2f : 2.6f, selected ? 3.2f : 2.6f), br);
            drawTxt(label, fmtBodyMed_.Get(), D2D1::RectF(r.left + 18.0f, r.top, r.right - 5.0f, r.bottom),
                    selected ? HexColor(colTextPrimary) : HexColor(hov ? colTextPrimary : colTextSecondary));
        } else {
            drawTxt(label, fmtCenter_.Get(), r,
                    selected ? HexColor(colTextPrimary) : HexColor(hov ? colTextPrimary : colTextMuted));
        }
    };

    // Animated Spring Fluent Toggle Row
    auto drawToggleRow = [&](const D2D1_RECT_F& r, const wchar_t* label, int animIdx, bool suppressHover = false) {
        const bool hov = !suppressHover && !anyPopoverOpen && PtInRectDip(hoverDip_.x, hoverDip_.y, r);
        const float t = std::clamp(toggleAnim_[static_cast<size_t>(animIdx)], 0.0f, 1.0f);
        if (hov) {
            fillRR(r, 7.0f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.055f)
                                  : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.055f));
        }
        const D2D1_COLOR_F txtCol = light
            ? D2D1::ColorF(0.28f - 0.19f * t, 0.30f - 0.19f * t, 0.36f - 0.21f * t, 1.0f)
            : D2D1::ColorF(0.75f + 0.21f * t, 0.77f + 0.19f * t, 0.81f + 0.16f * t, 1.0f);
        drawTxt(label, fmtBody_.Get(), D2D1::RectF(r.left + 8.0f, r.top, r.right - 46.0f, r.bottom), txtCol);

        const float midY = 0.5f * (r.top + r.bottom);
        const D2D1_RECT_F sw = D2D1::RectF(r.right - 38.0f, midY - 8.5f, r.right - 8.0f, midY + 8.5f);
        const D2D1_COLOR_F trackCol = light
            ? D2D1::ColorF(0.74f + (accentR_ - 0.74f) * t, 0.77f + (accentG_ - 0.77f) * t, 0.82f + (accentB_ - 0.82f) * t, 0.82f + 0.16f * t)
            : D2D1::ColorF(0.20f + (accentR_ - 0.20f) * t, 0.22f + (accentG_ - 0.22f) * t, 0.26f + (accentB_ - 0.26f) * t, 0.45f + 0.45f * t);
        fillRR(sw, 8.5f, trackCol);
        strokeRR(sw, 8.5f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.12f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f + 0.08f * t), 1.0f);

        const float knobX = (sw.left + 8.5f) + t * ((sw.right - 8.5f) - (sw.left + 8.5f));
        const float knobR = hov ? 6.0f : 5.4f;
        br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, light ? 0.98f : (0.88f + 0.12f * t)));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, midY), knobR, knobR), br);
    };

    // Silky Fluent Spring Slider Row
    auto drawSliderRow = [&](const D2D1_RECT_F& r, const wchar_t* label, int sliderIdx, const wchar_t* valStr) {
        const float frac = sliderVisual_[static_cast<size_t>(sliderIdx)];
        const float hovA = sliderHoverAnim_[static_cast<size_t>(sliderIdx)];
        const D2D1_COLOR_F lblCol = light
            ? D2D1::ColorF(0.32f - 0.22f * hovA, 0.34f - 0.22f * hovA, 0.40f - 0.24f * hovA, 1.0f)
            : D2D1::ColorF(0.72f + 0.24f * hovA, 0.74f + 0.22f * hovA, 0.79f + 0.18f * hovA, 1.0f);
        drawTxt(label, fmtBody_.Get(), D2D1::RectF(r.left, r.top, kSliderTrackLeft - 8.0f, r.bottom), lblCol);

        const float midY = 0.5f * (r.top + r.bottom);
        const float fillX = kSliderTrackLeft + std::clamp(frac, 0.0f, 1.0f) * (kSliderTrackRight - kSliderTrackLeft);
        fillRR(D2D1::RectF(kSliderTrackLeft, midY - 2.0f, kSliderTrackRight, midY + 2.0f), 2.0f,
               light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.14f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f));
        fillRR(D2D1::RectF(kSliderTrackLeft, midY - 2.0f, fillX, midY + 2.0f), 2.0f, D2D1::ColorF(accentR_, accentG_, accentB_, 0.92f));

        const float outerR = 5.4f + 1.5f * hovA;
        br->SetColor(light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.24f) : D2D1::ColorF(0.14f, 0.15f, 0.18f, 1.0f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fillX, midY), outerR + 1.0f, outerR + 1.0f), br);
        br->SetColor(D2D1::ColorF(0.99f, 0.99f, 1.00f, 1.0f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fillX, midY), outerR, outerR), br);
        br->SetColor(D2D1::ColorF(accentR_, accentG_, accentB_, 0.96f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fillX, midY), 2.2f + 0.7f * hovA, 2.2f + 0.7f * hovA), br);

        drawTxt(valStr, fmtRight_.Get(), D2D1::RectF(kSliderTrackRight + 4.0f, r.top, r.right, r.bottom), HexColor(colTextSecondary));
    };

    // =========================================================================
    // 1. LIVING HERO ATMOSPHERE CARD (Cached gradient brush = 0 per-frame COM churn!)
    // =========================================================================
    {
        ID2D1LinearGradientBrush* gradToUse = nullptr;
        ComPtr<ID2D1LinearGradientBrush> tempGrad;
        const bool isLiveRt = (rt == renderTarget_.Get());
        const float topR = light ? (0.74f + moodTopR_ * 0.72f) : moodTopR_;
        const float topG = light ? (0.76f + moodTopG_ * 0.72f) : moodTopG_;
        const float topB = light ? (0.80f + moodTopB_ * 0.72f) : moodTopB_;
        const bool gradColorDirty = !heroGradBrush_ ||
                                    std::abs(topR - heroGradR_) > 0.001f ||
                                    std::abs(topG - heroGradG_) > 0.001f ||
                                    std::abs(topB - heroGradB_) > 0.001f;

        if (!isLiveRt || gradColorDirty) {
            const D2D1_GRADIENT_STOP hStops[2] = {
                {0.0f, D2D1::ColorF(std::min(1.0f, topR), std::min(1.0f, topG), std::min(1.0f, topB), light ? 0.90f : 0.88f)},
                {1.0f, light ? D2D1::ColorF(0.98f, 0.985f, 1.00f, 0.82f) : D2D1::ColorF(0.09f, 0.095f, 0.115f, 0.72f)}
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt->CreateGradientStopCollection(hStops, 2, sc.ReleaseAndGetAddressOf()))) {
                const auto gradProps = D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(kRectHeroCard.left, kRectHeroCard.top),
                    D2D1::Point2F(kRectHeroCard.right, kRectHeroCard.bottom));
                if (isLiveRt) {
                    if (SUCCEEDED(rt->CreateLinearGradientBrush(gradProps, sc.Get(), heroGradBrush_.ReleaseAndGetAddressOf()))) {
                        heroGradR_ = topR;
                        heroGradG_ = topG;
                        heroGradB_ = topB;
                    }
                } else {
                    rt->CreateLinearGradientBrush(gradProps, sc.Get(), tempGrad.ReleaseAndGetAddressOf());
                }
            }
        }
        gradToUse = isLiveRt ? heroGradBrush_.Get() : tempGrad.Get();
        if (gradToUse) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(kRectHeroCard, 14.0f, 14.0f), gradToUse);
        } else {
            fillRR(kRectHeroCard, 14.0f, D2D1::ColorF(std::min(1.0f, topR), std::min(1.0f, topG), std::min(1.0f, topB), 0.85f));
        }

        // Clipped live ambient micro-particles inside hero card (gently attenuated behind title text for crisp legibility)
        rt->PushAxisAlignedClip(kRectHeroCard, D2D1_ANTIALIAS_MODE_ALIASED);
        for (const auto& p : headerParticles_) {
            const bool behindText = (p.x >= 72.0f && p.x <= 232.0f && p.y >= 30.0f && p.y <= 84.0f);
            const float textAtten = behindText ? 0.25f : 0.65f;
            const float opa = (s.manualPaused ? (p.alpha * 0.25f) : p.alpha) * textAtten;
            if (s.kind == WeatherKind::Rain) {
                br->SetColor(light ? D2D1::ColorF(0.18f, 0.45f, 0.82f, opa * 0.85f) : D2D1::ColorF(0.75f, 0.88f, 1.0f, opa * 0.85f));
                rt->DrawLine(D2D1::Point2F(p.x, p.y), D2D1::Point2F(p.x - s.windDirection * 3.5f, p.y - 7.5f), br, 1.0f);
            } else if (s.kind == WeatherKind::Embers) {
                br->SetColor(D2D1::ColorF(0.95f, 0.48f, 0.12f, opa));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size, p.size), br);
            } else if (s.kind == WeatherKind::Sakura) {
                br->SetColor(D2D1::ColorF(0.92f, 0.44f, 0.68f, opa));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size * 1.15f, p.size * 0.72f), br);
            } else if (s.kind == WeatherKind::Leaves) {
                br->SetColor(D2D1::ColorF(0.88f, 0.42f, 0.14f, opa));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size * 1.25f, p.size * 0.75f), br);
            } else if (s.kind == WeatherKind::Aurora) {
                br->SetColor(D2D1::ColorF(0.10f, 0.72f, 0.56f, opa * 0.70f));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size * 1.8f, p.size * 0.9f), br);
            } else if (s.kind == WeatherKind::Fireflies) {
                const float fl = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(animClock_ * 2.2f + p.phase));
                br->SetColor(light ? D2D1::ColorF(0.45f, 0.68f, 0.10f, opa * fl) : D2D1::ColorF(0.84f, 0.96f, 0.34f, opa * fl));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size * 1.3f, p.size * 1.3f), br);
            } else if (s.kind == WeatherKind::Bokeh) {
                br->SetColor(D2D1::ColorF(0.94f, 0.62f, 0.38f, opa * 0.42f));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size * 2.8f, p.size * 2.8f), br);
            } else {
                br->SetColor(light ? D2D1::ColorF(0.28f, 0.55f, 0.85f, opa * 0.75f) : D2D1::ColorF(0.94f, 0.97f, 1.0f, opa));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size, p.size), br);
            }
        }
        rt->PopAxisAlignedClip();
        strokeRR(kRectHeroCard, 14.0f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.11f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.11f), 1.0f);

        // Hero Weather Icon + Preset Name + Live Subtitle
        DrawWeatherHeroIcon(rt, br, 46.0f, 60.0f, s.kind, s.stormLightning, accentCol, light);
        drawTxt(GetPresetDisplayName(s.preset, s.kind, tr), fmtHero_.Get(),
                D2D1::RectF(74.0f, 34.0f, 230.0f, 62.0f), HexColor(colTextPrimary));

        wchar_t heroSub[96]{};
        if (s.manualPaused) {
            wcsncpy_s(heroSub, Tr(tr, L"Paused · 0% GPU", L"Duraklatıldı · %0 GPU"), _TRUNCATE);
        } else if (autoPausedFs) {
            wcsncpy_s(heroSub, Tr(tr, L"Fullscreen auto-pause", L"Tam ekran duraklatma"), _TRUNCATE);
        } else if (s.targetMode == TargetMode::DesktopOnly) {
            swprintf_s(heroSub, Tr(tr, L"%u particles · Desktop only · %u Hz", L"%u parçacık · Sadece masaüstü · %u Hz"), s.particleCount, nativeHz);
        } else {
            swprintf_s(heroSub, Tr(tr, L"%u particles · %u Hz native", L"%u parçacık · %u Hz doğal"), s.particleCount, nativeHz);
        }
        drawTxt(heroSub, fmtCaption_.Get(), D2D1::RectF(74.0f, 62.0f, 360.0f, 82.0f), HexColor(colTextSecondary));

        // 4 Minimal Circular Icon Buttons (Pomodoro Focus 25m, Pause/Play, Pin, Close)
        auto drawIconCircle = [&](const D2D1_RECT_F& r, bool active) -> bool {
            const bool hov = !anyPopoverOpen && PtInRectDip(hoverDip_.x, hoverDip_.y, r);
            if (light) {
                fillRR(r, 14.0f, active ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.22f)
                                        : D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.85f : 0.52f));
                strokeRR(r, 14.0f, active ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.55f)
                                          : D2D1::ColorF(0.08f, 0.11f, 0.18f, hov ? 0.20f : 0.10f), 1.0f);
            } else {
                fillRR(r, 14.0f, active ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.28f)
                                        : D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.14f : 0.06f));
                strokeRR(r, 14.0f, active ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.55f)
                                          : D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.18f : 0.08f), 1.0f);
            }
            return hov;
        };

        // Cozy 25-min Pomodoro Focus Timer icon (clean minimalist stopwatch)
        {
            const bool activePomo = (pomoState.active && pomoState.remainingSec > 0);
            const bool hov = drawIconCircle(kRectFocusBtn, activePomo);
            const float cx = 0.5f * (kRectFocusBtn.left + kRectFocusBtn.right);
            const float cy = 0.5f * (kRectFocusBtn.top + kRectFocusBtn.bottom);
            br->SetColor(activePomo ? accentCol : HexColor(hov ? colTextPrimary : colTextSecondary));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 0.8f), 5.2f, 5.2f), br, 1.4f);
            rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy - 6.0f), D2D1::Point2F(cx + 2.0f, cy - 6.0f), br, 1.4f);
            rt->DrawLine(D2D1::Point2F(cx, cy + 0.8f), D2D1::Point2F(cx, cy - 2.2f), br, 1.4f);
            rt->DrawLine(D2D1::Point2F(cx, cy + 0.8f), D2D1::Point2F(cx + 2.5f, cy + 1.8f), br, 1.3f);
        }
        // Pause / Play vector icon
        {
            const bool hov = drawIconCircle(kRectPauseBtn, s.manualPaused);
            const float cx = 0.5f * (kRectPauseBtn.left + kRectPauseBtn.right);
            const float cy = 0.5f * (kRectPauseBtn.top + kRectPauseBtn.bottom);
            br->SetColor(s.manualPaused ? accentCol : HexColor(hov ? colTextPrimary : colTextSecondary));
            if (s.manualPaused) {
                rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy - 4.5f), D2D1::Point2F(cx + 4.5f, cy), br, 1.8f);
                rt->DrawLine(D2D1::Point2F(cx + 4.5f, cy), D2D1::Point2F(cx - 3.0f, cy + 4.5f), br, 1.8f);
                rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy + 4.5f), D2D1::Point2F(cx - 3.0f, cy - 4.5f), br, 1.8f);
            } else {
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 4.0f, cy - 4.5f, cx - 1.4f, cy + 4.5f), 1.0f, 1.0f), br);
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + 1.4f, cy - 4.5f, cx + 4.0f, cy + 4.5f), 1.0f, 1.0f), br);
            }
        }
        // Thumbtack Pin icon
        {
            const bool hov = drawIconCircle(kRectPinBtn, pinned_);
            const float cx = 0.5f * (kRectPinBtn.left + kRectPinBtn.right);
            const float cy = 0.5f * (kRectPinBtn.top + kRectPinBtn.bottom);
            br->SetColor(pinned_ ? accentCol : HexColor(hov ? colTextPrimary : colTextSecondary));
            rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy - 4.4f), D2D1::Point2F(cx + 3.2f, cy - 4.4f), br, 1.6f);
            rt->FillRectangle(D2D1::RectF(cx - 2.0f, cy - 4.0f, cx + 2.0f, cy + 0.6f), br);
            rt->DrawLine(D2D1::Point2F(cx - 4.2f, cy + 1.0f), D2D1::Point2F(cx + 4.2f, cy + 1.0f), br, 1.6f);
            rt->DrawLine(D2D1::Point2F(cx, cy + 1.2f), D2D1::Point2F(cx, cy + 5.6f), br, 1.4f);
        }
        // Close icon
        {
            const bool hov = drawIconCircle(kRectCloseBtn, false);
            const float cx = 0.5f * (kRectCloseBtn.left + kRectCloseBtn.right);
            const float cy = 0.5f * (kRectCloseBtn.top + kRectCloseBtn.bottom);
            br->SetColor(HexColor(hov ? colTextPrimary : colTextSecondary));
            rt->DrawLine(D2D1::Point2F(cx - 3.8f, cy - 3.8f), D2D1::Point2F(cx + 3.8f, cy + 3.8f), br, 1.5f);
            rt->DrawLine(D2D1::Point2F(cx + 3.8f, cy - 3.8f), D2D1::Point2F(cx - 3.8f, cy + 3.8f), br, 1.5f);
        }
    }

    // =========================================================================
    // 2. 5-TAB LIQUID SPRING SEGMENTED RAIL (Weather | Effects | Scene | Focus | System)
    // =========================================================================
    {
        fillRR(kRectTabRail, 10.0f, light ? D2D1::ColorF(0.10f, 0.09f, 0.08f, 0.055f) : D2D1::ColorF(1.0f, 0.99f, 0.98f, 0.042f));
        strokeRR(kRectTabRail, 10.0f, colCardStroke, 1.0f);

        constexpr float innerPad = 3.0f;
        constexpr float tabW = (kContentW - innerPad * 2.0f) / 5.0f;
        const float indX = kPadX + innerPad + tabIndicatorPos_ * tabW;
        const D2D1_RECT_F indRect = D2D1::RectF(indX, 119.0f, indX + tabW, 145.0f);
        fillRR(indRect, 7.5f, light ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f) : D2D1::ColorF(1.0f, 0.99f, 0.98f, 0.13f));
        strokeRR(indRect, 7.5f, light ? D2D1::ColorF(0.10f, 0.09f, 0.08f, 0.13f) : D2D1::ColorF(1.0f, 0.99f, 0.98f, 0.15f), 1.0f);

        const wchar_t* kTabNames[5] = {
            Tr(tr, L"Weather", L"Hava"),
            Tr(tr, L"Effects", L"Efekt"),
            Tr(tr, L"Scene",   L"Sahne"),
            Tr(tr, L"Focus",   L"Odak"),
            Tr(tr, L"System",  L"Sistem")
        };
        for (int t = 0; t < 5; ++t) {
            const D2D1_RECT_F trRect = RectTab(t);
            const bool sel = (static_cast<int>(activeTab_) == t);
            const bool hov = !anyPopoverOpen && PtInRectDip(hoverDip_.x, hoverDip_.y, trRect);
            drawTxt(kTabNames[t], fmtCenter_.Get(), trRect,
                    sel ? HexColor(colTextPrimary) : HexColor(hov ? colTextSecondary : colTextMuted));
        }
    }

    // =========================================================================
    // 3. TAB CONTENT VIEWPORT (Smooth Native-Hz Horizontal Glide + Crossfade)
    // =========================================================================
    const D2D1_RECT_F tabClipRect = D2D1::RectF(0.0f, 152.0f, kFlyoutWidthDip, 612.0f);
    rt->PushAxisAlignedClip(tabClipRect, D2D1_ANTIALIAS_MODE_ALIASED);
    bool pushedTabFade = false;
    if (tabFadeAlpha_ < 0.992f) {
        const D2D1_LAYER_PARAMETERS tlp = D2D1::LayerParameters(
            tabClipRect, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::Matrix3x2F::Identity(), std::clamp(tabFadeAlpha_, 0.15f, 1.0f), nullptr, D2D1_LAYER_OPTIONS_NONE);
        rt->PushLayer(&tlp, nullptr);
        pushedTabFade = true;
    }
    if (std::abs(tabSlideOffset_) > 0.05f) {
        rt->SetTransform(D2D1::Matrix3x2F::Translation(tabSlideOffset_, 0.0f));
    }

    if (activeTab_ == FlyoutTab::Weather) {
        drawTxt(Tr(tr, L"Atmosphere", L"Atmosfer"), fmtSection_.Get(), D2D1::RectF(kPadX + 2.0f, 156.0f, 224.0f, 175.0f), HexColor(colTextMuted));
        drawPill(kRectAutoCycleBtn,
                 s.autoCyclePresets ? Tr(tr, L"Auto-Cycle On", L"Oto-Döngü Açık") : Tr(tr, L"Auto-Cycle", L"Oto-Döngü"),
                 s.autoCyclePresets, 0u, true);
        drawPill(kRectResetPhysBtn, Tr(tr, L"↺ Reset", L"↺ Sıfırla"), false);

        const wchar_t* kPresetLabels[13] = {
            Tr(tr, L"Gentle Snow", L"Hafif Kar"),
            Tr(tr, L"Heavy Snow",  L"Yoğun Kar"),
            Tr(tr, L"Blizzard",    L"Tipi"),
            Tr(tr, L"Light Rain",  L"Hafif Yağmur"),
            Tr(tr, L"Heavy Storm", L"Fırtına"),
            Tr(tr, L"Autumn",      L"Sonbahar"),
            L"Sakura",
            Tr(tr, L"Embers",      L"Közler"),
            Tr(tr, L"Starfall",    L"Yıldızlar"),
            L"Aurora",
            Tr(tr, L"Fireflies",   L"Ateş Böceği"),
            Tr(tr, L"Dandelion",   L"Karahindiba"),
            L"Lo-Fi Bokeh"
        };
        static constexpr PresetId kPresetIds[13] = {
            PresetId::GentleSnow, PresetId::HeavySnow, PresetId::Blizzard,
            PresetId::LightRain,  PresetId::HeavyStorm, PresetId::AutumnLeaves,
            PresetId::Sakura,     PresetId::NightEmbers, PresetId::Starfall,
            PresetId::Aurora,     PresetId::Fireflies,  PresetId::Dandelion,
            PresetId::LoFiBokeh
        };
        for (int i = 0; i < 13; ++i) {
            drawPill(RectPresetPill(i), kPresetLabels[i], s.preset == kPresetIds[i], GetPresetDotColor(i));
        }

        drawPill(kRectUserSlot1, s.userPresets[0].valid ? Tr(tr, L"Custom 1", L"Özel 1") : Tr(tr, L"Slot 1", L"Kayıt 1"), s.preset == PresetId::UserSlot1, s.userPresets[0].valid ? 0xFCD34Du : 0u, true);
        drawPill(kRectUserSave1, s.userPresets[0].valid ? L"★" : L"☆", s.userPresets[0].valid, 0u, true);
        drawPill(kRectUserSlot2, s.userPresets[1].valid ? Tr(tr, L"Custom 2", L"Özel 2") : Tr(tr, L"Slot 2", L"Kayıt 2"), s.preset == PresetId::UserSlot2, s.userPresets[1].valid ? 0xFCD34Du : 0u, true);
        drawPill(kRectUserSave2, s.userPresets[1].valid ? L"★" : L"☆", s.userPresets[1].valid, 0u, true);

        drawCard(kRectPhysicsCard, 12.0f);
        wchar_t valBuf[32]{};
        swprintf_s(valBuf, L"%u", s.particleCount);
        drawSliderRow(RectWeatherSlider(0), Tr(tr, L"Density",      L"Yoğunluk"),  0, valBuf);
        swprintf_s(valBuf, L"%.2f×", static_cast<double>(s.fallSpeed));
        drawSliderRow(RectWeatherSlider(1), Tr(tr, L"Fall speed",   L"Düşüş hızı"),1, valBuf);
        swprintf_s(valBuf, L"%+.2f", static_cast<double>(s.windDirection));
        drawSliderRow(RectWeatherSlider(2), Tr(tr, L"Wind",         L"Rüzgar"),    2, valBuf);
        swprintf_s(valBuf, L"%d%%", static_cast<int>(std::lround(s.gustiness * 100.0f)));
        drawSliderRow(RectWeatherSlider(3), Tr(tr, L"Turbulence",   L"Türbülans"), 3, valBuf);
        swprintf_s(valBuf, L"%.2f×", static_cast<double>(s.particleSize));
        drawSliderRow(RectWeatherSlider(4), Tr(tr, L"Size",         L"Boyut"),     4, valBuf);
        swprintf_s(valBuf, L"%d%%", static_cast<int>(std::lround(s.particleOpacity * 100.0f)));
        drawSliderRow(RectWeatherSlider(5), Tr(tr, L"Opacity",      L"Opaklık"),   5, valBuf);
        swprintf_s(valBuf, L"%.2f×", static_cast<double>(s.accumSpeed));
        drawSliderRow(RectWeatherSlider(6), Tr(tr, L"Accumulation", L"Birikme"),   6, valBuf);
        swprintf_s(valBuf, L"%.2f×", static_cast<double>(s.maxPileScale));
        drawSliderRow(RectWeatherSlider(7), Tr(tr, L"Pile height",  L"Kar kalınlığı"), 7, valBuf);

        drawHairline(28.0f, 360.0f, 561.0f);
        drawToggleRow(kRectBottomSnowRow, Tr(tr, L"Bottom-edge window snow", L"Pencere alt kenar karı"), 0);
    } else if (activeTab_ == FlyoutTab::Effects) {
        drawTxt(Tr(tr, L"Color mood", L"Renk paleti"), fmtSection_.Get(), D2D1::RectF(kPadX + 2.0f, 155.0f, kContentR, 171.0f), HexColor(colTextMuted));

        const wchar_t* kThemeShort[7] = {
            Tr(tr, L"Auto", L"Oto"), L"Win", Tr(tr, L"Wall", L"Duvar"),
            Tr(tr, L"Ice", L"Buz"), L"Neon", Tr(tr, L"Rose", L"Gül"), Tr(tr, L"Gold", L"Altın")
        };
        static constexpr ThemePalette kThemeVals[7] = {
            ThemePalette::Default, ThemePalette::WindowsAccent, ThemePalette::WallpaperAdaptive,
            ThemePalette::Glacier, ThemePalette::CyberNeon, ThemePalette::BloodMoon, ThemePalette::Gold
        };
        for (int i = 0; i < 7; ++i) {
            const D2D1_RECT_F trRect = RectThemeSwatch(i);
            const bool sel = (s.themePalette == kThemeVals[i]);
            const bool hov = !anyPopoverOpen && PtInRectDip(hoverDip_.x, hoverDip_.y, trRect);
            const uint32_t dotRgb = AdjustAccentForLightTheme(
                ResolveAdaptiveUiAccentRgb(kThemeVals[i], s.kind, host_->GetWindowsAccentRgb(), host_->GetWallpaperAccentRgb()), light);
            fillRR(trRect, 8.0f, light
                                     ? (sel ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.92f) : D2D1::ColorF(0.08f, 0.11f, 0.18f, hov ? 0.085f : 0.042f))
                                     : D2D1::ColorF(1.0f, 1.0f, 1.0f, sel ? 0.135f : (hov ? 0.08f : 0.032f)));
            if (sel) strokeRR(trRect, 8.0f, HexColor(dotRgb, 0.72f), 1.25f);
            br->SetColor(HexColor(dotRgb, 0.98f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.5f * (trRect.left + trRect.right), trRect.top + 8.5f), 3.3f, 3.3f), br);
            drawTxt(kThemeShort[i], fmtCenter_.Get(), D2D1::RectF(trRect.left, trRect.top + 12.0f, trRect.right, trRect.bottom),
                    sel ? HexColor(colTextPrimary) : HexColor(colTextMuted));
        }

        drawCard(kRectEffectsCard, 12.0f);
        const wchar_t* kEffectNames[8] = {
            Tr(tr, L"Circadian day-night tint",     L"Gündüz-gece renk tonu"),
            Tr(tr, L"Window corner frost",          L"Pencere köşe kırağısı"),
            Tr(tr, L"Hanging crystal icicles",      L"Kristal buz sarkıtları"),
            Tr(tr, L"Rain glass droplets",          L"Cam yağmur damlaları"),
            Tr(tr, L"Cursor wind & snow plow",      L"İmleç rüzgarı & kar küreme"),
            Tr(tr, L"Click shockwave ripple",       L"Tıklama dalga halkası"),
            Tr(tr, L"Typing breeze (privacy-safe)", L"Klavye esintisi (gizli-güvenli)"),
            Tr(tr, L"Storm lightning & wet rims",   L"Şimşek & ıslak kenar parıltısı")
        };
        for (int i = 0; i < 8; ++i) {
            if (i > 0) drawHairline(28.0f, 360.0f, 204.0f + static_cast<float>(i) * 19.2f);
            drawToggleRow(RectEffectRow(i), kEffectNames[i], 1 + i);
        }

        drawCard(kRectAudioCard, 12.0f);
        drawToggleRow(kRectAudioRow, Tr(tr, L"Audio-reactive sync", L"Müzik senkronizasyonu"), 9);
        if (s.audioReactive) {
            const float mx0 = 258.0f;
            const float baseY = 383.0f;
            for (int b = 0; b < 8; ++b) {
                const float phase = std::abs(std::sin(animClock_ * (7.5f + static_cast<float>(b) * 1.1f) + static_cast<float>(b) * 0.85f));
                const float weight = (b < 3) ? (0.55f + 0.45f * audioUiBeat_) : (0.45f + 0.55f * phase);
                const float norm = audioUiSignal_ ? std::clamp((audioUiLevel_ * 0.78f + audioUiBeat_ * 0.52f) * weight, 0.14f, 1.0f) : 0.14f;
                const float bh = 2.0f + norm * 10.0f;
                const float bx = mx0 + static_cast<float>(b) * 6.5f;
                fillRR(D2D1::RectF(bx, baseY - bh, bx + 3.6f, baseY), 1.6f,
                       audioUiSignal_ ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.65f + 0.35f * norm)
                                      : (light ? D2D1::ColorF(0.10f, 0.09f, 0.08f, 0.18f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f)));
            }
        }
        drawPill(RectAudioProfile(0), Tr(tr, L"Balanced",   L"Dengeli"),    s.audioProfile == AudioProfile::Balanced,  0u, true);
        drawPill(RectAudioProfile(1), Tr(tr, L"Bass Focus", L"Bass Odak"),  s.audioProfile == AudioProfile::BassFocus, 0u, true);
        drawPill(RectAudioProfile(2), Tr(tr, L"Chill",      L"Sakin"),      s.audioProfile == AudioProfile::Chill,     0u, true);

        wchar_t gainBuf[24]{};
        swprintf_s(gainBuf, L"%.2f×", static_cast<double>(s.audioSensitivity));
        drawSliderRow(kRectAudioGainSlider, Tr(tr, L"Sensitivity", L"Hassasiyet"), 8, gainBuf);

        const wchar_t* kPosNames[5] = {
            Tr(tr, L"Off", L"Yok"), Tr(tr, L"Top L", L"Sol Ü"), Tr(tr, L"Top R", L"Sağ Ü"),
            Tr(tr, L"Bot L", L"Sol A"), Tr(tr, L"Bot R", L"Sağ A")
        };
        static constexpr AudioVizPosition kPosVals[5] = {
            AudioVizPosition::Off, AudioVizPosition::TopLeft, AudioVizPosition::TopRight,
            AudioVizPosition::BottomLeft, AudioVizPosition::BottomRight
        };
        for (int i = 0; i < 5; ++i) {
            drawPill(RectVizPos(i), kPosNames[i], s.audioVizPos == kPosVals[i]);
        }
        drawPill(RectVizStyle(0), Tr(tr, L"Bars",      L"Çubuklar"),    s.audioVizStyle == AudioVizStyle::Bars);
        drawPill(RectVizStyle(1), Tr(tr, L"Wave",      L"Dalga"),       s.audioVizStyle == AudioVizStyle::Wave);
        drawPill(RectVizStyle(2), Tr(tr, L"Edge Glow", L"Kenar Işığı"), s.audioVizStyle == AudioVizStyle::EdgeGlow);

        // Zero-Asset Procedural Ambient Soundscape + 6-Channel Layered Mixer + Granular Touch SFX Popover
        drawCard(kRectAmbientCard, 12.0f);
        const bool hoveringSfxBtn = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, kRectAmbientSfxBtn);
        drawToggleRow(kRectAmbientRow, Tr(tr, L"Ambient soundscape", L"Ortam sesleri (DSP)"), 17, hoveringSfxBtn);
        const bool sfxAnyOn = s.AnyInteractiveSfxEnabled();
        const wchar_t* sfxPillLbl = sfxPopoverOpen_
            ? Tr(tr, L"\x266A Touch SFX \x25B4", L"\x266A Efekt Sesi \x25B4")
            : Tr(tr, L"\x266A Touch SFX \x25BE", L"\x266A Efekt Sesi \x25BE");
        drawPill(kRectAmbientSfxBtn, sfxPillLbl, sfxPopoverOpen_ || sfxAnyOn, 0u, true);
        const wchar_t* kAmbLabels[8] = {
            Tr(tr, L"Auto", L"Oto"),
            Tr(tr, L"Rain", L"Yağ"),
            Tr(tr, L"Fire", L"Ateş"),
            Tr(tr, L"Wind", L"Rüz"),
            Tr(tr, L"Ngt",  L"Gec"),
            Tr(tr, L"Sea",  L"Dnz"),
            Tr(tr, L"LoFi", L"Odak"),
            Tr(tr, L"Mix",  L"Miks")
        };
        static constexpr AmbientSoundMode kAmbVals[8] = {
            AmbientSoundMode::Auto, AmbientSoundMode::Rain, AmbientSoundMode::Fireplace,
            AmbientSoundMode::Wind, AmbientSoundMode::Crickets, AmbientSoundMode::Ocean,
            AmbientSoundMode::FocusNoise, AmbientSoundMode::Mixer
        };
        for (int i = 0; i < 8; ++i) {
            drawPill(RectAmbientMode(i), kAmbLabels[i], s.ambientSoundMode == kAmbVals[i], 0u, s.ambientSound);
        }

        const bool isDucked = host_->IsAmbientAudioDucked();
        if (s.ambientSoundMode == AmbientSoundMode::Mixer) {
            // Compact 3x2 layered 6-channel mini-faders (Rain, Fire, Wind, Night, Ocean, Focus!)
            const wchar_t* kMixNames[6] = {
                Tr(tr, L"Rain", L"Yağ"),
                Tr(tr, L"Fire", L"Ateş"),
                Tr(tr, L"Wind", L"Rüz"),
                Tr(tr, L"Ngt",  L"Gec"),
                Tr(tr, L"Sea",  L"Dnz"),
                Tr(tr, L"LoFi", L"Odak")
            };
            for (int ch = 0; ch < 6; ++ch) {
                const D2D1_RECT_F mr = RectMixerFader(ch);
                const float val = std::clamp(sliderVisual_[11 + ch], 0.0f, 1.0f);
                const float cy = 0.5f * (mr.top + mr.bottom);
                const float trL = mr.left + 29.0f;
                const float trR = mr.right - 24.0f;
                drawTxt(kMixNames[ch], fmtCaption_.Get(), D2D1::RectF(mr.left, mr.top, trL - 1.0f, mr.bottom), HexColor(colTextSecondary));
                fillRR(D2D1::RectF(trL, cy - 2.0f, trR, cy + 2.0f), 2.0f,
                       light ? D2D1::ColorF(0.10f, 0.09f, 0.08f, 0.14f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.13f));
                const float knobX = trL + val * (trR - trL);
                if (val > 0.01f) {
                    fillRR(D2D1::RectF(trL, cy - 2.0f, knobX, cy + 2.0f), 2.0f,
                           D2D1::ColorF(accentR_, accentG_, accentB_, s.ambientSound ? 0.92f : 0.42f));
                }
                br->SetColor(light ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : HexColor(0xF6F5F2u));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, cy), 3.6f, 3.6f), br);
                if (light) {
                    br->SetColor(D2D1::ColorF(0.10f, 0.09f, 0.08f, 0.25f));
                    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, cy), 3.6f, 3.6f), br, 1.0f);
                }
                wchar_t pctBuf[12]{};
                swprintf_s(pctBuf, L"%d%%", static_cast<int>(std::lround(val * 100.0f)));
                drawTxt(pctBuf, fmtRight_.Get(), D2D1::RectF(trR + 1.0f, mr.top, mr.right, mr.bottom), HexColor(colTextMuted));
            }
        } else if (isDucked && s.ambientSound) {
            const wchar_t* duckMsg = (s.ambientDuckMode == AmbientDuckMode::Mute)
                ? Tr(tr, L"\x25CF Muted while another app plays audio",   L"\x25CF Başka uygulama ses çalarken susturuldu")
                : Tr(tr, L"\x25CF Lowered while another app plays audio", L"\x25CF Başka uygulama ses çalarken kısıldı");
            drawTxt(duckMsg, fmtCaption_.Get(), D2D1::RectF(28.0f, 535.0f, 360.0f, 558.0f),
                    D2D1::ColorF(accentR_, accentG_, accentB_, 0.95f));
        } else {
            drawTxt(Tr(tr, L"Syncs thunder with lightning · pick Mix to blend channels",
                           L"Şimşekle gök gürültüsü senkron · katmanlı ses için Miks seç"),
                    fmtCaption_.Get(), D2D1::RectF(28.0f, 535.0f, 360.0f, 558.0f), HexColor(colTextMuted, 0.88f));
        }

        wchar_t volBuf[24]{};
        swprintf_s(volBuf, L"%d%%", static_cast<int>(std::lround(s.ambientSoundVolume * 100.0f)));
        drawSliderRow(kRectAmbientVolSlider, Tr(tr, L"Volume", L"Ses düzeyi"), 9, volBuf);

        // Wallpaper-Engine-style Other Audio behavior: Keep / Lower / Mute
        drawTxt(Tr(tr, L"Other audio", L"Diğer ses"),
                fmtCaption_.Get(), D2D1::RectF(28.0f, 587.0f, 140.0f, 605.0f),
                isDucked ? D2D1::ColorF(accentR_, accentG_, accentB_, 0.95f) : HexColor(colTextSecondary));
        const wchar_t* kDuckLabels[3] = {
            Tr(tr, L"Keep",  L"Koru"),
            Tr(tr, L"Lower", L"Kıs"),
            Tr(tr, L"Mute",  L"Sustur")
        };
        static constexpr AmbientDuckMode kDuckVals[3] = {
            AmbientDuckMode::Keep, AmbientDuckMode::Lower, AmbientDuckMode::Mute
        };
        for (int i = 0; i < 3; ++i) {
            drawPill(RectAmbientDuck(i), kDuckLabels[i], s.ambientDuckMode == kDuckVals[i], 0u,
                     s.ambientSound || sfxAnyOn);
        }
    } else if (activeTab_ == FlyoutTab::Scene) {
        // Curated Full-Atmosphere Mood Scenes + RIME1 Share Code Copy/Paste Card
        drawCard(kRectMoodScenesCard, 12.0f);
        const wchar_t* sceneHdr = Tr(tr, L"Signature scenes", L"İmza sahneler");
        uint32_t hdrCol = colTextMuted;
        if (sceneToastTimer_ > 0.0f) {
            if (sceneToastKind_ == 1) {
                sceneHdr = Tr(tr, L"Scene code copied!", L"Sahne kodu kopyalandı!");
                hdrCol = 0x34D399u;
            } else if (sceneToastKind_ == 2) {
                sceneHdr = Tr(tr, L"Scene code applied!", L"Sahne kodu uygulandı!");
                hdrCol = 0x34D399u;
            } else if (sceneToastKind_ == 3) {
                sceneHdr = Tr(tr, L"Invalid RIME1 code", L"Geçersiz RIME1 kodu");
                hdrCol = 0xF87171u;
            }
        }
        drawTxt(sceneHdr, fmtSection_.Get(), D2D1::RectF(28.0f, 159.0f, 226.0f, 176.0f),
                (hdrCol == colTextMuted) ? HexColor(colTextMuted) : HexColor(AdjustAccentForLightTheme(hdrCol, light)));
        drawPill(kRectSceneCopyBtn,  Tr(tr, L"Copy",  L"Kopyala"),  sceneToastTimer_ > 0.0f && sceneToastKind_ == 1, 0u, true);
        drawPill(kRectScenePasteBtn, Tr(tr, L"Paste", L"Yapıştır"), sceneToastTimer_ > 0.0f && sceneToastKind_ == 2, 0u, true);

        const MoodSceneId activeMood = MatchActiveMoodScene(s);
        for (int i = 0; i < static_cast<int>(MoodSceneId::Count); ++i) {
            const auto sid = static_cast<MoodSceneId>(i);
            const MoodSceneInfo& info = GetMoodSceneInfo(sid);
            drawPill(RectMoodScenePill(i), tr ? info.nameTr : info.nameEn, activeMood == sid, info.dotRgb, true);
        }

        struct SceneCardSpec {
            DioramaScene scene;
            const wchar_t* title;
            const wchar_t* desc;
            uint32_t dotRgb;
        };
        const SceneCardSpec kScenes[10] = {
            {DioramaScene::Off,          Tr(tr, L"Off",           L"Kapalı"),         Tr(tr, L"Disabled · 0% GPU",       L"Kapalı · %0 GPU"),          0x64748Bu},
            {DioramaScene::Auto,         Tr(tr, L"Auto Seasonal", L"Oto Mevsimsel"),  Tr(tr, L"Matches active weather",  L"Aktif havaya uyar"),        0x7DD3FCu},
            {DioramaScene::Campfire,     Tr(tr, L"Campfire",      L"Kamp Ateşi"),     Tr(tr, L"Campers, fire & pup",     L"Kampçılar, ateş & köpek"),  0xFB923Cu},
            {DioramaScene::WinterCabin,  Tr(tr, L"Winter Cabin",  L"Kış Kulübesi"),   Tr(tr, L"Cabin smoke & snowman",   L"Baca dumanı & kardan adam"),0x93C5FDu},
            {DioramaScene::RainyLamp,    Tr(tr, L"Rainy Lamp",    L"Yağmurlu Lamba"), Tr(tr, L"Umbrella & shelter cat",  L"Şemsiye & sokak kedisi"),   0xFACC15u},
            {DioramaScene::SakuraShrine, Tr(tr, L"Sakura Shrine", L"Sakura Tapınağı"),Tr(tr, L"Lantern & napping cat",   L"Fener & uyuyan kedi"),      0xF472B6u},
            {DioramaScene::Stargazer,    Tr(tr, L"Stargazer",     L"Yıldız Çadırı"),  Tr(tr, L"Night tent & telescope",  L"Işıklı çadır & teleskop"),  0xA5B4FCu},
            {DioramaScene::RamenStall,   Tr(tr, L"Ramen Stall",   L"Ramen Tezgahı"),  Tr(tr, L"Midnight cart & steam",   L"Gece tezgahı & buhar"),     0xF87171u},
            {DioramaScene::CoffeeWindow, Tr(tr, L"Coffee Window", L"Kahve Penceresi"),Tr(tr, L"Lo-fi mug, cat & candle", L"Lo-fi kahve, kedi & mum"),  0xFDBA74u},
            {DioramaScene::Lighthouse,   Tr(tr, L"Lighthouse",    L"Deniz Feneri"),   Tr(tr, L"Sweeping beam & waves",   L"Dönen ışık & dalgalar"),    0x38BDF8u}
        };
        for (int i = 0; i < 10; ++i) {
            const D2D1_RECT_F cr = RectDioramaCard(i);
            const bool sel = (s.dioramaScene == kScenes[i].scene);
            const bool hov = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, cr);
            const uint32_t visDot = AdjustAccentForLightTheme(kScenes[i].dotRgb, light);
            fillRR(cr, 9.0f, light
                                  ? (sel ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.92f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.72f : 0.48f))
                                  : (sel ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.13f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.08f : 0.038f)));
            strokeRR(cr, 9.0f, sel ? HexColor(visDot, 0.70f)
                                   : (light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, hov ? 0.14f : 0.08f)
                                            : D2D1::ColorF(1.0f, 1.0f, 1.0f, hov ? 0.12f : 0.065f)), sel ? 1.25f : 1.0f);

            br->SetColor(HexColor(visDot, sel ? 1.0f : 0.80f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cr.left + 11.5f, cr.top + 10.5f), 2.9f, 2.9f), br);

            drawTxt(kScenes[i].title, fmtBodyMed_.Get(), D2D1::RectF(cr.left + 20.0f, cr.top + 1.5f, cr.right - 6.0f, cr.top + 17.5f),
                    sel ? HexColor(colTextPrimary) : HexColor(hov ? colTextPrimary : colTextSecondary));
            drawTxt(kScenes[i].desc, fmtCaption_.Get(), D2D1::RectF(cr.left + 10.0f, cr.top + 16.5f, cr.right - 6.0f, cr.bottom - 1.0f),
                    HexColor(colTextMuted));
        }

        drawCard(kRectScenePlacementCard, 12.0f);
        drawPill(RectDioramaPos(0), Tr(tr, L"Bottom Left",  L"Sol Alt"),  s.dioramaPos == DioramaPosition::BottomLeft);
        drawPill(RectDioramaPos(1), Tr(tr, L"Center",       L"Orta"),     s.dioramaPos == DioramaPosition::BottomCenter);
        drawPill(RectDioramaPos(2), Tr(tr, L"Bottom Right", L"Sağ Alt"),  s.dioramaPos == DioramaPosition::BottomRight);

        drawPill(RectDioramaScale(0), Tr(tr, L"Small 2×",  L"Küçük 2×"), s.dioramaScale == 2u);
        drawPill(RectDioramaScale(1), Tr(tr, L"Medium 3×", L"Orta 3×"),  s.dioramaScale == 3u);
        drawPill(RectDioramaScale(2), Tr(tr, L"Large 4×",  L"Büyük 4×"), s.dioramaScale == 4u);

        wchar_t offBuf[24]{};
        swprintf_s(offBuf, L"%+d%%", static_cast<int>(std::lround(s.dioramaOffsetX * 100.0f)));
        drawSliderRow(kRectDioramaOffsetSlider, Tr(tr, L"Offset X", L"Yatay kaydır"), 10, offBuf);

        // Desktop-Only Minimal Clock / Live Weather / SMTC Now Playing Widget Card
        drawCard(kRectWidgetCard, 12.0f);
        drawToggleRow(kRectWidgetMasterRow, Tr(tr, L"Desktop widget (Clock & Media)", L"Masaüstü widget (Saat & Müzik)"), 18);
        drawPill(kRectWidgetClockBtn, Tr(tr, L"Clock",   L"Saat"),   s.widgetShowClock, 0u, s.desktopWidget);
        drawPill(kRectWidgetMediaBtn, Tr(tr, L"Media",   L"Müzik"),  s.widgetShowMedia, 0u, s.desktopWidget);
        const wchar_t* styleLbl = (s.widgetStyle == DesktopWidgetStyle::Compact)
                                      ? Tr(tr, L"Compact ▸", L"Kompakt ▸")
                                      : ((s.widgetStyle == DesktopWidgetStyle::Minimal)
                                             ? Tr(tr, L"Minimal ▸", L"Minimal ▸")
                                             : Tr(tr, L"Editorial ▸", L"Klasik ▸"));
        drawPill(kRectWidgetStyleBtn, styleLbl, s.widgetStyle != DesktopWidgetStyle::Editorial, 0u, s.desktopWidget);
        const wchar_t* kWPos[4] = {
            Tr(tr, L"Top L", L"Sol Ü"), Tr(tr, L"Top C", L"Üst Orta"),
            Tr(tr, L"Top R", L"Sağ Ü"), Tr(tr, L"Bot L", L"Sol A")
        };
        static constexpr DesktopWidgetPos kWPosVals[4] = {
            DesktopWidgetPos::TopLeft, DesktopWidgetPos::TopCenter,
            DesktopWidgetPos::TopRight, DesktopWidgetPos::BottomLeft
        };
        for (int i = 0; i < 4; ++i) {
            drawPill(RectWidgetPos(i), kWPos[i], s.widgetPos == kWPosVals[i], 0u, s.desktopWidget);
        }
    } else if (activeTab_ == FlyoutTab::Focus) {
        // Tab 3: Dedicated Focus / Pomodoro Studio & Fullscreen Clean-Wallpaper Zen Mode
        const PomodoroState ps = host_->GetPomodoroState();
        const int rem = std::max(0, ps.remainingSec);
        const int mm = rem / 60;
        const int ss = rem % 60;
        const int sessNum = std::clamp((ps.completedSessions % 4) + 1, 1, 4);
        const bool isRunning = ps.active && !ps.paused;

        // 1. Focal Editorial Pomodoro Studio Card + Local Streak Telemetry
        drawCard(kRectFocusHeroCard, 12.0f);
        wchar_t phaseHdr[64]{};
        if (ps.phase == PomodoroPhase::Focus) {
            swprintf_s(phaseHdr, Tr(tr, L"DEEP FOCUS  ·  SESSION %d / 4", L"DERİN ODAK  ·  OTURUM %d / 4"), sessNum);
        } else if (ps.phase == PomodoroPhase::ShortBreak) {
            wcsncpy_s(phaseHdr, Tr(tr, L"SHORT BREAK  ·  REST", L"KISA MOLA  ·  DİNLEN"), _TRUNCATE);
        } else {
            wcsncpy_s(phaseHdr, Tr(tr, L"LONG BREAK  ·  RECHARGE", L"UZUN MOLA  ·  DİNLEN"), _TRUNCATE);
        }
        drawTxt(phaseHdr, fmtCenter_.Get(), D2D1::RectF(28.0f, 162.0f, 360.0f, 178.0f),
                isRunning ? accentCol : HexColor(colTextMuted));

        wchar_t clockTxt[16]{};
        swprintf_s(clockTxt, L"%02d:%02d", mm, ss);
        drawTxt(clockTxt, fmtFocusClock_.Get(), D2D1::RectF(28.0f, 177.0f, 360.0f, 240.0f), HexColor(colTextPrimary));

        // Hairline 2px progress bar + 4 session dots + local streak stats
        const float prog = (ps.totalSec > 0) ? std::clamp(1.0f - static_cast<float>(rem) / static_cast<float>(ps.totalSec), 0.0f, 1.0f) : 0.0f;
        fillRR(D2D1::RectF(84.0f, 244.0f, 304.0f, 246.5f), 1.2f,
               light ? D2D1::ColorF(0.10f, 0.09f, 0.08f, 0.12f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f));
        if (prog > 0.004f) {
            fillRR(D2D1::RectF(84.0f, 244.0f, 84.0f + 220.0f * prog, 246.5f), 1.2f, accentCol);
        }
        const int doneDots = (ps.phase == PomodoroPhase::LongBreak) ? 4 : (ps.completedSessions % 4);
        for (int d = 0; d < 4; ++d) {
            const float dx = 194.0f + (static_cast<float>(d) - 1.5f) * 14.0f;
            const bool activeDot = (d < doneDots) || (d == doneDots && ps.active && ps.phase == PomodoroPhase::Focus);
            br->SetColor(activeDot ? accentCol : HexColor(colTextMuted, 0.35f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dx, 257.0f), activeDot ? 3.0f : 2.1f, activeDot ? 3.0f : 2.1f), br);
        }
        wchar_t statsBuf[96]{};
        const uint32_t totH = s.focusTotalMinutes / 60u;
        const uint32_t totM = s.focusTotalMinutes % 60u;
        if (totH > 0u) {
            swprintf_s(statsBuf,
                       Tr(tr, L"Today %um · %ud streak · Total %uh %um", L"Bugün %udk · %ug seri · Toplam %us %udk"),
                       s.focusTodayMinutes, s.focusStreakDays, totH, totM);
        } else {
            swprintf_s(statsBuf,
                       Tr(tr, L"Today %um · %ud streak · Total %um", L"Bugün %udk · %ug seri · Toplam %udk"),
                       s.focusTodayMinutes, s.focusStreakDays, s.focusTotalMinutes);
        }
        drawTxt(statsBuf, fmtCenter_.Get(), D2D1::RectF(28.0f, 266.0f, 360.0f, 282.0f), HexColor(colTextMuted, 0.92f));

        drawPill(kRectPomoStartBtn,
                 isRunning ? Tr(tr, L"⏸  Pause", L"⏸  Duraklat")
                           : (ps.active ? Tr(tr, L"▶  Resume", L"▶  Devam Et") : Tr(tr, L"▶  Start Focus", L"▶  Odaklan")),
                 true, 0u, true);
        drawPill(kRectPomoResetBtn, Tr(tr, L"↺ Reset", L"↺ Sıfırla"), false);
        drawPill(kRectPomoSkipBtn,  Tr(tr, L"⏭ Skip",  L"⏭ Geç"),     false);

        // 2. Fullscreen Clean-Wallpaper Zen Mode Card
        drawCard(kRectZenCard, 12.0f);
        drawPill(kRectZenLaunchBtn,
                 ps.zenFullscreen ? Tr(tr, L"✕  Exit Fullscreen Zen", L"✕  Tam Ekran Zen'den Çık")
                                  : Tr(tr, L"⛶  Enter Fullscreen Zen Mode", L"⛶  Tam Ekran Zen Modu"),
                 true, 0u, true);
        drawTxt(Tr(tr, L"Wallpaper & weather · media controls · Esc to exit",
                       L"Duvar kağıdı & hava · medya kontrolü · Esc ile çık"),
                fmtCaption_.Get(), D2D1::RectF(28.0f, 378.0f, 360.0f, 394.0f), HexColor(colTextMuted, 0.90f));
        drawHairline(28.0f, 360.0f, 395.0f);
        drawToggleRow(kRectZenDimRow,     Tr(tr, L"Dim wallpaper for calm contrast", L"Duvar kağıdını hafif karart"),   19);
        drawHairline(28.0f, 360.0f, 419.5f);
        drawToggleRow(kRectZenDioramaRow, Tr(tr, L"Show diorama in Fullscreen Zen",  L"Zen modunda sahneyi göster"),    20);
        drawHairline(28.0f, 360.0f, 443.5f);
        drawToggleRow(kRectZenBreathRow,  Tr(tr, L"Breathing pacer halo in Break",   L"Molada nefes egzersizi halkası"), 24);

        // 3. Session Rhythm, Custom Steppers & Audio/Break Automation Card
        drawCard(kRectRhythmCard, 12.0f);
        drawTxt(Tr(tr, L"Session rhythm", L"Oturum ritmi"), fmtCaption_.Get(), D2D1::RectF(28.0f, 480.0f, 360.0f, 494.0f), HexColor(colTextMuted));
        drawPill(RectPomoPreset(0), L"25 / 5",  s.pomodoroPreset == PomodoroPreset::Classic25_5, 0u, true);
        drawPill(RectPomoPreset(1), L"50 / 10", s.pomodoroPreset == PomodoroPreset::Deep50_10,   0u, true);
        drawPill(RectPomoPreset(2), L"15 / 3",  s.pomodoroPreset == PomodoroPreset::Sprint15_3,  0u, true);
        drawPill(RectPomoPreset(3), Tr(tr, L"Custom", L"Özel"), s.pomodoroPreset == PomodoroPreset::Custom, 0u, true);

        // Inline custom Focus / Break minute steppers (always clickable; clicking selects Custom!)
        const bool isCustomPomo = (s.pomodoroPreset == PomodoroPreset::Custom);
        drawTxt(Tr(tr, L"Focus", L"Odak"), fmtCaption_.Get(), D2D1::RectF(28.0f, 522.0f, 110.0f, 540.0f),
                isCustomPomo ? HexColor(colTextPrimary) : HexColor(colTextMuted));
        drawPill(kRectCustomFocusMinus, L"-", false, 0u, isCustomPomo);
        wchar_t cfBuf[16]{};
        swprintf_s(cfBuf, L"%dm", static_cast<int>(s.pomoCustomFocusMin));
        drawTxt(cfBuf, fmtCenter_.Get(), D2D1::RectF(134.0f, 522.0f, 168.0f, 540.0f),
                isCustomPomo ? HexColor(colTextPrimary) : HexColor(colTextMuted));
        drawPill(kRectCustomFocusPlus, L"+", false, 0u, isCustomPomo);

        drawTxt(Tr(tr, L"Break", L"Mola"), fmtCaption_.Get(), D2D1::RectF(204.0f, 522.0f, 278.0f, 540.0f),
                isCustomPomo ? HexColor(colTextPrimary) : HexColor(colTextMuted));
        drawPill(kRectCustomBreakMinus, L"-", false, 0u, isCustomPomo);
        wchar_t cbBuf[16]{};
        swprintf_s(cbBuf, L"%dm", static_cast<int>(s.pomoCustomBreakMin));
        drawTxt(cbBuf, fmtCenter_.Get(), D2D1::RectF(302.0f, 522.0f, 338.0f, 540.0f),
                isCustomPomo ? HexColor(colTextPrimary) : HexColor(colTextMuted));
        drawPill(kRectCustomBreakPlus, L"+", false, 0u, isCustomPomo);

        drawHairline(28.0f, 360.0f, 543.0f);
        drawToggleRow(kRectPomoChimeRow,     Tr(tr, L"Wind chime on completion",      L"Bitişte rüzgar çanı sesi"),     21);
        drawHairline(28.0f, 360.0f, 565.5f);
        drawToggleRow(kRectPomoAutoAmbRow,   Tr(tr, L"Auto fireplace / ambient sound", L"Odakta otomatik ortam sesi"),   22);
        drawHairline(28.0f, 360.0f, 587.5f);
        drawToggleRow(kRectPomoBreakAtmoRow, Tr(tr, L"Calm break atmosphere switch",  L"Molada sakin atmosfere geç"),   25);
    } else {
        // Tab 4: System
        drawCard(kRectDisplayCard, 12.0f);
        drawPill(kRectModeDesktop,     Tr(tr, L"Full Desktop",  L"Tüm Masaüstü"),    s.targetMode == TargetMode::DesktopWide);
        drawPill(kRectModeDesktopOnly, Tr(tr, L"Desktop Only",  L"Sadece Masaüstü"), s.targetMode == TargetMode::DesktopOnly, 0u, true);
        drawPill(kRectModeTarget,      Tr(tr, L"Target Window", L"Hedef Pencere"),   s.targetMode == TargetMode::SingleWindow);

        if (s.targetMode == TargetMode::SingleWindow) {
            const bool hovDrop = PtInRectDip(hoverDip_.x, hoverDip_.y, kRectTargetDrop);
            fillRR(kRectTargetDrop, 8.0f, light ? D2D1::ColorF(1.0f, 1.0f, 1.0f, hovDrop ? 0.92f : 0.72f)
                                                : D2D1::ColorF(1.0f, 1.0f, 1.0f, hovDrop ? 0.09f : 0.05f));
            strokeRR(kRectTargetDrop, 8.0f, dropdownOpen_ ? accentCol : colCardStroke, 1.0f);
            wchar_t dropDisplay[160]{};
            if (s.targetWindow != nullptr && IsWindow(s.targetWindow) && selectedWindowLabel_[0] != L'\0') {
                wcsncpy_s(dropDisplay, selectedWindowLabel_, _TRUNCATE);
            } else if (s.targetWindowExe[0] != L'\0') {
                swprintf_s(dropDisplay, Tr(tr, L"Waiting: %s...", L"Bekleniyor: %s..."), s.targetWindowExe);
            } else {
                wcsncpy_s(dropDisplay, Tr(tr, L"Select an open window...", L"Bir pencere seçin..."), _TRUNCATE);
            }
            drawTxt(dropDisplay, fmtBody_.Get(), D2D1::RectF(kRectTargetDrop.left + 10.0f, kRectTargetDrop.top, kRectTargetDrop.right - 22.0f, kRectTargetDrop.bottom), HexColor(colTextPrimary));
            drawTxt(dropdownOpen_ ? L"▲" : L"▼", fmtCaption_.Get(), D2D1::RectF(kRectTargetDrop.right - 18.0f, kRectTargetDrop.top, kRectTargetDrop.right - 4.0f, kRectTargetDrop.bottom), HexColor(colTextMuted));
            drawPill(kRectTargetRefr, L"↻", false);
        } else {
            const uint32_t monCount = std::clamp<uint32_t>(host_->GetMonitorCount(), 1u, 4u);
            const int btnCount = (monCount > 1u) ? static_cast<int>(monCount + 2u) : 2;
            drawPill(RectMonitorBtn(0, btnCount), Tr(tr, L"All Displays", L"Tüm Ekranlar"), s.monitorIndex < 0);
            drawPill(RectMonitorBtn(1, btnCount), Tr(tr, L"Primary",      L"Ana Ekran"),    s.monitorIndex == 0);
            for (uint32_t m = 1u; m <= monCount && btnCount > 2; ++m) {
                wchar_t mlbl[16]{};
                swprintf_s(mlbl, L"Mon %u", m);
                drawPill(RectMonitorBtn(static_cast<int>(m) + 1, btnCount), mlbl, s.monitorIndex == static_cast<int32_t>(m));
            }
        }

        // Frame Pacing & Detected Native Hz Card
        drawCard(kRectFpsCard, 12.0f);
        drawTxt(Tr(tr, L"Frame pacing", L"Kare hızı"), fmtCaption_.Get(), D2D1::RectF(28.0f, 236.0f, 180.0f, 251.0f), HexColor(colTextMuted));
        wchar_t hzStr[48]{};
        swprintf_s(hzStr, Tr(tr, L"%u Hz monitor detected", L"%u Hz ekran algılandı"), nativeHz);
        drawTxt(hzStr, fmtRight_.Get(), D2D1::RectF(180.0f, 236.0f, 360.0f, 251.0f), accentCol);

        wchar_t nativeLbl[28]{};
        swprintf_s(nativeLbl, Tr(tr, L"Native (%u Hz)", L"Doğal (%u Hz)"), nativeHz);
        drawPill(RectFpsBtn(0), L"30 FPS",  s.fpsCap == FramePacingMode::Fps30);
        drawPill(RectFpsBtn(1), L"60 FPS",  s.fpsCap == FramePacingMode::Fps60);
        drawPill(RectFpsBtn(2), nativeLbl,  s.fpsCap == FramePacingMode::Native, 0u, true);

        // Automation, Live Weather & Day/Night Schedule Card
        drawCard(kRectAutoCard, 12.0f);
        const wchar_t* kSysLabels[7] = {
            Tr(tr, L"Auto-pause in fullscreen",           L"Tam ekranda otomatik duraklat"),
            Tr(tr, L"Battery saver (30 FPS on DC)",       L"Pil tasarrufu (pilde 30 FPS)"),
            Tr(tr, L"Global hotkeys (Ctrl+Alt+P/M/N/D)",  L"Kısayollar (Ctrl+Alt+P/M/N/D)"),
            Tr(tr, L"Per-app auto rules",                 L"Uygulama bazlı kurallar"),
            Tr(tr, L"Live weather",                       L"Canlı hava"),
            Tr(tr, L"Hide in screen capture",             L"Ekran kaydında gizle"),
            Tr(tr, L"Start with Windows",                 L"Windows ile başlat")
        };
        const bool hoveringCityChip = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, kRectCityChip);
        for (int i = 0; i < 7; ++i) {
            if (i > 0) drawHairline(28.0f, 360.0f, 291.0f + static_cast<float>(i) * 21.5f);
            drawToggleRow(RectSystemRow(i), kSysLabels[i], 10 + i, (i == 4) && hoveringCityChip);
        }
        // Inline Editable Live Weather City Input Chip
        {
            if (editingCity_) {
                fillRR(kRectCityChip, 7.0f, light ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f) : D2D1::ColorF(0.10f, 0.11f, 0.14f, 0.92f));
                strokeRR(kRectCityChip, 7.0f, accentCol, 1.35f);
                const bool caretOn = (static_cast<int>(animClock_ * 2.2f) & 1) == 0;
                wchar_t editDisp[72]{};
                if (cityEditBuf_[0] != L'\0') {
                    // Keep the active tail & caret visible when typing long city names (>13 chars)
                    const size_t cLen = std::wcslen(cityEditBuf_);
                    if (cLen > 13u) {
                        _snwprintf_s(editDisp, std::size(editDisp), _TRUNCATE, L"\x2026%s%s", cityEditBuf_ + (cLen - 12u), caretOn ? L"|" : L"");
                    } else {
                        _snwprintf_s(editDisp, std::size(editDisp), _TRUNCATE, L"%s%s", cityEditBuf_, caretOn ? L"|" : L"");
                    }
                    drawTxt(editDisp, fmtBodyMed_.Get(),
                            D2D1::RectF(kRectCityChip.left + 7.0f, kRectCityChip.top, kRectCityChip.right - 5.0f, kRectCityChip.bottom),
                            HexColor(colTextPrimary));
                } else {
                    swprintf_s(editDisp, L"%s", caretOn ? Tr(tr, L"|Type city...", L"|Şehir yaz...") : Tr(tr, L"Type city...", L"Şehir yaz..."));
                    drawTxt(editDisp, fmtCaption_.Get(),
                            D2D1::RectF(kRectCityChip.left + 7.0f, kRectCityChip.top, kRectCityChip.right - 5.0f, kRectCityChip.bottom),
                            HexColor(colTextMuted));
                }
            } else {
                const wchar_t* cityLbl = (s.weatherCity[0] != L'\0') ? s.weatherCity : Tr(tr, L"Auto IP", L"Oto IP");
                drawPill(kRectCityChip, cityLbl, s.liveWeather, 0u, s.liveWeather);
            }
        }

        // Day/Night Automatic Atmosphere Schedule row + quick Day/Night preset cycler chips
        drawHairline(28.0f, 360.0f, 443.0f);
        const bool hovSchedChips = !dropdownOpen_ &&
                                   (PtInRectDip(hoverDip_.x, hoverDip_.y, kRectSchedDayBtn) ||
                                    PtInRectDip(hoverDip_.x, hoverDip_.y, kRectSchedNightBtn));
        drawToggleRow(kRectSchedRow, Tr(tr, L"Day/night schedule", L"Gündüz/gece planı"), 23, hovSchedChips);
        {
            auto shortPresetName = [&](PresetId p) -> const wchar_t* {
                switch (p) {
                    case PresetId::GentleSnow:   return Tr(tr, L"Snow",   L"Kar");
                    case PresetId::HeavySnow:    return Tr(tr, L"Snow+",  L"Kar+");
                    case PresetId::LightRain:    return Tr(tr, L"Rain",   L"Yağm");
                    case PresetId::AutumnLeaves: return Tr(tr, L"Autumn", L"Güz");
                    case PresetId::Sakura:       return L"Sakura";
                    case PresetId::Dandelion:    return Tr(tr, L"Meadow", L"Çayır");
                    case PresetId::NightEmbers:  return Tr(tr, L"Embers", L"Köz");
                    case PresetId::Starfall:     return Tr(tr, L"Stars",  L"Yıldız");
                    case PresetId::Aurora:       return L"Aurora";
                    case PresetId::Fireflies:    return Tr(tr, L"Firefly",L"Böcek");
                    case PresetId::LoFiBokeh:    return L"Bokeh";
                    default:                     return Tr(tr, L"Snow",   L"Kar");
                }
            };
            wchar_t dayLbl[24]{};
            wchar_t nightLbl[24]{};
            swprintf_s(dayLbl,   L"☀ %s", shortPresetName(s.scheduleDayPreset));
            swprintf_s(nightLbl, L"☾ %s", shortPresetName(s.scheduleNightPreset));
            drawPill(kRectSchedDayBtn,   dayLbl,   s.scheduleEnabled, 0u, s.scheduleEnabled);
            drawPill(kRectSchedNightBtn, nightLbl, s.scheduleEnabled, 0u, s.scheduleEnabled);
        }

        // Appearance (Language / Light-Dark UI) & One-Click In-App Self-Updater Card
        drawCard(kRectPrefsCard, 12.0f);
        const wchar_t* langLbl = (s.uiLanguage == UiLanguage::Turkish) ? L"Dil: TR"
                               : (s.uiLanguage == UiLanguage::English) ? L"Lang: EN"
                               : Tr(tr, L"Lang: Auto", L"Dil: Oto");
        const wchar_t* themeLbl = (s.uiTheme == UiThemeMode::Light) ? Tr(tr, L"UI: Light", L"Tema: Açık")
                                : (s.uiTheme == UiThemeMode::Dark)  ? Tr(tr, L"UI: Dark",  L"Tema: Koyu")
                                : Tr(tr, L"UI: Auto", L"Tema: Oto");
        drawPill(kRectLangBtn, langLbl, s.uiLanguage != UiLanguage::Auto);
        drawPill(kRectThemeBtn, themeLbl, s.uiTheme != UiThemeMode::Auto);

        const UpdateCheckState updState = host_->GetUpdateCheckState();
        wchar_t updLbl[40]{};
        bool updAccent = false;
        if (updState == UpdateCheckState::Checking) {
            wcsncpy_s(updLbl, Tr(tr, L"Checking...", L"Kontrol..."), _TRUNCATE);
        } else if (updState == UpdateCheckState::UpToDate) {
            swprintf_s(updLbl, Tr(tr, L"v%s \x2713", L"v%s Güncel"), UpdateChecker::kCurrentVersion);
        } else if (updState == UpdateCheckState::UpdateAvailable) {
            const wchar_t* tag = host_->GetUpdateLatestTag();
            swprintf_s(updLbl, Tr(tr, L"Install %s", L"Yükle %s"), (tag && tag[0]) ? tag : L"New");
            updAccent = true;
        } else if (updState == UpdateCheckState::Downloading) {
            swprintf_s(updLbl, Tr(tr, L"Updating %d%%", L"İniyor %d%%"), host_->GetUpdateDownloadProgress());
            updAccent = true;
        } else if (updState == UpdateCheckState::ReadyToRestart) {
            wcsncpy_s(updLbl, Tr(tr, L"Restarting...", L"Başlatılıyor..."), _TRUNCATE);
            updAccent = true;
        } else if (updState == UpdateCheckState::Failed) {
            wcsncpy_s(updLbl, Tr(tr, L"Retry Check", L"Tekrar Dene"), _TRUNCATE);
        } else {
            wcsncpy_s(updLbl, Tr(tr, L"Check Update", L"Güncelleme"), _TRUNCATE);
        }
        drawPill(kRectUpdateBtn, updLbl, updAccent, 0u, updAccent);

        // Per-App Rules Card
        drawCard(kRectRulesCard, 12.0f);
        const wchar_t* lastApp = host_->GetLastExternalAppExe();
        wchar_t appLine[96]{};
        if (lastApp && lastApp[0] != L'\0') {
            swprintf_s(appLine, Tr(tr, L"App: %s", L"Uyg: %s"), lastApp);
        } else {
            wcsncpy_s(appLine, Tr(tr, L"Switch to an app to add a rule", L"Kural için bir uygulamaya geç"), _TRUNCATE);
        }
        drawTxt(appLine, fmtBodyMed_.Get(), D2D1::RectF(28.0f, 525.0f, 232.0f, 543.0f), HexColor(colTextPrimary));

        wchar_t cntBuf[48]{};
        swprintf_s(cntBuf, Tr(tr, L"%u pause · %u gentle", L"%u dur · %u hafif"), CountCsvItems(s.appPauseExes), CountCsvItems(s.appGentleExes));
        drawTxt(cntBuf, fmtRight_.Get(), D2D1::RectF(230.0f, 525.0f, 360.0f, 543.0f), HexColor(colTextMuted));

        drawPill(kRectRulePause,  Tr(tr, L"+ Pause App",  L"+ Duraklat"), false);
        drawPill(kRectRuleGentle, Tr(tr, L"+ Gentle App", L"+ Hafiflet"), false);
        drawPill(kRectRuleClear,  Tr(tr, L"Clear",        L"Temizle"),    false);

        const wchar_t* liveStatus = host_->GetLiveWeatherStatus();
        if (s.liveWeather && liveStatus && liveStatus[0] != L'\0') {
            drawTxt(liveStatus, fmtCaption_.Get(), D2D1::RectF(28.0f, 577.0f, 360.0f, 599.0f), accentCol);
        } else {
            drawTxt(Tr(tr, L"Config: %LOCALAPPDATA%\\Rime\\rime.ini", L"Ayar: %LOCALAPPDATA%\\Rime\\rime.ini"),
                    fmtCaption_.Get(), D2D1::RectF(28.0f, 577.0f, 360.0f, 599.0f), HexColor(colTextMuted, 0.88f));
        }
    }

    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    if (pushedTabFade) {
        rt->PopLayer();
    }
    rt->PopAxisAlignedClip();

    // =========================================================================
    // 4. FLOATING FOOTER BAR
    // =========================================================================
    drawHairline(16.0f, kContentR, 614.0f);
    drawPill(kRectMeltBtn,
             stats.isMelting ? Tr(tr, L"Melting...", L"Eritiliyor...") : Tr(tr, L"Melt & Clear", L"Erit & Temizle"),
             stats.isMelting || stats.hasAnySnowPiles, 0u, stats.isMelting || stats.hasAnySnowPiles);

    wchar_t statusBuf[96]{};
    D2D1_COLOR_F statusCol = HexColor(colTextMuted);
    const AppRuleAction appRule = host_->GetActiveAppRuleAction();
    if (pomoState.active && pomoState.remainingSec > 0) {
        const int mm = pomoState.remainingSec / 60;
        const int ss = pomoState.remainingSec % 60;
        const wchar_t* phaseLbl = pomoState.paused
                                      ? Tr(tr, L"Paused", L"Duraklatıldı")
                                      : (pomoState.phase == PomodoroPhase::Focus
                                             ? Tr(tr, L"Focus", L"Odak")
                                             : Tr(tr, L"Break", L"Mola"));
        swprintf_s(statusBuf, L"\x23F1 %s %02d:%02d \x00B7 %u Hz", phaseLbl, mm, ss, nativeHz);
        statusCol = pomoState.paused ? HexColor(colTextSecondary) : accentCol;
    } else if (s.manualPaused) {
        wcsncpy_s(statusBuf, Tr(tr, L"● Paused · 0% GPU", L"● Duraklatıldı · %0 GPU"), _TRUNCATE);
        statusCol = HexColor(colWarn);
    } else if (autoPausedFs) {
        wcsncpy_s(statusBuf, Tr(tr, L"● Fullscreen Pause · 0%", L"● Tam Ekran · %0 GPU"), _TRUNCATE);
        statusCol = HexColor(colWarn);
    } else if (appRule == AppRuleAction::Pause) {
        wcsncpy_s(statusBuf, Tr(tr, L"● App Rule Pause · 0%", L"● Uygulama Kuralı · %0"), _TRUNCATE);
        statusCol = HexColor(colWarn);
    } else if (host_->IsBatteryEcoPaused()) {
        wcsncpy_s(statusBuf, Tr(tr, L"● Eco Pause · 0% GPU", L"● Pil Tasarrufu · %0"), _TRUNCATE);
        statusCol = HexColor(colWarn);
    } else {
        const wchar_t* fpsTxt = host_->IsBatteryThrottled()
                                    ? L"30 FPS"
                                    : ((s.fpsCap == FramePacingMode::Native) ? Tr(tr, L"Native", L"Doğal")
                                                                             : (s.fpsCap == FramePacingMode::Fps30 ? L"30 FPS" : L"60 FPS"));
        if (appRule == AppRuleAction::Gentle) {
            swprintf_s(statusBuf, Tr(tr, L"● Gentle · %u active · %s", L"● Hafif · %u aktif · %s"), stats.activeParticles, fpsTxt);
            statusCol = accentCol;
        } else if (s.fpsCap == FramePacingMode::Native && !host_->IsBatteryThrottled()) {
            swprintf_s(statusBuf, Tr(tr, L"● %u active · %u Hz", L"● %u aktif · %u Hz"), stats.activeParticles, nativeHz);
        } else {
            swprintf_s(statusBuf, Tr(tr, L"● %u active · %s", L"● %u aktif · %s"), stats.activeParticles, fpsTxt);
        }
    }
    drawTxt(statusBuf, fmtRight_.Get(), D2D1::RectF(144.0f, 626.0f, kContentR, 654.0f), statusCol);

    // =========================================================================
    // 5. TARGET WINDOW DROPDOWN POPOVER (Tab 3 System when open)
    // =========================================================================
    if (dropdownOpen_ && activeTab_ == FlyoutTab::System && s.targetMode == TargetMode::SingleWindow) {
        uint32_t winCount = 0;
        const SelectableWindowEntry* wins = host_->GetTargetWindows(&winCount);
        const int visibleRows = std::max(1, std::min<int>(static_cast<int>(winCount), kDropdownMaxVisibleRows));
        const D2D1_RECT_F pop = D2D1::RectF(
            kRectTargetDrop.left,
            kRectTargetDrop.bottom + 4.0f,
            360.0f,
            kRectTargetDrop.bottom + 8.0f + static_cast<float>(visibleRows) * kDropdownRowHeight);

        fillRR(pop, 10.0f, HexColor(colDropdownBg, 0.98f));
        strokeRR(pop, 10.0f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.16f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), 1.0f);

        if (winCount == 0) {
            drawTxt(Tr(tr, L"No open windows found", L"Açık pencere bulunamadı"), fmtBody_.Get(),
                    D2D1::RectF(pop.left + 10.0f, pop.top + 2.0f, pop.right - 10.0f, pop.bottom - 2.0f), HexColor(colTextMuted));
        } else {
            const int maxScroll = std::max(0, static_cast<int>(winCount) - visibleRows);
            dropdownScrollOffset_ = std::clamp(dropdownScrollOffset_, 0, maxScroll);
            for (int r = 0; r < visibleRows; ++r) {
                const int idx = dropdownScrollOffset_ + r;
                const D2D1_RECT_F rowR = D2D1::RectF(
                    pop.left + 4.0f, pop.top + 2.0f + static_cast<float>(r) * kDropdownRowHeight,
                    pop.right - 4.0f, pop.top + 2.0f + static_cast<float>(r + 1) * kDropdownRowHeight);
                const bool isSel = (wins[idx].hwnd == s.targetWindow);
                const bool isHov = PtInRectDip(hoverDip_.x, hoverDip_.y, rowR);
                if (isSel) fillRR(rowR, 6.0f, D2D1::ColorF(accentR_, accentG_, accentB_, light ? 0.16f : 0.24f));
                else if (isHov) fillRR(rowR, 6.0f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.06f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f));
                drawTxt(wins[idx].displayLabel, fmtBody_.Get(), D2D1::RectF(rowR.left + 8.0f, rowR.top, rowR.right - 8.0f, rowR.bottom),
                        isSel ? accentCol : HexColor(colTextPrimary));
            }
        }
    }

    // =========================================================================
    // 5B. INTERACTIVE SFX GRANULAR POPOVER (Tab 1 Effects when open)
    // =========================================================================
    if (sfxPopoverOpen_ && activeTab_ == FlyoutTab::Effects) {
        // Soft multi-layer elevation shadow so the frosted popover floats cleanly over the Effects cards
        fillRR(D2D1::RectF(kRectSfxPopover.left - 2.0f, kRectSfxPopover.top + 3.0f,
                           kRectSfxPopover.right + 2.0f, kRectSfxPopover.bottom + 5.0f),
               14.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, light ? 0.07f : 0.24f));
        fillRR(D2D1::RectF(kRectSfxPopover.left - 1.0f, kRectSfxPopover.top + 1.0f,
                           kRectSfxPopover.right + 1.0f, kRectSfxPopover.bottom + 2.0f),
               13.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, light ? 0.05f : 0.16f));

        fillRR(kRectSfxPopover, 12.0f, HexColor(colDropdownBg, 0.985f));
        strokeRR(kRectSfxPopover, 12.0f,
                 light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.16f)
                       : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.15f), 1.0f);

        auto drawPopoverToggle = [&](const D2D1_RECT_F& r, const wchar_t* label, int animIdx, bool isHeader, bool dimmed) {
            const bool hov = PtInRectDip(hoverDip_.x, hoverDip_.y, r);
            const float t = std::clamp(toggleAnim_[static_cast<size_t>(animIdx)], 0.0f, 1.0f);
            const float dimMul = dimmed ? 0.48f : 1.0f;
            if (hov) {
                fillRR(r, 7.0f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.06f)
                                      : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.07f));
            }
            const D2D1_COLOR_F txtCol = light
                ? D2D1::ColorF(0.28f - 0.19f * t, 0.30f - 0.19f * t, 0.36f - 0.21f * t, dimMul)
                : D2D1::ColorF(0.76f + 0.20f * t, 0.78f + 0.18f * t, 0.82f + 0.15f * t, dimMul);
            drawTxt(label, isHeader ? fmtBodyMed_.Get() : fmtBody_.Get(),
                    D2D1::RectF(r.left + 8.0f, r.top, r.right - 44.0f, r.bottom), txtCol);

            const float midY = 0.5f * (r.top + r.bottom);
            const D2D1_RECT_F sw = D2D1::RectF(r.right - 36.0f, midY - 8.0f, r.right - 8.0f, midY + 8.0f);
            const D2D1_COLOR_F trackCol = light
                ? D2D1::ColorF(0.74f + (accentR_ - 0.74f) * t, 0.77f + (accentG_ - 0.77f) * t,
                               0.82f + (accentB_ - 0.82f) * t, (0.82f + 0.16f * t) * dimMul)
                : D2D1::ColorF(0.20f + (accentR_ - 0.20f) * t, 0.22f + (accentG_ - 0.22f) * t,
                               0.26f + (accentB_ - 0.26f) * t, (0.45f + 0.45f * t) * dimMul);
            fillRR(sw, 8.0f, trackCol);
            strokeRR(sw, 8.0f, light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.12f * dimMul)
                                     : D2D1::ColorF(1.0f, 1.0f, 1.0f, (0.10f + 0.08f * t) * dimMul), 1.0f);

            const float knobX = (sw.left + 8.0f) + t * ((sw.right - 8.0f) - (sw.left + 8.0f));
            const float knobR = hov ? 5.6f : 5.0f;
            br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, (light ? 0.98f : (0.88f + 0.12f * t)) * dimMul));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, midY), knobR, knobR), br);
        };

        drawPopoverToggle(RectSfxPopoverRow(0), Tr(tr, L"Interactive SFX", L"Efekt sesleri"), 26, true, false);
        drawHairline(kRectSfxPopover.left + 10.0f, kRectSfxPopover.right - 10.0f, 330.0f);

        const wchar_t* kSfxRowLabels[5] = {
            Tr(tr, L"Corner frost wipe",    L"Köşe kırağı silme"),
            Tr(tr, L"Hanging icicle snap",  L"Sarkıt kırılma sesi"),
            Tr(tr, L"Click ripple chime",   L"Tıklama dalga sesi"),
            Tr(tr, L"Diorama clicks",       L"Sahne / diorama tık"),
            Tr(tr, L"UI & focus clicks",    L"Arayüz & odak tıkları")
        };
        for (int i = 0; i < 5; ++i) {
            drawPopoverToggle(RectSfxPopoverRow(1 + i), kSfxRowLabels[i], 27 + i, false, !s.interactiveSfx);
        }
    }

    // Subtle specular outer glass rim
    strokeRR(D2D1::RectF(0.5f, 0.5f, kFlyoutWidthDip - 0.5f, kFlyoutHeightDip - 0.5f), 10.0f,
             light ? D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.12f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.09f), 1.0f);

    if (pushedOpenFade) {
        rt->PopLayer();
    }
    if (rt->EndDraw() == D2DERR_RECREATE_TARGET && rt == this->renderTarget_.Get()) {
        ReleaseFlyoutRenderResources();
    }
}

int TrayUI::ComputeHoveredControlId(float mx, float my) const noexcept {
    if (!host_) return -1;
    if (dropdownOpen_ && activeTab_ == FlyoutTab::System &&
        host_->GetAppSettings().targetMode == TargetMode::SingleWindow) {
        uint32_t winCount = 0;
        host_->GetTargetWindows(&winCount);
        const int visibleRows = std::min<int>(static_cast<int>(winCount), kDropdownMaxVisibleRows);
        const float firstRowTop = kRectTargetDrop.bottom + 6.0f;
        if (visibleRows > 0 && mx >= kRectTargetDrop.left + 4.0f && mx <= 356.0f && my >= firstRowTop) {
            const int row = static_cast<int>((my - firstRowTop) / kDropdownRowHeight);
            if (row >= 0 && row < visibleRows) return 500 + row;
        }
        return -1;
    }

    if (sfxPopoverOpen_ && activeTab_ == FlyoutTab::Effects) {
        for (int r = 0; r < 6; ++r) {
            if (PtInRectDip(mx, my, RectSfxPopoverRow(r))) return 520 + r;
        }
        if (PtInRectDip(mx, my, kRectAmbientSfxBtn)) return 262;
        return -1;
    }

    if (PtInRectDip(mx, my, kRectFocusBtn)) return 4;
    if (PtInRectDip(mx, my, kRectPauseBtn)) return 1;
    if (PtInRectDip(mx, my, kRectPinBtn))   return 2;
    if (PtInRectDip(mx, my, kRectCloseBtn)) return 3;
    for (int t = 0; t < 5; ++t) if (PtInRectDip(mx, my, RectTab(t))) return 10 + t;
    if (PtInRectDip(mx, my, kRectMeltBtn))  return 20;

    if (activeTab_ == FlyoutTab::Weather) {
        if (PtInRectDip(mx, my, kRectAutoCycleBtn)) return 124;
        if (PtInRectDip(mx, my, kRectResetPhysBtn)) return 125;
        for (int i = 0; i < 13; ++i) if (PtInRectDip(mx, my, RectPresetPill(i))) return 100 + i;
        if (PtInRectDip(mx, my, kRectUserSlot1)) return 120;
        if (PtInRectDip(mx, my, kRectUserSave1)) return 121;
        if (PtInRectDip(mx, my, kRectUserSlot2)) return 122;
        if (PtInRectDip(mx, my, kRectUserSave2)) return 123;
        for (int r = 0; r < 8; ++r) if (PtInRectDip(mx, my, RectWeatherSlider(r))) return 140 + r;
        if (PtInRectDip(mx, my, kRectBottomSnowRow)) return 150;
    } else if (activeTab_ == FlyoutTab::Effects) {
        for (int i = 0; i < 7; ++i) if (PtInRectDip(mx, my, RectThemeSwatch(i))) return 200 + i;
        for (int i = 0; i < 8; ++i) if (PtInRectDip(mx, my, RectEffectRow(i)))   return 210 + i;
        if (PtInRectDip(mx, my, kRectAudioRow)) return 220;
        for (int i = 0; i < 3; ++i) if (PtInRectDip(mx, my, RectAudioProfile(i))) return 222 + i;
        if (PtInRectDip(mx, my, kRectAudioGainSlider)) return 228;
        for (int i = 0; i < 5; ++i) if (PtInRectDip(mx, my, RectVizPos(i)))   return 230 + i;
        for (int i = 0; i < 3; ++i) if (PtInRectDip(mx, my, RectVizStyle(i))) return 240 + i;
        if (PtInRectDip(mx, my, kRectAmbientSfxBtn)) return 262;
        if (PtInRectDip(mx, my, kRectAmbientRow)) return 250;
        for (int i = 0; i < 8; ++i) if (PtInRectDip(mx, my, RectAmbientMode(i))) return 251 + i;
        if (host_->GetAppSettings().ambientSoundMode == AmbientSoundMode::Mixer) {
            for (int ch = 0; ch < 6; ++ch) {
                const D2D1_RECT_F mr = RectMixerFader(ch);
                if (PtInRectDip(mx, my, mr) && mx >= mr.left + 26.0f) return 268 + ch;
            }
        }
        if (PtInRectDip(mx, my, kRectAmbientVolSlider) && mx >= kSliderTrackLeft - 10.0f && mx <= kSliderTrackRight + 10.0f) return 260;
        for (int i = 0; i < 3; ++i) if (PtInRectDip(mx, my, RectAmbientDuck(i))) return 263 + i;
    } else if (activeTab_ == FlyoutTab::Scene) {
        if (PtInRectDip(mx, my, kRectSceneCopyBtn))  return 246;
        if (PtInRectDip(mx, my, kRectScenePasteBtn)) return 247;
        for (int i = 0; i < static_cast<int>(MoodSceneId::Count); ++i) if (PtInRectDip(mx, my, RectMoodScenePill(i))) return 250 + i;
        for (int i = 0; i < 10; ++i) if (PtInRectDip(mx, my, RectDioramaCard(i)))  return 260 + i;
        for (int i = 0; i < 3; ++i) if (PtInRectDip(mx, my, RectDioramaPos(i)))   return 275 + i;
        for (int i = 0; i < 3; ++i) if (PtInRectDip(mx, my, RectDioramaScale(i))) return 280 + i;
        if (PtInRectDip(mx, my, kRectDioramaOffsetSlider)) return 288;
        if (PtInRectDip(mx, my, kRectWidgetMasterRow)) return 290;
        if (PtInRectDip(mx, my, kRectWidgetClockBtn))  return 291;
        if (PtInRectDip(mx, my, kRectWidgetMediaBtn))  return 292;
        if (PtInRectDip(mx, my, kRectWidgetStyleBtn))  return 298;
        for (int i = 0; i < 4; ++i) if (PtInRectDip(mx, my, RectWidgetPos(i))) return 293 + i;
    } else if (activeTab_ == FlyoutTab::Focus) {
        if (PtInRectDip(mx, my, kRectPomoStartBtn))     return 400;
        if (PtInRectDip(mx, my, kRectPomoResetBtn))     return 401;
        if (PtInRectDip(mx, my, kRectPomoSkipBtn))      return 402;
        if (PtInRectDip(mx, my, kRectZenLaunchBtn))     return 403;
        if (PtInRectDip(mx, my, kRectZenDimRow))        return 404;
        if (PtInRectDip(mx, my, kRectZenDioramaRow))    return 405;
        if (PtInRectDip(mx, my, kRectZenBreathRow))     return 406;
        for (int i = 0; i < 4; ++i) if (PtInRectDip(mx, my, RectPomoPreset(i))) return 410 + i;
        if (PtInRectDip(mx, my, kRectCustomFocusMinus)) return 418;
        if (PtInRectDip(mx, my, kRectCustomFocusPlus))  return 419;
        if (PtInRectDip(mx, my, kRectCustomBreakMinus)) return 420;
        if (PtInRectDip(mx, my, kRectCustomBreakPlus))  return 421;
        if (PtInRectDip(mx, my, kRectPomoChimeRow))     return 414;
        if (PtInRectDip(mx, my, kRectPomoAutoAmbRow))   return 415;
        if (PtInRectDip(mx, my, kRectPomoBreakAtmoRow)) return 416;
    } else {
        if (PtInRectDip(mx, my, kRectModeDesktop))     return 300;
        if (PtInRectDip(mx, my, kRectModeDesktopOnly)) return 304;
        if (PtInRectDip(mx, my, kRectModeTarget))      return 301;
        if (host_->GetAppSettings().targetMode == TargetMode::SingleWindow) {
            if (PtInRectDip(mx, my, kRectTargetDrop)) return 302;
            if (PtInRectDip(mx, my, kRectTargetRefr)) return 303;
        } else {
            const uint32_t monCount = std::clamp<uint32_t>(host_->GetMonitorCount(), 1u, 4u);
            const int btnCount = (monCount > 1u) ? static_cast<int>(monCount + 2u) : 2;
            for (int m = 0; m < btnCount; ++m) if (PtInRectDip(mx, my, RectMonitorBtn(m, btnCount))) return 310 + m;
        }
        for (int i = 0; i < 3; ++i) if (PtInRectDip(mx, my, RectFpsBtn(i))) return 320 + i;
        if (PtInRectDip(mx, my, kRectCityChip))      return 339;
        if (PtInRectDip(mx, my, kRectSchedDayBtn))   return 341;
        if (PtInRectDip(mx, my, kRectSchedNightBtn)) return 342;
        if (PtInRectDip(mx, my, kRectSchedRow))      return 340;
        for (int i = 0; i < 7; ++i) if (PtInRectDip(mx, my, RectSystemRow(i))) return 330 + i;
        if (PtInRectDip(mx, my, kRectLangBtn))   return 345;
        if (PtInRectDip(mx, my, kRectThemeBtn))  return 346;
        if (PtInRectDip(mx, my, kRectUpdateBtn)) return 347;
        if (PtInRectDip(mx, my, kRectRulePause))  return 350;
        if (PtInRectDip(mx, my, kRectRuleGentle)) return 351;
        if (PtInRectDip(mx, my, kRectRuleClear))  return 352;
    }
    return -1;
}

void TrayUI::ApplySliderAtX(SliderId slider, float mx) noexcept {
    if (!host_ || slider == SliderId::None) return;
    float trackL = kSliderTrackLeft;
    float trackR = kSliderTrackRight;
    if (slider >= SliderId::MixRain && slider <= SliderId::MixFocus) {
        const int ch = static_cast<int>(slider) - static_cast<int>(SliderId::MixRain);
        const D2D1_RECT_F mr = RectMixerFader(ch);
        trackL = mr.left + 29.0f;
        trackR = mr.right - 24.0f;
    }
    const float t = std::clamp((mx - trackL) / std::max(1.0f, trackR - trackL), 0.0f, 1.0f);
    AppSettings s = host_->GetAppSettings();

    switch (slider) {
        case SliderId::Density:      s.particleCount   = static_cast<uint32_t>(std::lround(50.0f + t * 1450.0f)); s.preset = PresetId::Custom; break;
        case SliderId::FallSpeed:    s.fallSpeed       = 0.30f + t * 2.20f; s.preset = PresetId::Custom; break;
        case SliderId::Wind:         s.windDirection   = -1.00f + t * 2.00f; if (std::abs(s.windDirection) < 0.03f) s.windDirection = 0.0f; s.preset = PresetId::Custom; break;
        case SliderId::Gustiness:    s.gustiness       = t; s.preset = PresetId::Custom; break;
        case SliderId::ParticleSize: s.particleSize    = 0.50f + t * 1.30f; s.preset = PresetId::Custom; break;
        case SliderId::Opacity:      s.particleOpacity = 0.25f + t * 0.75f; s.preset = PresetId::Custom; break;
        case SliderId::AccumSpeed:   s.accumSpeed      = 0.20f + t * 2.30f; s.preset = PresetId::Custom; break;
        case SliderId::MaxPile:      s.maxPileScale    = 0.40f + t * 1.40f; s.preset = PresetId::Custom; break;
        case SliderId::AudioGain:     s.audioSensitivity   = 0.25f + t * 2.25f; break;
        case SliderId::AmbientVol:    s.ambientSoundVolume = 0.05f + t * 0.95f; break;
        case SliderId::DioramaOffset: s.dioramaOffsetX     = -1.00f + t * 2.00f; if (std::abs(s.dioramaOffsetX) < 0.04f) s.dioramaOffsetX = 0.0f; break;
        case SliderId::MixRain:       s.ambientMixRain     = t; s.ambientSoundMode = AmbientSoundMode::Mixer; s.ambientSound = true; break;
        case SliderId::MixFire:       s.ambientMixFire     = t; s.ambientSoundMode = AmbientSoundMode::Mixer; s.ambientSound = true; break;
        case SliderId::MixWind:       s.ambientMixWind     = t; s.ambientSoundMode = AmbientSoundMode::Mixer; s.ambientSound = true; break;
        case SliderId::MixCrickets:   s.ambientMixCrickets = t; s.ambientSoundMode = AmbientSoundMode::Mixer; s.ambientSound = true; break;
        case SliderId::MixOcean:      s.ambientMixOcean    = t; s.ambientSoundMode = AmbientSoundMode::Mixer; s.ambientSound = true; break;
        case SliderId::MixFocus:      s.ambientMixFocus    = t; s.ambientSoundMode = AmbientSoundMode::Mixer; s.ambientSound = true; break;
        default: return;
    }

    host_->OnSettingsChanged(s, false);
}

void TrayUI::OnFlyoutMouseDown(float mx, float my) noexcept {
    if (!host_) return;
    AppSettings s = host_->GetAppSettings();

    // 1. Target Window Dropdown
    if (dropdownOpen_ && activeTab_ == FlyoutTab::System && s.targetMode == TargetMode::SingleWindow) {
        uint32_t winCount = 0;
        const SelectableWindowEntry* wins = host_->GetTargetWindows(&winCount);
        const int visibleRows = std::max(1, std::min<int>(static_cast<int>(winCount), kDropdownMaxVisibleRows));
        const D2D1_RECT_F pop = D2D1::RectF(
            kRectTargetDrop.left, kRectTargetDrop.bottom + 4.0f,
            360.0f, kRectTargetDrop.bottom + 8.0f + static_cast<float>(visibleRows) * kDropdownRowHeight);
        if (PtInRectDip(mx, my, pop) && winCount > 0) {
            const int row = static_cast<int>((my - (pop.top + 2.0f)) / kDropdownRowHeight);
            const int idx = dropdownScrollOffset_ + row;
            if (row >= 0 && row < visibleRows && idx >= 0 && idx < static_cast<int>(winCount)) {
                s.targetWindow = wins[idx].hwnd;
                s.targetMode = TargetMode::SingleWindow;
                wcsncpy_s(s.targetWindowExe, wins[idx].exeName, _TRUNCATE);
                wcsncpy_s(selectedWindowLabel_, wins[idx].displayLabel, _TRUNCATE);
                host_->OnSettingsChanged(s, true);
            }
        }
        dropdownOpen_ = false;
        return;
    }

    // 1B. Interactive SFX Granular Popover (Tab 1 Effects)
    if (sfxPopoverOpen_ && activeTab_ == FlyoutTab::Effects) {
        if (PtInRectDip(mx, my, kRectSfxPopover)) {
            if (PtInRectDip(mx, my, RectSfxPopoverRow(0))) {
                s.interactiveSfx = !s.interactiveSfx;
                host_->OnSettingsChanged(s, true);
                return;
            }
            bool* sfxSubBools[5] = {
                &s.sfxFrostWipe, &s.sfxIcicleSnap, &s.sfxClickRipple,
                &s.sfxDiorama, &s.sfxUiFeedback
            };
            for (int i = 0; i < 5; ++i) {
                if (PtInRectDip(mx, my, RectSfxPopoverRow(1 + i))) {
                    *sfxSubBools[i] = !(*sfxSubBools[i]);
                    if (*sfxSubBools[i] && !s.interactiveSfx) {
                        s.interactiveSfx = true;
                    }
                    host_->OnSettingsChanged(s, true);
                    return;
                }
            }
            return;
        }
        sfxPopoverOpen_ = false;
        if (PtInRectDip(mx, my, kRectAmbientSfxBtn)) {
            return;
        }
        return;
    }

    // Commit active inline city input if clicking anywhere outside the city chip
    if (editingCity_ && !(activeTab_ == FlyoutTab::System && PtInRectDip(mx, my, kRectCityChip))) {
        CommitCityEdit(true);
        s = host_->GetAppSettings();
    }

    // 2. Shared Header + 5-Tab Bar + Footer
    if (PtInRectDip(mx, my, kRectFocusBtn)) { SwitchTab(static_cast<int>(FlyoutTab::Focus)); return; }
    if (PtInRectDip(mx, my, kRectPauseBtn)) { s.manualPaused = !s.manualPaused; host_->OnSettingsChanged(s, false); return; }
    if (PtInRectDip(mx, my, kRectPinBtn))   { pinned_ = !pinned_; return; }
    if (PtInRectDip(mx, my, kRectCloseBtn)) { HideFlyout(); return; }
    // Allow dragging the floating flyout cleanly by grabbing empty space in the Hero card
    if (PtInRectDip(mx, my, kRectHeroCard) && flyoutHwnd_) {
        ReleaseCapture();
        SendMessageW(flyoutHwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return;
    }
    for (int t = 0; t < 5; ++t) {
        if (PtInRectDip(mx, my, RectTab(t))) {
            SwitchTab(t);
            return;
        }
    }
    if (PtInRectDip(mx, my, kRectMeltBtn)) { host_->OnMeltSnowRequested(); return; }

    // 3. Per-Tab Controls
    if (activeTab_ == FlyoutTab::Weather) {
        if (PtInRectDip(mx, my, kRectAutoCycleBtn)) {
            s.autoCyclePresets = !s.autoCyclePresets;
            host_->OnSettingsChanged(s, true);
            return;
        }
        if (PtInRectDip(mx, my, kRectResetPhysBtn)) {
            const PresetId resetTarget = (s.preset == PresetId::Custom) ? PresetId::HeavySnow : s.preset;
            ApplyPresetToSettings(resetTarget, s);
            host_->OnSettingsChanged(s, true);
            return;
        }
        static constexpr PresetId kPresetIds[13] = {
            PresetId::GentleSnow, PresetId::HeavySnow, PresetId::Blizzard,
            PresetId::LightRain,  PresetId::HeavyStorm, PresetId::AutumnLeaves,
            PresetId::Sakura,     PresetId::NightEmbers, PresetId::Starfall,
            PresetId::Aurora,     PresetId::Fireflies,  PresetId::Dandelion,
            PresetId::LoFiBokeh
        };
        for (int i = 0; i < 13; ++i) {
            if (PtInRectDip(mx, my, RectPresetPill(i))) {
                ApplyPresetToSettings(kPresetIds[i], s);
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectUserSlot1)) {
            if (s.userPresets[0].valid) { ApplyPresetToSettings(PresetId::UserSlot1, s); host_->OnSettingsChanged(s, true); }
            else { host_->OnSaveUserPreset(0); }
            return;
        }
        if (PtInRectDip(mx, my, kRectUserSave1)) { host_->OnSaveUserPreset(0); return; }
        if (PtInRectDip(mx, my, kRectUserSlot2)) {
            if (s.userPresets[1].valid) { ApplyPresetToSettings(PresetId::UserSlot2, s); host_->OnSettingsChanged(s, true); }
            else { host_->OnSaveUserPreset(1); }
            return;
        }
        if (PtInRectDip(mx, my, kRectUserSave2)) { host_->OnSaveUserPreset(1); return; }

        for (int r = 0; r < 8; ++r) {
            if (PtInRectDip(mx, my, RectWeatherSlider(r)) && mx >= kSliderTrackLeft - 10.0f && mx <= kSliderTrackRight + 10.0f) {
                activeSlider_ = static_cast<SliderId>(r);
                SetCapture(flyoutHwnd_);
                ApplySliderAtX(activeSlider_, mx);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectBottomSnowRow)) { s.bottomEdgeSnow = !s.bottomEdgeSnow; host_->OnSettingsChanged(s, true); return; }
    } else if (activeTab_ == FlyoutTab::Effects) {
        static constexpr ThemePalette kThemeVals[7] = {
            ThemePalette::Default, ThemePalette::WindowsAccent, ThemePalette::WallpaperAdaptive,
            ThemePalette::Glacier, ThemePalette::CyberNeon, ThemePalette::BloodMoon, ThemePalette::Gold
        };
        for (int i = 0; i < 7; ++i) {
            if (PtInRectDip(mx, my, RectThemeSwatch(i))) {
                s.themePalette = kThemeVals[i];
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        bool* effectBools[8] = {
            &s.dayNightTint, &s.rimeFrost, &s.icicles, &s.windowDroplets,
            &s.cursorWind, &s.clickRipple, &s.typingBreeze, &s.stormLightning
        };
        for (int i = 0; i < 8; ++i) {
            if (PtInRectDip(mx, my, RectEffectRow(i))) {
                *effectBools[i] = !(*effectBools[i]);
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectAudioRow)) { s.audioReactive = !s.audioReactive; host_->OnSettingsChanged(s, true); return; }
        for (int i = 0; i < 3; ++i) {
            if (PtInRectDip(mx, my, RectAudioProfile(i))) {
                s.audioProfile = static_cast<AudioProfile>(i);
                s.audioReactive = true;
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectAudioGainSlider) && mx >= kSliderTrackLeft - 10.0f && mx <= kSliderTrackRight + 10.0f) {
            activeSlider_ = SliderId::AudioGain;
            SetCapture(flyoutHwnd_);
            ApplySliderAtX(SliderId::AudioGain, mx);
            return;
        }
        for (int i = 0; i < 5; ++i) {
            if (PtInRectDip(mx, my, RectVizPos(i))) {
                s.audioVizPos = static_cast<AudioVizPosition>(i);
                if (s.audioVizPos != AudioVizPosition::Off) s.audioReactive = true;
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (PtInRectDip(mx, my, RectVizStyle(i))) {
                s.audioVizStyle = static_cast<AudioVizStyle>(i);
                if (s.audioVizStyle == AudioVizStyle::EdgeGlow) {
                    s.audioReactive = true;
                    if (s.audioVizPos == AudioVizPosition::Off) s.audioVizPos = AudioVizPosition::BottomRight;
                }
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectAmbientSfxBtn)) {
            sfxPopoverOpen_ = !sfxPopoverOpen_;
            return;
        }
        if (PtInRectDip(mx, my, kRectAmbientRow)) {
            s.ambientSound = !s.ambientSound;
            host_->OnSettingsChanged(s, true);
            return;
        }
        static constexpr AmbientSoundMode kAmbVals[8] = {
            AmbientSoundMode::Auto, AmbientSoundMode::Rain, AmbientSoundMode::Fireplace,
            AmbientSoundMode::Wind, AmbientSoundMode::Crickets, AmbientSoundMode::Ocean,
            AmbientSoundMode::FocusNoise, AmbientSoundMode::Mixer
        };
        for (int i = 0; i < 8; ++i) {
            if (PtInRectDip(mx, my, RectAmbientMode(i))) {
                s.ambientSoundMode = kAmbVals[i];
                s.ambientSound = true;
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (s.ambientSoundMode == AmbientSoundMode::Mixer) {
            for (int ch = 0; ch < 6; ++ch) {
                const D2D1_RECT_F mr = RectMixerFader(ch);
                // Ignore clicks on the left label text so clicking channel name never snaps volume to 0%.
                if (PtInRectDip(mx, my, mr) && mx >= mr.left + 26.0f) {
                    activeSlider_ = static_cast<SliderId>(static_cast<int>(SliderId::MixRain) + ch);
                    SetCapture(flyoutHwnd_);
                    ApplySliderAtX(activeSlider_, mx);
                    return;
                }
            }
        }
        if (PtInRectDip(mx, my, kRectAmbientVolSlider) && mx >= kSliderTrackLeft - 10.0f && mx <= kSliderTrackRight + 10.0f) {
            activeSlider_ = SliderId::AmbientVol;
            SetCapture(flyoutHwnd_);
            ApplySliderAtX(SliderId::AmbientVol, mx);
            return;
        }
        for (int i = 0; i < 3; ++i) {
            if (PtInRectDip(mx, my, RectAmbientDuck(i))) {
                s.ambientDuckMode = static_cast<AmbientDuckMode>(i);
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
    } else if (activeTab_ == FlyoutTab::Scene) {
        if (PtInRectDip(mx, my, kRectSceneCopyBtn)) {
            sceneToastKind_ = host_->OnCopySceneCode() ? 1 : 3;
            sceneToastTimer_ = 2.4f;
            flyoutDirty_ = true;
            return;
        }
        if (PtInRectDip(mx, my, kRectScenePasteBtn)) {
            sceneToastKind_ = host_->OnPasteSceneCode() ? 2 : 3;
            sceneToastTimer_ = 2.4f;
            flyoutDirty_ = true;
            return;
        }
        for (int i = 0; i < static_cast<int>(MoodSceneId::Count); ++i) {
            if (PtInRectDip(mx, my, RectMoodScenePill(i))) {
                host_->OnApplyMoodScene(static_cast<MoodSceneId>(i));
                return;
            }
        }
        for (int i = 0; i < 10; ++i) {
            if (PtInRectDip(mx, my, RectDioramaCard(i))) {
                s.dioramaScene = static_cast<DioramaScene>(i);
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (PtInRectDip(mx, my, RectDioramaPos(i))) {
                s.dioramaPos = static_cast<DioramaPosition>(i);
                s.dioramaOffsetX = 0.0f;
                if (s.dioramaScene == DioramaScene::Off) s.dioramaScene = DioramaScene::Auto;
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (PtInRectDip(mx, my, RectDioramaScale(i))) {
                s.dioramaScale = static_cast<uint32_t>(i + 2);
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectDioramaOffsetSlider) && mx >= kSliderTrackLeft - 10.0f && mx <= kSliderTrackRight + 10.0f) {
            activeSlider_ = SliderId::DioramaOffset;
            SetCapture(flyoutHwnd_);
            ApplySliderAtX(SliderId::DioramaOffset, mx);
            return;
        }
        if (PtInRectDip(mx, my, kRectWidgetMasterRow)) { s.desktopWidget = !s.desktopWidget; host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectWidgetClockBtn))  { s.widgetShowClock = !s.widgetShowClock; s.desktopWidget = true; host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectWidgetMediaBtn))  { s.widgetShowMedia = !s.widgetShowMedia; s.desktopWidget = true; host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectWidgetStyleBtn))  {
            s.widgetStyle = static_cast<DesktopWidgetStyle>((static_cast<uint8_t>(s.widgetStyle) + 1u) % 3u);
            s.desktopWidget = true;
            host_->OnSettingsChanged(s, true);
            return;
        }
        for (int i = 0; i < 4; ++i) {
            if (PtInRectDip(mx, my, RectWidgetPos(i))) {
                s.widgetPos = static_cast<DesktopWidgetPos>(i);
                s.desktopWidget = true;
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
    } else if (activeTab_ == FlyoutTab::Focus) {
        if (PtInRectDip(mx, my, kRectPomoStartBtn)) { host_->TogglePomodoro(); return; }
        if (PtInRectDip(mx, my, kRectPomoResetBtn)) { host_->ResetPomodoro();  return; }
        if (PtInRectDip(mx, my, kRectPomoSkipBtn))  { host_->SkipPomodoroPhase(); return; }
        if (PtInRectDip(mx, my, kRectZenLaunchBtn)) {
            host_->SetZenFullscreen(!host_->GetPomodoroState().zenFullscreen);
            return;
        }
        if (PtInRectDip(mx, my, kRectZenDimRow))      { s.zenDimWallpaper   = !s.zenDimWallpaper;   host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectZenDioramaRow))  { s.zenShowDiorama    = !s.zenShowDiorama;    host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectZenBreathRow))   { s.zenBreathingPacer = !s.zenBreathingPacer; host_->OnSettingsChanged(s, true); return; }
        for (int i = 0; i < 4; ++i) {
            if (PtInRectDip(mx, my, RectPomoPreset(i))) {
                s.pomodoroPreset = static_cast<PomodoroPreset>(i);
                host_->OnSettingsChanged(s, true);
                return;
            }
        }
        if (PtInRectDip(mx, my, kRectCustomFocusMinus)) { s.pomodoroPreset = PomodoroPreset::Custom; s.pomoCustomFocusMin = std::max<int32_t>(5, s.pomoCustomFocusMin - 5); host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectCustomFocusPlus))  { s.pomodoroPreset = PomodoroPreset::Custom; s.pomoCustomFocusMin = std::min<int32_t>(120, s.pomoCustomFocusMin + 5); host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectCustomBreakMinus)) { s.pomodoroPreset = PomodoroPreset::Custom; s.pomoCustomBreakMin = std::max<int32_t>(1, s.pomoCustomBreakMin - 1); host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectCustomBreakPlus))  { s.pomodoroPreset = PomodoroPreset::Custom; s.pomoCustomBreakMin = std::min<int32_t>(30, s.pomoCustomBreakMin + 1); host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectPomoChimeRow))     { s.ambientChime        = !s.ambientChime;        host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectPomoAutoAmbRow))   { s.zenAutoAmbient      = !s.zenAutoAmbient;      host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectPomoBreakAtmoRow)) { s.pomoBreakAtmosphere = !s.pomoBreakAtmosphere; host_->OnSettingsChanged(s, true); return; }
    } else {
        if (PtInRectDip(mx, my, kRectModeDesktop))     { s.targetMode = TargetMode::DesktopWide;  host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectModeDesktopOnly)) { s.targetMode = TargetMode::DesktopOnly;  host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, kRectModeTarget))      { s.targetMode = TargetMode::SingleWindow; host_->RefreshTargetWindows(); host_->OnSettingsChanged(s, true); return; }

        if (s.targetMode == TargetMode::SingleWindow) {
            if (PtInRectDip(mx, my, kRectTargetDrop)) { host_->RefreshTargetWindows(); dropdownOpen_ = !dropdownOpen_; dropdownScrollOffset_ = 0; return; }
            if (PtInRectDip(mx, my, kRectTargetRefr)) { host_->RefreshTargetWindows(); return; }
        } else {
            const uint32_t monCount = std::clamp<uint32_t>(host_->GetMonitorCount(), 1u, 4u);
            const int btnCount = (monCount > 1u) ? static_cast<int>(monCount + 2u) : 2;
            for (int m = 0; m < btnCount; ++m) {
                if (PtInRectDip(mx, my, RectMonitorBtn(m, btnCount))) {
                    s.monitorIndex = (m == 0) ? -1 : (m - 1);
                    host_->OnSettingsChanged(s, true);
                    return;
                }
            }
        }

        static constexpr FramePacingMode kFpsModes[3] = {FramePacingMode::Fps30, FramePacingMode::Fps60, FramePacingMode::Native};
        for (int i = 0; i < 3; ++i) {
            if (PtInRectDip(mx, my, RectFpsBtn(i))) {
                s.fpsCap = kFpsModes[i];
                host_->OnSettingsChanged(s, true);
                return;
            }
        }

        // Inline Live Weather City text input (click to type custom city, Enter to apply, Right-click to quick-cycle!)
        if (PtInRectDip(mx, my, kRectCityChip)) {
            if (!editingCity_) {
                editingCity_ = true;
                wcsncpy_s(cityEditBuf_, s.weatherCity, _TRUNCATE);
                if (flyoutHwnd_) SetFocus(flyoutHwnd_);
            }
            return;
        }

        // Appearance (Language / Light-Dark Theme) & Manual GitHub Update Checker
        if (PtInRectDip(mx, my, kRectLangBtn)) {
            s.uiLanguage = static_cast<UiLanguage>((static_cast<uint8_t>(s.uiLanguage) + 1u) % 3u);
            host_->OnSettingsChanged(s, true);
            return;
        }
        if (PtInRectDip(mx, my, kRectThemeBtn)) {
            s.uiTheme = static_cast<UiThemeMode>((static_cast<uint8_t>(s.uiTheme) + 1u) % 3u);
            if (s.uiTheme == UiThemeMode::Auto) {
                cachedSysLightTheme_ = QuerySystemLightTheme();
            }
            UpdateDwmThemeMode(ResolveThemeMode(s.uiTheme, cachedSysLightTheme_));
            host_->OnSettingsChanged(s, true);
            return;
        }
        if (PtInRectDip(mx, my, kRectUpdateBtn)) {
            host_->OnCheckUpdatesRequested();
            return;
        }

        if (PtInRectDip(mx, my, kRectSchedDayBtn)) {
            static constexpr PresetId kDayCycle[6] = {
                PresetId::Sakura, PresetId::Dandelion, PresetId::GentleSnow,
                PresetId::AutumnLeaves, PresetId::LightRain, PresetId::HeavySnow
            };
            size_t next = 0;
            for (size_t i = 0; i < std::size(kDayCycle); ++i) {
                if (kDayCycle[i] == s.scheduleDayPreset) { next = (i + 1u) % std::size(kDayCycle); break; }
            }
            s.scheduleDayPreset = kDayCycle[next];
            s.scheduleEnabled = true;
            host_->OnSettingsChanged(s, true);
            return;
        }
        if (PtInRectDip(mx, my, kRectSchedNightBtn)) {
            static constexpr PresetId kNightCycle[5] = {
                PresetId::Fireflies, PresetId::LoFiBokeh, PresetId::NightEmbers,
                PresetId::Starfall, PresetId::Aurora
            };
            size_t next = 0;
            for (size_t i = 0; i < std::size(kNightCycle); ++i) {
                if (kNightCycle[i] == s.scheduleNightPreset) { next = (i + 1u) % std::size(kNightCycle); break; }
            }
            s.scheduleNightPreset = kNightCycle[next];
            s.scheduleEnabled = true;
            host_->OnSettingsChanged(s, true);
            return;
        }
        if (PtInRectDip(mx, my, kRectSchedRow)) {
            s.scheduleEnabled = !s.scheduleEnabled;
            host_->OnSettingsChanged(s, true);
            return;
        }

        if (PtInRectDip(mx, my, RectSystemRow(0))) { s.autoPauseFullscreen = !s.autoPauseFullscreen; host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, RectSystemRow(1))) { s.batterySaver        = !s.batterySaver;        host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, RectSystemRow(2))) { s.globalHotkeys       = !s.globalHotkeys;       host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, RectSystemRow(3))) { s.perAppRules         = !s.perAppRules;         host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, RectSystemRow(4))) { s.liveWeather         = !s.liveWeather;         host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, RectSystemRow(5))) { s.hideInCapture       = !s.hideInCapture;       host_->OnSettingsChanged(s, true); return; }
        if (PtInRectDip(mx, my, RectSystemRow(6))) {
            const bool nowEnabled = !ConfigManager::IsStartWithWindowsEnabled();
            if (ConfigManager::SetStartWithWindows(nowEnabled)) startWithWindowsCached_ = nowEnabled;
            return;
        }

        if (PtInRectDip(mx, my, kRectRulePause)) {
            const wchar_t* exe = host_->GetLastExternalAppExe();
            if (exe && exe[0] != L'\0') host_->OnAddAppRule(exe, AppRuleAction::Pause);
            return;
        }
        if (PtInRectDip(mx, my, kRectRuleGentle)) {
            const wchar_t* exe = host_->GetLastExternalAppExe();
            if (exe && exe[0] != L'\0') host_->OnAddAppRule(exe, AppRuleAction::Gentle);
            return;
        }
        if (PtInRectDip(mx, my, kRectRuleClear)) { host_->OnClearAppRules(); return; }
    }
}

void TrayUI::OnFlyoutMouseMove(float mx, float my) noexcept {
    hoverDip_ = D2D1::Point2F(mx, my);
    if (activeSlider_ != SliderId::None) {
        ApplySliderAtX(activeSlider_, mx);
        flyoutDirty_ = true;
        return;
    }
    const int newHov = ComputeHoveredControlId(mx, my);
    if (newHov != hoveredControlId_) {
        hoveredControlId_ = newHov;
        flyoutDirty_ = true;
    }
}

void TrayUI::OnFlyoutMouseUp() noexcept {
    if (activeSlider_ != SliderId::None) {
        ReleaseCapture();
        activeSlider_ = SliderId::None;
        flyoutDirty_ = true;
    }
}

void TrayUI::OnFlyoutMouseWheel(short wheelDelta) noexcept {
    if (!dropdownOpen_ || !host_) return;
    uint32_t winCount = 0;
    host_->GetTargetWindows(&winCount);
    const int maxScroll = std::max(0, static_cast<int>(winCount) - kDropdownMaxVisibleRows);
    const int prev = dropdownScrollOffset_;
    if (wheelDelta > 0) dropdownScrollOffset_ = std::max(0, dropdownScrollOffset_ - 1);
    else if (wheelDelta < 0) dropdownScrollOffset_ = std::min(maxScroll, dropdownScrollOffset_ + 1);
    if (dropdownScrollOffset_ != prev) flyoutDirty_ = true;
}

LRESULT CALLBACK TrayUI::StaticTrayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    TrayUI* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<TrayUI*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->trayHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TrayUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleTrayMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK TrayUI::StaticFlyoutWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    TrayUI* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<TrayUI*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->flyoutHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TrayUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleFlyoutMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayUI::HandleTrayMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        InstallTrayIcon();
        return 0;
    }

    switch (msg) {
        case kWmTrayCallback: {
            const UINT eventMsg = LOWORD(lParam);
            if (eventMsg == WM_LBUTTONUP) ToggleFlyout();
            else if (eventMsg == WM_RBUTTONUP || eventMsg == WM_CONTEXTMENU) ShowContextMenu();
            return 0;
        }
        case WM_HOTKEY: {
            if (!host_) return 0;
            if (wParam == kHotkeyPauseResume) {
                AppSettings s = host_->GetAppSettings();
                s.manualPaused = !s.manualPaused;
                host_->OnSettingsChanged(s, false);
            } else if (wParam == kHotkeyMeltSnow) {
                host_->OnMeltSnowRequested();
            } else if (wParam == kHotkeyNextPreset) {
                host_->OnNextPresetRequested();
            } else if (wParam == kHotkeyToggleDesktopOnly) {
                AppSettings s = host_->GetAppSettings();
                s.targetMode = (s.targetMode == TargetMode::DesktopOnly) ? TargetMode::DesktopWide : TargetMode::DesktopOnly;
                host_->OnSettingsChanged(s, true);
            }
            return 0;
        }
        case WM_INPUT: {
            if (rawTypingRegistered_ && host_) {
                RAWINPUT raw{};
                UINT size = sizeof(raw);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1)) {
                    if (raw.header.dwType == RIM_TYPEKEYBOARD && (raw.data.keyboard.Flags & RI_KEY_BREAK) == 0) {
                        host_->OnTypingKeyActivity();
                    }
                }
            }
            if (GET_RAWINPUT_CODE_WPARAM(wParam) == RIM_INPUT) {
                return DefWindowProcW(trayHwnd_, msg, wParam, lParam);
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!host_) return 0;
            AppSettings s = host_->GetAppSettings();
            switch (LOWORD(wParam)) {
                case kCmdPauseResume:      s.manualPaused = !s.manualPaused; host_->OnSettingsChanged(s, false); break;
                case kCmdModeDesktop:      s.targetMode = TargetMode::DesktopWide;  host_->OnSettingsChanged(s, true); break;
                case kCmdModeDesktopOnly:  s.targetMode = TargetMode::DesktopOnly;  host_->OnSettingsChanged(s, true); break;
                case kCmdModeTarget:       s.targetMode = TargetMode::SingleWindow; host_->OnSettingsChanged(s, true); activeTab_ = FlyoutTab::System; ShowFlyout(); break;
                case kCmdPresetGentleSnow: ApplyPresetToSettings(PresetId::GentleSnow, s);   host_->OnSettingsChanged(s, true); break;
                case kCmdPresetHeavySnow:  ApplyPresetToSettings(PresetId::HeavySnow, s);    host_->OnSettingsChanged(s, true); break;
                case kCmdPresetBlizzard:   ApplyPresetToSettings(PresetId::Blizzard, s);     host_->OnSettingsChanged(s, true); break;
                case kCmdPresetLightRain:  ApplyPresetToSettings(PresetId::LightRain, s);    host_->OnSettingsChanged(s, true); break;
                case kCmdPresetHeavyStorm: ApplyPresetToSettings(PresetId::HeavyStorm, s);   host_->OnSettingsChanged(s, true); break;
                case kCmdPresetLeaves:     ApplyPresetToSettings(PresetId::AutumnLeaves, s); host_->OnSettingsChanged(s, true); break;
                case kCmdPresetSakura:     ApplyPresetToSettings(PresetId::Sakura, s);       host_->OnSettingsChanged(s, true); break;
                case kCmdPresetEmbers:     ApplyPresetToSettings(PresetId::NightEmbers, s);  host_->OnSettingsChanged(s, true); break;
                case kCmdPresetStarfall:   ApplyPresetToSettings(PresetId::Starfall, s);     host_->OnSettingsChanged(s, true); break;
                case kCmdPresetAurora:     ApplyPresetToSettings(PresetId::Aurora, s);       host_->OnSettingsChanged(s, true); break;
                case kCmdPresetFireflies:  ApplyPresetToSettings(PresetId::Fireflies, s);    host_->OnSettingsChanged(s, true); break;
                case kCmdPresetDandelion:  ApplyPresetToSettings(PresetId::Dandelion, s);    host_->OnSettingsChanged(s, true); break;
                case kCmdPresetBokeh:      ApplyPresetToSettings(PresetId::LoFiBokeh, s);    host_->OnSettingsChanged(s, true); break;
                case kCmdMeltSnow:         host_->OnMeltSnowRequested(); break;
                case kCmdToggleFullscreen:   s.autoPauseFullscreen = !s.autoPauseFullscreen; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleBatterySaver: s.batterySaver = !s.batterySaver; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleCursorWind:   s.cursorWind = !s.cursorWind; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleRimeFrost:    s.rimeFrost = !s.rimeFrost; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleIcicles:      s.icicles = !s.icicles; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleLightning:    s.stormLightning = !s.stormLightning; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleAudioSync:    s.audioReactive = !s.audioReactive; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleAmbientSound: s.ambientSound = !s.ambientSound; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleDesktopWidget: s.desktopWidget = !s.desktopWidget; host_->OnSettingsChanged(s, true); break;
                case kCmdZenFullscreen:      host_->SetZenFullscreen(!host_->GetPomodoroState().zenFullscreen); break;
                case kCmdToggleLiveWeather:  s.liveWeather = !s.liveWeather; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleHideCapture:  s.hideInCapture = !s.hideInCapture; host_->OnSettingsChanged(s, true); break;
                case kCmdVizOff:           s.audioVizPos = AudioVizPosition::Off; host_->OnSettingsChanged(s, true); break;
                case kCmdVizTopLeft:       s.audioVizPos = AudioVizPosition::TopLeft;     s.audioReactive = true; host_->OnSettingsChanged(s, true); break;
                case kCmdVizTopRight:      s.audioVizPos = AudioVizPosition::TopRight;    s.audioReactive = true; host_->OnSettingsChanged(s, true); break;
                case kCmdVizBottomLeft:    s.audioVizPos = AudioVizPosition::BottomLeft;  s.audioReactive = true; host_->OnSettingsChanged(s, true); break;
                case kCmdVizBottomRight:   s.audioVizPos = AudioVizPosition::BottomRight; s.audioReactive = true; host_->OnSettingsChanged(s, true); break;
                case kCmdVizStyleBars:     s.audioVizStyle = AudioVizStyle::Bars; host_->OnSettingsChanged(s, true); break;
                case kCmdVizStyleWave:     s.audioVizStyle = AudioVizStyle::Wave; host_->OnSettingsChanged(s, true); break;
                case kCmdVizStyleEdgeGlow:
                    s.audioVizStyle = AudioVizStyle::EdgeGlow;
                    s.audioReactive = true;
                    if (s.audioVizPos == AudioVizPosition::Off) s.audioVizPos = AudioVizPosition::BottomRight;
                    host_->OnSettingsChanged(s, true);
                    break;
                case kCmdDioramaOff:       s.dioramaScene = DioramaScene::Off;          host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaAuto:      s.dioramaScene = DioramaScene::Auto;         host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaCampfire:  s.dioramaScene = DioramaScene::Campfire;     host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaCabin:     s.dioramaScene = DioramaScene::WinterCabin;  host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaLamp:      s.dioramaScene = DioramaScene::RainyLamp;    host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaSakura:    s.dioramaScene = DioramaScene::SakuraShrine; host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaStargazer:  s.dioramaScene = DioramaScene::Stargazer;    host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaRamen:      s.dioramaScene = DioramaScene::RamenStall;   host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaCoffee:     s.dioramaScene = DioramaScene::CoffeeWindow; host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaLighthouse: s.dioramaScene = DioramaScene::Lighthouse;   host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaPosLeft:   s.dioramaPos = DioramaPosition::BottomLeft;   s.dioramaOffsetX = 0.0f; if (s.dioramaScene == DioramaScene::Off) s.dioramaScene = DioramaScene::Auto; host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaPosCenter: s.dioramaPos = DioramaPosition::BottomCenter; s.dioramaOffsetX = 0.0f; if (s.dioramaScene == DioramaScene::Off) s.dioramaScene = DioramaScene::Auto; host_->OnSettingsChanged(s, true); break;
                case kCmdDioramaPosRight:  s.dioramaPos = DioramaPosition::BottomRight;  s.dioramaOffsetX = 0.0f; if (s.dioramaScene == DioramaScene::Off) s.dioramaScene = DioramaScene::Auto; host_->OnSettingsChanged(s, true); break;
                case kCmdToggleStartWindows: {
                    const bool nowEnabled = !ConfigManager::IsStartWithWindowsEnabled();
                    if (ConfigManager::SetStartWithWindows(nowEnabled)) startWithWindowsCached_ = nowEnabled;
                    break;
                }
                case kCmdOpenSettings: ShowFlyout(); break;
                case kCmdExit:         host_->OnExitRequested(); break;
                default: break;
            }
            return 0;
        }
        case WM_CLOSE:
            if (host_) host_->OnExitRequested();
            return 0;
        case WM_ENDSESSION:
            if (wParam != FALSE && host_) host_->OnExitRequested();
            return 0;
        default: break;
    }
    return DefWindowProcW(trayHwnd_, msg, wParam, lParam);
}

LRESULT TrayUI::HandleFlyoutMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(flyoutHwnd_, &ps);
            RenderFlyout();
            EndPaint(flyoutHwnd_, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!trackingMouseLeave_) {
                TRACKMOUSEEVENT tme{sizeof(TRACKMOUSEEVENT), TME_LEAVE, flyoutHwnd_, 0};
                if (TrackMouseEvent(&tme)) trackingMouseLeave_ = true;
            }
            const D2D1_POINT_2F pt = ClientPxToDip(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            OnFlyoutMouseMove(pt.x, pt.y);
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingMouseLeave_ = false;
            hoverDip_ = {-100.0f, -100.0f};
            if (hoveredControlId_ != -1) {
                hoveredControlId_ = -1;
                flyoutDirty_ = true;
            }
            return 0;
        case WM_LBUTTONDOWN: {
            const D2D1_POINT_2F pt = ClientPxToDip(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            OnFlyoutMouseDown(pt.x, pt.y);
            flyoutDirty_ = true;
            return 0;
        }
        case WM_LBUTTONUP:
            OnFlyoutMouseUp();
            return 0;
        case WM_RBUTTONDOWN: {
            const D2D1_POINT_2F pt = ClientPxToDip(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            // Right-clicking Touch SFX pill quick-toggles master interactive SFX mute/unmute
            if (host_ && !dropdownOpen_ && activeTab_ == FlyoutTab::Effects && PtInRectDip(pt.x, pt.y, kRectAmbientSfxBtn)) {
                AppSettings s = host_->GetAppSettings();
                s.interactiveSfx = !s.interactiveSfx;
                host_->OnSettingsChanged(s, true);
                flyoutDirty_ = true;
                return 0;
            }
            // Right-clicking the City chip cycles quick preset cities (Auto IP / Istanbul / Ankara / Izmir / London / Tokyo / New York)
            if (host_ && !dropdownOpen_ && activeTab_ == FlyoutTab::System && PtInRectDip(pt.x, pt.y, kRectCityChip)) {
                editingCity_ = false;
                AppSettings s = host_->GetAppSettings();
                size_t nextIdx = 1;
                for (size_t c = 0; c < std::size(kQuickCities); ++c) {
                    if (_wcsicmp(s.weatherCity, kQuickCities[c]) == 0) {
                        nextIdx = (c + 1u) % std::size(kQuickCities);
                        break;
                    }
                }
                wcsncpy_s(s.weatherCity, kQuickCities[nextIdx], _TRUNCATE);
                s.liveWeather = true;
                host_->OnSettingsChanged(s, true);
                return 0;
            }
            break;
        }
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                if (hoveredControlId_ == 339 && activeTab_ == FlyoutTab::System) {
                    SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
                } else {
                    SetCursor(LoadCursorW(nullptr, (hoveredControlId_ >= 0 || activeSlider_ != SliderId::None) ? IDC_HAND : IDC_ARROW));
                }
                return TRUE;
            }
            break;
        case WM_SIZE:
            if (renderTarget_ && LOWORD(lParam) > 0 && HIWORD(lParam) > 0) {
                renderTarget_->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
            }
            return 0;
        case WM_EXITSIZEMOVE: {
            RECT wr{};
            if (GetWindowRect(flyoutHwnd_, &wr)) {
                flyoutRestX_ = wr.left;
                flyoutRestY_ = wr.top;
            }
            if (host_) {
                host_->OnFlyoutBoundsChanged();
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            activeSlider_ = SliderId::None;
            return 0;
        case WM_MOUSEWHEEL:
            OnFlyoutMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;
        case WM_CHAR:
            if (editingCity_) {
                const wchar_t ch = static_cast<wchar_t>(wParam);
                if (ch == L'\r' || ch == L'\n') {
                    CommitCityEdit(true, true);
                } else if (ch == 0x1B) {
                    CommitCityEdit(false);
                } else if (ch == L'\b') {
                    const size_t len = std::wcslen(cityEditBuf_);
                    if (len > 0) cityEditBuf_[len - 1] = L'\0';
                } else if (ch == 0x7F) {
                    // Ctrl+Backspace: delete last word
                    size_t len = std::wcslen(cityEditBuf_);
                    while (len > 0 && cityEditBuf_[len - 1] == L' ') --len;
                    while (len > 0 && cityEditBuf_[len - 1] != L' ') --len;
                    cityEditBuf_[len] = L'\0';
                } else if (ch == 0x16) {
                    // Ctrl+V: paste clipboard text safely
                    if (OpenClipboard(flyoutHwnd_)) {
                        HANDLE hData = GetClipboardData(CF_UNICODETEXT);
                        if (hData) {
                            const size_t maxChars = GlobalSize(hData) / sizeof(wchar_t);
                            if (const auto* txt = static_cast<const wchar_t*>(GlobalLock(hData))) {
                                size_t len = std::wcslen(cityEditBuf_);
                                for (size_t i = 0; i < maxChars && txt[i] != L'\0' && len + 1 < std::size(cityEditBuf_); ++i) {
                                    if (txt[i] >= 0x20 && txt[i] != 0x7F) {
                                        cityEditBuf_[len++] = txt[i];
                                    }
                                }
                                cityEditBuf_[len] = L'\0';
                                GlobalUnlock(hData);
                            }
                        }
                        CloseClipboard();
                    }
                } else if (ch >= 0x20 && ch != 0x7F) {
                    const size_t len = std::wcslen(cityEditBuf_);
                    if (len + 1 < std::size(cityEditBuf_)) {
                        cityEditBuf_[len] = ch;
                        cityEditBuf_[len + 1] = L'\0';
                    }
                }
                flyoutDirty_ = true;
                return 0;
            }
            break;
        case WM_KEYDOWN:
            if (editingCity_) {
                if (wParam == VK_ESCAPE) {
                    CommitCityEdit(false);
                    return 0;
                }
                if (wParam == VK_RETURN) {
                    CommitCityEdit(true, true);
                    return 0;
                }
                break;
            }
            if (wParam == VK_ESCAPE) {
                if (sfxPopoverOpen_) { sfxPopoverOpen_ = false; flyoutDirty_ = true; }
                else if (dropdownOpen_) { dropdownOpen_ = false; flyoutDirty_ = true; }
                else HideFlyout();
                return 0;
            }
            if (wParam == VK_LEFT) {
                SwitchTab((static_cast<int>(activeTab_) + 4) % 5);
                return 0;
            }
            if (wParam == VK_RIGHT) {
                SwitchTab((static_cast<int>(activeTab_) + 1) % 5);
                return 0;
            }
            if (wParam == VK_TAB && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                const bool back = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                SwitchTab((static_cast<int>(activeTab_) + (back ? 4 : 1)) % 5);
                return 0;
            }
            break;
        case WM_SETTINGCHANGE:
            cachedSysLightTheme_ = QuerySystemLightTheme();
            if (host_) {
                UpdateDwmThemeMode(ResolveThemeMode(host_->GetAppSettings().uiTheme, cachedSysLightTheme_));
                RequestFlyoutRedraw();
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                CommitCityEdit(true);
                if (!pinned_ && flyoutVisible_) {
                    lastAutoHideTickMs_ = GetTickCount64();
                    HideFlyout();
                    return 0;
                }
            }
            break;
        case WM_DPICHANGED: {
            const UINT newDpi = HIWORD(wParam);
            const float rawDpiScale = (newDpi > 0) ? (static_cast<float>(newDpi) / 96.0f) : 1.0f;
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            const HMONITOR mon = suggested
                                     ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                                     : MonitorFromWindow(flyoutHwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(mon, &mi)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
            const float workW = static_cast<float>(std::max<LONG>(340, mi.rcWork.right - mi.rcWork.left));
            const float workH = static_cast<float>(std::max<LONG>(500, mi.rcWork.bottom - mi.rcWork.top));
            dpiScale_ = std::clamp(std::min({rawDpiScale, (workW - 24.0f) / kFlyoutWidthDip, (workH - 24.0f) / kFlyoutHeightDip}), 0.65f, 3.0f);
            const int winW = static_cast<int>(std::lround(kFlyoutWidthDip * dpiScale_));
            const int winH = static_cast<int>(std::lround(kFlyoutHeightDip * dpiScale_));
            const int margin = static_cast<int>(std::lround(12.0f * dpiScale_));
            int x = suggested ? suggested->left : (mi.rcWork.right - winW - margin);
            int y = suggested ? suggested->top : (mi.rcWork.bottom - winH - margin);
            flyoutRestX_ = std::clamp<int>(x, mi.rcWork.left + margin, std::max<int>(mi.rcWork.left + margin, mi.rcWork.right - winW - margin));
            flyoutRestY_ = std::clamp<int>(y, mi.rcWork.top + margin, std::max<int>(mi.rcWork.top + margin, mi.rcWork.bottom - winH - margin));
            SetWindowPos(flyoutHwnd_, HWND_TOPMOST, flyoutRestX_, flyoutRestY_, winW, winH, SWP_NOACTIVATE);
            ReleaseFlyoutRenderResources();
            if (host_) {
                host_->OnFlyoutBoundsChanged();
            }
            InvalidateRect(flyoutHwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_CLOSE:
            HideFlyout();
            return 0;
        default: break;
    }
    return DefWindowProcW(flyoutHwnd_, msg, wParam, lParam);
}

}  // namespace rime
