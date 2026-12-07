#include "tray_ui.h"
#include "config.h"
#include "resource.h"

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
constexpr UINT_PTR kFlyoutRefreshTimerId = 1;

constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpRound = 2;

// Context menu command IDs
constexpr UINT_PTR kCmdPauseResume        = 2001;
constexpr UINT_PTR kCmdModeDesktop        = 2010;
constexpr UINT_PTR kCmdModeTarget         = 2011;
constexpr UINT_PTR kCmdPresetGentleSnow   = 2020;
constexpr UINT_PTR kCmdPresetHeavySnow    = 2021;
constexpr UINT_PTR kCmdPresetBlizzard     = 2022;
constexpr UINT_PTR kCmdPresetLightRain    = 2023;
constexpr UINT_PTR kCmdPresetHeavyStorm   = 2024;
constexpr UINT_PTR kCmdPresetLeaves       = 2025;
constexpr UINT_PTR kCmdPresetSakura       = 2026;
constexpr UINT_PTR kCmdPresetEmbers       = 2027;
constexpr UINT_PTR kCmdMeltSnow           = 2030;
constexpr UINT_PTR kCmdToggleFullscreen   = 2040;
constexpr UINT_PTR kCmdToggleCursorWind   = 2041;
constexpr UINT_PTR kCmdToggleHideCapture  = 2042;
constexpr UINT_PTR kCmdToggleRimeFrost    = 2043;
constexpr UINT_PTR kCmdToggleLightning    = 2044;
constexpr UINT_PTR kCmdToggleAudioSync    = 2045;
constexpr UINT_PTR kCmdToggleLiveWeather  = 2046;
constexpr UINT_PTR kCmdToggleBatterySaver = 2047;
constexpr UINT_PTR kCmdToggleStartWindows = 2048;
constexpr UINT_PTR kCmdOpenSettings       = 2050;
constexpr UINT_PTR kCmdVizOff             = 2060;
constexpr UINT_PTR kCmdVizTopLeft         = 2061;
constexpr UINT_PTR kCmdVizTopRight        = 2062;
constexpr UINT_PTR kCmdVizBottomLeft      = 2063;
constexpr UINT_PTR kCmdVizBottomRight     = 2064;
constexpr UINT_PTR kCmdVizStyleBars       = 2065;
constexpr UINT_PTR kCmdVizStyleWave       = 2066;
constexpr UINT_PTR kCmdExit               = 2099;

// Dark Slate + Ice-Blue UI Palette
D2D1_COLOR_F HexColor(uint32_t rgb, float alpha = 1.0f) noexcept {
    const float r = static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgb & 0xFFu) / 255.0f;
    return D2D1::ColorF(r, g, b, alpha);
}

constexpr uint32_t kColBgBase       = 0x14181Fu;
constexpr uint32_t kColBgFooter     = 0x0F1319u;
constexpr uint32_t kColSurface      = 0x1D2430u;
constexpr uint32_t kColSurfaceHover = 0x263040u;
constexpr uint32_t kColDropdownBg   = 0x181F2Au;
constexpr uint32_t kColBorder       = 0x2B3547u;
constexpr uint32_t kColTrackBg      = 0x2B3547u;
constexpr uint32_t kColAccent       = 0x7DD3FCu;
constexpr uint32_t kColTextPrimary  = 0xF1F5F9u;
constexpr uint32_t kColTextMuted    = 0x94A3B8u;
constexpr uint32_t kColWarning      = 0xFCD34Du;

bool PtInRectDip(float x, float y, const D2D1_RECT_F& r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

// Layout geometry constants (in DIPs)
constexpr float kSliderTrackLeft = 124.0f;
constexpr float kSliderTrackRight = 282.0f;
constexpr float kSliderFirstRowTop = 214.0f;
constexpr float kSliderRowStep = 26.0f;

constexpr int kDropdownMaxVisibleRows = 6;
constexpr float kDropdownRowHeight = 28.0f;
}  // namespace

TrayUI::~TrayUI() noexcept {
    Shutdown();
}

HICON TrayUI::CreateCrispWeatherTrayIcon() noexcept {
    const int size = std::clamp(GetSystemMetrics(SM_CXSMICON) * 2, 32, 64);

    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;  // Top-down 32-bit ARGB DIB
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* rawBits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hbmColor = CreateDIBSection(
        screenDc,
        reinterpret_cast<const BITMAPINFO*>(&bi),
        DIB_RGB_COLORS,
        &rawBits,
        nullptr,
        0);
    ReleaseDC(nullptr, screenDc);

    if (!hbmColor || !rawBits) {
        if (hbmColor) {
            DeleteObject(hbmColor);
        }
        return nullptr;
    }

    auto* pixels = static_cast<uint32_t*>(rawBits);
    const float center = (static_cast<float>(size) - 1.0f) * 0.5f;
    const float scale = static_cast<float>(size) / 32.0f;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = (static_cast<float>(x) - center) / scale;
            const float dy = (static_cast<float>(y) - center) / scale;
            const float r = std::sqrt(dx * dx + dy * dy);

            // Crisp circular dark slate badge (#172130) with ice-blue border (#7DD3FC)
            float alpha = std::clamp(15.2f - r, 0.0f, 1.0f);
            float outR = 23.0f;
            float outG = 33.0f;
            float outB = 48.0f;

            // 6-branch geometric snowflake crystal
            if (r <= 11.8f) {
                const float angle = std::atan2(dy, dx);
                constexpr float kSector = 3.14159265f / 3.0f;
                float a = std::fmod(std::abs(angle), kSector);
                if (a > kSector * 0.5f) {
                    a = kSector - a;
                }

                const float u = r * std::cos(a);
                const float v = r * std::sin(a);

                float crystal = (u <= 10.8f) ? std::clamp(1.38f - v, 0.0f, 1.0f) : 0.0f;
                for (float branchPos : {4.8f, 7.9f}) {
                    const float bu = u - branchPos;
                    if (bu > -0.9f && bu < 3.9f && r <= 10.7f) {
                        const float distBranch = std::abs(v - bu * 0.85f);
                        crystal = std::max(crystal, std::clamp(1.22f - distBranch, 0.0f, 1.0f));
                    }
                }
                crystal = std::max(crystal, std::clamp(2.4f - r, 0.0f, 1.0f));

                if (crystal > 0.0f) {
                    outR += (240.0f - outR) * crystal;
                    outG += (249.0f - outG) * crystal;
                    outB += (255.0f - outB) * crystal;
                    alpha = std::max(alpha, crystal);
                }
            }

            // Ice-blue (#7DD3FC) subtle rim highlight
            const float rim = std::clamp(1.15f - std::abs(r - 13.8f), 0.0f, 1.0f) * 0.72f;
            outR = std::min(255.0f, outR + (125.0f - outR) * rim);
            outG = std::min(255.0f, outG + (211.0f - outG) * rim);
            outB = std::min(255.0f, outB + (252.0f - outB) * rim);

            // Straight alpha for Win32 ICONINFO 32-bpp ARGB
            const uint32_t a8 = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
            const uint32_t r8 = static_cast<uint32_t>(outR + 0.5f);
            const uint32_t g8 = static_cast<uint32_t>(outG + 0.5f);
            const uint32_t b8 = static_cast<uint32_t>(outB + 0.5f);

            pixels[y * size + x] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
        }
    }

    HBITMAP hbmMask = CreateBitmap(size, size, 1, 1, nullptr);
    if (!hbmMask) {
        DeleteObject(hbmColor);
        return nullptr;
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hbmMask;
    ii.hbmColor = hbmColor;
    HICON hIcon = CreateIconIndirect(&ii);

    // Release temporary GDI bitmaps immediately so zero GDI bitmap objects remain allocated.
    DeleteObject(hbmMask);
    DeleteObject(hbmColor);
    return hIcon;
}

bool TrayUI::Initialize(
    HINSTANCE hInstance,
    ID2D1Factory1* sharedD2DFactory,
    ITrayUIHost* host) noexcept {
    hInstance_ = hInstance;
    d2dFactory_ = sharedD2DFactory;
    host_ = host;

    wcsncpy_s(selectedWindowLabel_, L"Select target window...", _TRUNCATE);
    startWithWindowsCached_ = ConfigManager::IsStartWithWindowsEnabled();

    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory_.ReleaseAndGetAddressOf())))) {
        return false;
    }

    auto makeFormat = [&](float sizePt, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align, ComPtr<IDWriteTextFormat>& out) {
        if (FAILED(dwriteFactory_->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                weight,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                sizePt,
                L"en-us",
                out.ReleaseAndGetAddressOf()))) {
            return false;
        }
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        DWRITE_TRIMMING trim{};
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(out.Get(), ellipsis.ReleaseAndGetAddressOf()))) {
            out->SetTrimming(&trim, ellipsis.Get());
        }
        return true;
    };

    if (!makeFormat(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtTitle_) ||
        !makeFormat(11.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, fmtBody_) ||
        !makeFormat(11.2f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, fmtCenter_) ||
        !makeFormat(11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING, fmtRight_) ||
        !makeFormat(10.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, fmtSmall_)) {
        return false;
    }

    if (!CreateTrayWindow() || !CreateFlyoutWindow()) {
        Shutdown();
        return false;
    }

    InstallTrayIcon();
    return true;
}

void TrayUI::Shutdown() noexcept {
    HideFlyout();
    RemoveTrayIcon();

    if (trayIcon_) {
        DestroyIcon(trayIcon_);
        trayIcon_ = nullptr;
    }
    if (appLargeIcon_) {
        DestroyIcon(appLargeIcon_);
        appLargeIcon_ = nullptr;
    }

    ReleaseFlyoutRenderResources();
    fmtSmall_.Reset();
    fmtRight_.Reset();
    fmtCenter_.Reset();
    fmtBody_.Reset();
    fmtTitle_.Reset();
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
}

bool TrayUI::CreateTrayWindow() noexcept {
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    if (!appLargeIcon_) {
        appLargeIcon_ = static_cast<HICON>(LoadImageW(
            hInstance_,
            MAKEINTRESOURCEW(IDI_RIME_APP),
            IMAGE_ICON,
            GetSystemMetrics(SM_CXICON),
            GetSystemMetrics(SM_CYICON),
            LR_DEFAULTCOLOR));
    }
    if (!trayIcon_) {
        trayIcon_ = static_cast<HICON>(LoadImageW(
            hInstance_,
            MAKEINTRESOURCEW(IDI_RIME_APP),
            IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON),
            GetSystemMetrics(SM_CYSMICON),
            LR_DEFAULTCOLOR));
        if (!trayIcon_) {
            trayIcon_ = CreateCrispWeatherTrayIcon();
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &TrayUI::StaticTrayWndProc;
    wc.hInstance = hInstance_;
    wc.hIcon = appLargeIcon_;
    wc.hIconSm = trayIcon_;
    wc.lpszClassName = kTrayHostClass;

    trayClassAtom_ = RegisterClassExW(&wc);
    if (trayClassAtom_ == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    trayHwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kTrayHostClass,
        L"Rime Tray Host",
        WS_POPUP,
        0,
        0,
        0,
        0,
        nullptr,
        nullptr,
        hInstance_,
        this);

    return trayHwnd_ != nullptr;
}

bool TrayUI::CreateFlyoutWindow() noexcept {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &TrayUI::StaticFlyoutWndProc;
    wc.hInstance = hInstance_;
    wc.hIcon = appLargeIcon_;
    wc.hIconSm = trayIcon_;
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
        L"Rime Settings",
        WS_POPUP,
        0,
        0,
        static_cast<int>(kFlyoutWidthDip),
        static_cast<int>(kFlyoutHeightDip),
        nullptr,
        nullptr,
        hInstance_,
        this);

    if (!flyoutHwnd_) {
        return false;
    }

    const BOOL darkMode = TRUE;
    DwmSetWindowAttribute(flyoutHwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
    const DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(flyoutHwnd_, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));
    return true;
}

bool TrayUI::InstallTrayIcon() noexcept {
    if (!trayIcon_) {
        trayIcon_ = static_cast<HICON>(LoadImageW(
            hInstance_,
            MAKEINTRESOURCEW(IDI_RIME_APP),
            IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON),
            GetSystemMetrics(SM_CYSMICON),
            LR_DEFAULTCOLOR));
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
    wcsncpy_s(nid_.szTip, L"Rime - Desktop Weather Overlay", _TRUNCATE);

    trayInstalled_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);
    return trayInstalled_;
}

void TrayUI::RemoveTrayIcon() noexcept {
    if (trayInstalled_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayInstalled_ = false;
    }
}

void TrayUI::ShowContextMenu() noexcept {
    if (!host_) {
        return;
    }

    const AppSettings& s = host_->GetAppSettings();
    startWithWindowsCached_ = ConfigManager::IsStartWithWindowsEnabled();

    HMENU rootMenu = CreatePopupMenu();
    if (!rootMenu) {
        return;
    }

    HMENU modeMenu = CreatePopupMenu();
    HMENU presetsMenu = CreatePopupMenu();
    HMENU vizMenu = CreatePopupMenu();

    if (vizMenu) {
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::Off         ? MF_CHECKED : 0), kCmdVizOff,         L"Off");
        AppendMenuW(vizMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::TopLeft     ? MF_CHECKED : 0), kCmdVizTopLeft,     L"Top Left");
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::TopRight    ? MF_CHECKED : 0), kCmdVizTopRight,    L"Top Right");
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::BottomLeft  ? MF_CHECKED : 0), kCmdVizBottomLeft,  L"Bottom Left");
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizPos == AudioVizPosition::BottomRight ? MF_CHECKED : 0), kCmdVizBottomRight, L"Bottom Right");
        AppendMenuW(vizMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizStyle == AudioVizStyle::Bars ? MF_CHECKED : 0), kCmdVizStyleBars, L"Style: Equalizer Bars");
        AppendMenuW(vizMenu, MF_STRING | (s.audioVizStyle == AudioVizStyle::Wave ? MF_CHECKED : 0), kCmdVizStyleWave, L"Style: Mirrored Wave");
    }

    if (modeMenu) {
        AppendMenuW(
            modeMenu,
            MF_STRING | (s.targetMode == TargetMode::DesktopWide ? MF_CHECKED : MF_UNCHECKED),
            kCmdModeDesktop,
            L"Full Desktop");
        AppendMenuW(
            modeMenu,
            MF_STRING | (s.targetMode == TargetMode::SingleWindow ? MF_CHECKED : MF_UNCHECKED),
            kCmdModeTarget,
            L"Target Window");
    }

    if (presetsMenu) {
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::GentleSnow   ? MF_CHECKED : 0), kCmdPresetGentleSnow, L"Gentle Snow");
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::HeavySnow    ? MF_CHECKED : 0), kCmdPresetHeavySnow,  L"Heavy Snow");
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Blizzard     ? MF_CHECKED : 0), kCmdPresetBlizzard,   L"Blizzard");
        AppendMenuW(presetsMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::LightRain    ? MF_CHECKED : 0), kCmdPresetLightRain,  L"Light Rain");
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::HeavyStorm   ? MF_CHECKED : 0), kCmdPresetHeavyStorm, L"Heavy Storm (Lightning)");
        AppendMenuW(presetsMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::AutumnLeaves ? MF_CHECKED : 0), kCmdPresetLeaves,     L"Autumn Leaves");
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::Sakura       ? MF_CHECKED : 0), kCmdPresetSakura,     L"Sakura (Cherry Blossoms)");
        AppendMenuW(presetsMenu, MF_STRING | (s.preset == PresetId::NightEmbers  ? MF_CHECKED : 0), kCmdPresetEmbers,     L"Night Embers");
    }

    AppendMenuW(rootMenu, MF_STRING | (s.manualPaused ? MF_CHECKED : MF_UNCHECKED), kCmdPauseResume, L"Pause / Resume");
    if (modeMenu) {
        AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(modeMenu), L"Mode");
    }
    if (presetsMenu) {
        AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(presetsMenu), L"Presets");
    }
    AppendMenuW(rootMenu, MF_STRING, kCmdMeltSnow, L"Clear / Melt Snow");
    AppendMenuW(rootMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rootMenu, MF_STRING | (s.autoPauseFullscreen ? MF_CHECKED : 0), kCmdToggleFullscreen,   L"Auto-Pause in Fullscreen");
    AppendMenuW(rootMenu, MF_STRING | (s.batterySaver        ? MF_CHECKED : 0), kCmdToggleBatterySaver, L"Battery Saver (30 FPS on DC)");
    AppendMenuW(rootMenu, MF_STRING | (s.cursorWind          ? MF_CHECKED : 0), kCmdToggleCursorWind,   L"Cursor Wind & Plow");
    AppendMenuW(rootMenu, MF_STRING | (s.rimeFrost           ? MF_CHECKED : 0), kCmdToggleRimeFrost,    L"Rime Frost (Corner Ice)");
    AppendMenuW(rootMenu, MF_STRING | (s.stormLightning      ? MF_CHECKED : 0), kCmdToggleLightning,    L"Thunderstorm Lightning");
    AppendMenuW(rootMenu, MF_STRING | (s.audioReactive       ? MF_CHECKED : 0), kCmdToggleAudioSync,    L"Audio-Reactive Sync");
    if (vizMenu) {
        AppendMenuW(rootMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(vizMenu), L"Audio Visualizer (Hz)");
    }
    AppendMenuW(rootMenu, MF_STRING | (s.liveWeather         ? MF_CHECKED : 0), kCmdToggleLiveWeather,  L"Live Weather Sync");
    AppendMenuW(rootMenu, MF_STRING | (s.hideInCapture       ? MF_CHECKED : 0), kCmdToggleHideCapture,  L"Hide in Screen Share / Capture");
    AppendMenuW(rootMenu, MF_STRING | (startWithWindowsCached_ ? MF_CHECKED : 0), kCmdToggleStartWindows, L"Start with Windows");
    AppendMenuW(rootMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rootMenu, MF_STRING, kCmdOpenSettings, L"Settings...");
    AppendMenuW(rootMenu, MF_STRING, kCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);

    SetForegroundWindow(trayHwnd_);
    TrackPopupMenu(
        rootMenu,
        TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
        pt.x,
        pt.y,
        0,
        trayHwnd_,
        nullptr);
    PostMessageW(trayHwnd_, WM_NULL, 0, 0);

    // Destroying rootMenu automatically destroys attached popup submenus.
    DestroyMenu(rootMenu);
}

void TrayUI::PositionFlyoutNearTray() noexcept {
    if (!flyoutHwnd_) {
        return;
    }

    POINT anchor{};
    if (!GetCursorPos(&anchor)) {
        anchor = {GetSystemMetrics(SM_CXSCREEN) - 40, GetSystemMetrics(SM_CYSCREEN) - 40};
    }

    const HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
        mi.rcMonitor = mi.rcWork;
    }

    // Move briefly to target monitor origin so GetDpiForWindow reflects that monitor's DPI.
    SetWindowPos(
        flyoutHwnd_,
        nullptr,
        mi.rcWork.right - 10,
        mi.rcWork.bottom - 10,
        0,
        0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    const UINT dpi = GetDpiForWindow(flyoutHwnd_);
    const float rawDpiScale = (dpi > 0) ? (static_cast<float>(dpi) / 96.0f) : 1.0f;

    // Fit cleanly inside the target monitor's work area even on 1080p @ 150%+ DPI or 768p laptops.
    const float workW = static_cast<float>(std::max<LONG>(320, mi.rcWork.right - mi.rcWork.left));
    const float workH = static_cast<float>(std::max<LONG>(480, mi.rcWork.bottom - mi.rcWork.top));
    const float maxFitScaleW = (workW - 20.0f) / kFlyoutWidthDip;
    const float maxFitScaleH = (workH - 20.0f) / kFlyoutHeightDip;
    dpiScale_ = std::clamp(std::min({rawDpiScale, maxFitScaleW, maxFitScaleH}), 0.65f, 3.0f);

    const int winW = static_cast<int>(std::lround(kFlyoutWidthDip * dpiScale_));
    const int winH = static_cast<int>(std::lround(kFlyoutHeightDip * dpiScale_));
    const int margin = static_cast<int>(std::lround(10.0f * dpiScale_));

    // Anchor horizontally centered near the tray click, clamped inside monitor work area.
    int x = anchor.x - winW / 2;
    int y = anchor.y - winH - margin;

    // If taskbar is docked at top, place below work area top instead.
    if (mi.rcWork.top > mi.rcMonitor.top + 8 && anchor.y < (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2) {
        y = mi.rcWork.top + margin;
    } else if (y < mi.rcWork.top + margin) {
        y = mi.rcWork.bottom - winH - margin;
    }

    x = std::clamp<int>(x, mi.rcWork.left + margin, std::max<int>(mi.rcWork.left + margin, mi.rcWork.right - winW - margin));
    y = std::clamp<int>(y, mi.rcWork.top + margin, std::max<int>(mi.rcWork.top + margin, mi.rcWork.bottom - winH - margin));

    ReleaseFlyoutRenderResources();
    SetWindowPos(
        flyoutHwnd_,
        HWND_TOPMOST,
        x,
        y,
        winW,
        winH,
        SWP_NOACTIVATE);
}

void TrayUI::ShowFlyout() noexcept {
    if (!flyoutHwnd_ || !host_) {
        return;
    }

    startWithWindowsCached_ = ConfigManager::IsStartWithWindowsEnabled();
    host_->RefreshTargetWindows();

    // Sync displayed target window label if one is currently selected.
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
    activeSlider_ = SliderId::None;

    PositionFlyoutNearTray();
    flyoutVisible_ = true;

    ShowWindow(flyoutHwnd_, SW_SHOW);
    SetForegroundWindow(flyoutHwnd_);
    SetTimer(flyoutHwnd_, kFlyoutRefreshTimerId, 400, nullptr);
    InvalidateRect(flyoutHwnd_, nullptr, FALSE);
}

void TrayUI::HideFlyout() noexcept {
    if (!flyoutHwnd_ || !flyoutVisible_) {
        return;
    }

    if (activeSlider_ != SliderId::None) {
        ReleaseCapture();
        activeSlider_ = SliderId::None;
    }
    dropdownOpen_ = false;
    flyoutVisible_ = false;

    KillTimer(flyoutHwnd_, kFlyoutRefreshTimerId);
    ShowWindow(flyoutHwnd_, SW_HIDE);

    // Release Flyout HwndRenderTarget backbuffers while hidden so background RAM stays minimal!
    ReleaseFlyoutRenderResources();
    if (host_) {
        host_->OnFlyoutClosed();
    }
}

void TrayUI::ToggleFlyout() noexcept {
    if (flyoutVisible_) {
        HideFlyout();
    } else {
        ShowFlyout();
    }
}

void TrayUI::RequestFlyoutRedraw() noexcept {
    if (flyoutVisible_ && flyoutHwnd_) {
        InvalidateRect(flyoutHwnd_, nullptr, FALSE);
    }
}

bool TrayUI::EnsureFlyoutRenderResources() noexcept {
    if (renderTarget_ && brush_) {
        return true;
    }
    if (!d2dFactory_ || !flyoutHwnd_) {
        return false;
    }

    RECT rc{};
    GetClientRect(flyoutHwnd_, &rc);
    const UINT widthPx = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    const UINT heightPx = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
    rtProps.dpiX = 96.0f * dpiScale_;
    rtProps.dpiY = 96.0f * dpiScale_;

    // D2D1_PRESENT_OPTIONS_IMMEDIATELY prevents EndDraw() from blocking the main thread on VSync
    // during Flyout mouse hover / slider dragging, keeping the snow overlay completely stutter-free!
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        flyoutHwnd_,
        D2D1::SizeU(widthPx, heightPx),
        D2D1_PRESENT_OPTIONS_IMMEDIATELY);

    if (FAILED(d2dFactory_->CreateHwndRenderTarget(
            rtProps,
            hwndProps,
            renderTarget_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    renderTarget_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    renderTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    if (FAILED(renderTarget_->CreateSolidColorBrush(
            HexColor(kColTextPrimary),
            brush_.ReleaseAndGetAddressOf()))) {
        renderTarget_.Reset();
        return false;
    }

    return true;
}

void TrayUI::ReleaseFlyoutRenderResources() noexcept {
    brush_.Reset();
    renderTarget_.Reset();
}

D2D1_POINT_2F TrayUI::ClientPxToDip(int pxX, int pxY) const noexcept {
    const float inv = (dpiScale_ > 0.01f) ? (1.0f / dpiScale_) : 1.0f;
    return D2D1::Point2F(static_cast<float>(pxX) * inv, static_cast<float>(pxY) * inv);
}

void TrayUI::RenderFlyout() noexcept {
    if (!host_ || !EnsureFlyoutRenderResources()) {
        return;
    }

    const AppSettings& s = host_->GetAppSettings();
    const EngineStats stats = host_->GetEngineStats();
    const bool autoPausedFs = host_->IsFullscreenAutoPaused();

    renderTarget_->BeginDraw();
    renderTarget_->Clear(HexColor(kColBgBase));

    auto fillRounded = [&](const D2D1_RECT_F& r, float radius, uint32_t hex, float alpha = 1.0f) {
        brush_->SetColor(HexColor(hex, alpha));
        renderTarget_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush_.Get());
    };

    auto strokeRounded = [&](const D2D1_RECT_F& r, float radius, uint32_t hex, float strokeW = 1.0f, float alpha = 1.0f) {
        brush_->SetColor(HexColor(hex, alpha));
        renderTarget_->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush_.Get(), strokeW);
    };

    auto drawText = [&](const wchar_t* text, IDWriteTextFormat* fmt, const D2D1_RECT_F& r, uint32_t hex, float alpha = 1.0f) {
        if (!text || !fmt) return;
        brush_->SetColor(HexColor(hex, alpha));
        renderTarget_->DrawText(text, static_cast<UINT32>(std::wcslen(text)), fmt, r, brush_.Get());
    };

    auto drawChip = [&](const D2D1_RECT_F& r, const wchar_t* label, bool selected, bool accentOutline = false) {
        const bool hovered = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, r);
        if (selected) {
            fillRounded(r, 6.0f, kColAccent, 0.20f);
            strokeRounded(r, 6.0f, kColAccent, 1.25f, 0.90f);
            drawText(label, fmtCenter_.Get(), r, kColAccent);
        } else {
            fillRounded(r, 6.0f, hovered ? kColSurfaceHover : kColSurface);
            strokeRounded(r, 6.0f, accentOutline ? kColAccent : kColBorder, 1.0f, accentOutline ? 0.45f : 0.85f);
            drawText(label, fmtCenter_.Get(), r, hovered ? kColTextPrimary : kColTextMuted);
        }
    };

    // -------------------------------------------------------------------------
    // 1. Header Bar (y = 10..40) with subtle ice-blue top frost accent strip
    // -------------------------------------------------------------------------
    fillRounded(D2D1::RectF(14.0f, 1.5f, kFlyoutWidthDip - 14.0f, 3.0f), 1.0f, kColAccent, 0.45f);

    // Geometric snowflake emblem
    {
        const float cx = 24.0f;
        const float cy = 24.0f;
        brush_->SetColor(HexColor(kColAccent));
        for (int arm = 0; arm < 3; ++arm) {
            const float ang = static_cast<float>(arm) * (3.14159265f / 3.0f);
            const float dx = std::cos(ang) * 7.5f;
            const float dy = std::sin(ang) * 7.5f;
            renderTarget_->DrawLine(D2D1::Point2F(cx - dx, cy - dy), D2D1::Point2F(cx + dx, cy + dy), brush_.Get(), 1.6f);
        }
    }
    drawText(L"Rime", fmtTitle_.Get(), D2D1::RectF(38.0f, 10.0f, 110.0f, 38.0f), kColTextPrimary);
    const wchar_t* engineLabel = L"Snow Engine";
    switch (s.kind) {
        case WeatherKind::Rain:   engineLabel = s.stormLightning ? L"Storm Engine" : L"Rain Engine"; break;
        case WeatherKind::Leaves: engineLabel = L"Autumn Engine"; break;
        case WeatherKind::Sakura: engineLabel = L"Sakura Engine"; break;
        case WeatherKind::Embers: engineLabel = L"Embers Engine"; break;
        case WeatherKind::Snow:
        default:                  engineLabel = L"Snow Engine"; break;
    }
    drawText(
        engineLabel,
        fmtSmall_.Get(),
        D2D1::RectF(86.0f, 12.0f, 192.0f, 38.0f),
        kColAccent,
        0.85f);

    // Pause / Resume header button
    const D2D1_RECT_F pauseBtn = D2D1::RectF(198.0f, 12.0f, 274.0f, 36.0f);
    drawChip(pauseBtn, s.manualPaused ? L"Resume" : L"Pause", s.manualPaused);

    // Pin button
    const D2D1_RECT_F pinBtn = D2D1::RectF(280.0f, 12.0f, 306.0f, 36.0f);
    {
        const bool hov = PtInRectDip(hoverDip_.x, hoverDip_.y, pinBtn);
        fillRounded(pinBtn, 6.0f, pinned_ ? kColAccent : (hov ? kColSurfaceHover : kColSurface), pinned_ ? 0.22f : 1.0f);
        strokeRounded(pinBtn, 6.0f, pinned_ ? kColAccent : kColBorder, 1.0f);
        // Pin glyph
        brush_->SetColor(HexColor(pinned_ ? kColAccent : kColTextMuted));
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(293.0f, 21.0f), 3.2f, 3.2f), brush_.Get());
        renderTarget_->DrawLine(D2D1::Point2F(293.0f, 24.0f), D2D1::Point2F(293.0f, 30.0f), brush_.Get(), 1.5f);
    }

    // Close (X) button
    const D2D1_RECT_F closeBtn = D2D1::RectF(312.0f, 12.0f, 338.0f, 36.0f);
    {
        const bool hov = PtInRectDip(hoverDip_.x, hoverDip_.y, closeBtn);
        fillRounded(closeBtn, 6.0f, hov ? kColSurfaceHover : kColSurface);
        strokeRounded(closeBtn, 6.0f, kColBorder, 1.0f);
        brush_->SetColor(HexColor(hov ? kColTextPrimary : kColTextMuted));
        renderTarget_->DrawLine(D2D1::Point2F(321.0f, 20.0f), D2D1::Point2F(329.0f, 28.0f), brush_.Get(), 1.5f);
        renderTarget_->DrawLine(D2D1::Point2F(329.0f, 20.0f), D2D1::Point2F(321.0f, 28.0f), brush_.Get(), 1.5f);
    }

    // -------------------------------------------------------------------------
    // 2. Mode & Target Window Card (y = 44..116)
    // -------------------------------------------------------------------------
    const D2D1_RECT_F modeCard = D2D1::RectF(14.0f, 44.0f, 338.0f, 116.0f);
    fillRounded(modeCard, 8.0f, kColSurface);
    strokeRounded(modeCard, 8.0f, kColBorder);

    drawChip(D2D1::RectF(22.0f, 51.0f, 173.0f, 75.0f), L"Full Desktop", s.targetMode == TargetMode::DesktopWide);
    drawChip(D2D1::RectF(179.0f, 51.0f, 330.0f, 75.0f), L"Target Window", s.targetMode == TargetMode::SingleWindow);

    const D2D1_RECT_F dropBox = D2D1::RectF(22.0f, 82.0f, 298.0f, 110.0f);
    const D2D1_RECT_F refreshBtn = D2D1::RectF(304.0f, 82.0f, 330.0f, 110.0f);
    {
        const bool dropHov = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, dropBox);
        fillRounded(dropBox, 6.0f, dropHov ? kColSurfaceHover : kColBgBase);
        const bool targetClosed = (s.targetMode == TargetMode::SingleWindow && stats.targetStatus == TargetWindowStatus::Closed);
        strokeRounded(dropBox, 6.0f, dropdownOpen_ ? kColAccent : (targetClosed ? kColWarning : kColBorder));

        const wchar_t* boxText = selectedWindowLabel_;
        uint32_t textCol = (s.targetWindow != nullptr) ? kColTextPrimary : kColTextMuted;
        if (targetClosed) {
            boxText = L"Target window closed";
            textCol = kColWarning;
        } else if (s.targetMode == TargetMode::SingleWindow && stats.targetStatus == TargetWindowStatus::MinimizedOrHidden) {
            boxText = L"Target window minimized";
            textCol = kColWarning;
        } else if (s.targetWindow == nullptr) {
            boxText = L"Select application window...";
        }

        drawText(boxText, fmtBody_.Get(), D2D1::RectF(30.0f, 82.0f, 278.0f, 110.0f), textCol);
        // Chevron arrow
        brush_->SetColor(HexColor(kColTextMuted));
        renderTarget_->DrawLine(D2D1::Point2F(283.0f, 94.0f), D2D1::Point2F(287.0f, 98.0f), brush_.Get(), 1.4f);
        renderTarget_->DrawLine(D2D1::Point2F(287.0f, 98.0f), D2D1::Point2F(291.0f, 94.0f), brush_.Get(), 1.4f);

        // Refresh button (circular arrow glyph)
        const bool refHov = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, refreshBtn);
        fillRounded(refreshBtn, 6.0f, refHov ? kColSurfaceHover : kColBgBase);
        strokeRounded(refreshBtn, 6.0f, kColBorder);
        drawText(L"\x21BB", fmtCenter_.Get(), refreshBtn, refHov ? kColAccent : kColTextPrimary);
    }

    // -------------------------------------------------------------------------
    // 3. Built-in Presets & Melt Action (3x3 balanced grid, y = 120..202)
    // -------------------------------------------------------------------------
    drawChip(D2D1::RectF(14.0f,  120.0f, 118.0f, 144.0f), L"Gentle Snow",   s.preset == PresetId::GentleSnow);
    drawChip(D2D1::RectF(124.0f, 120.0f, 228.0f, 144.0f), L"Heavy Snow",    s.preset == PresetId::HeavySnow);
    drawChip(D2D1::RectF(234.0f, 120.0f, 338.0f, 144.0f), L"Blizzard",      s.preset == PresetId::Blizzard);

    drawChip(D2D1::RectF(14.0f,  149.0f, 118.0f, 173.0f), L"Light Rain",    s.preset == PresetId::LightRain);
    drawChip(D2D1::RectF(124.0f, 149.0f, 228.0f, 173.0f), L"Heavy Storm",   s.preset == PresetId::HeavyStorm);
    drawChip(D2D1::RectF(234.0f, 149.0f, 338.0f, 173.0f), stats.isMelting ? L"Melting..." : L"Melt Snow", false, true);

    drawChip(D2D1::RectF(14.0f,  178.0f, 118.0f, 202.0f), L"Autumn Leaves", s.preset == PresetId::AutumnLeaves);
    drawChip(D2D1::RectF(124.0f, 178.0f, 228.0f, 202.0f), L"Sakura",        s.preset == PresetId::Sakura);
    drawChip(D2D1::RectF(234.0f, 178.0f, 338.0f, 202.0f), L"Night Embers",  s.preset == PresetId::NightEmbers);

    // -------------------------------------------------------------------------
    // 4. Live Sliders Card (9 sliders including Audio Gain, y = 208..452)
    // -------------------------------------------------------------------------
    const D2D1_RECT_F slidersCard = D2D1::RectF(14.0f, 208.0f, 338.0f, 452.0f);
    fillRounded(slidersCard, 8.0f, kColSurface);
    strokeRounded(slidersCard, 8.0f, kColBorder);

    struct SliderSpec {
        SliderId id;
        const wchar_t* label;
        float norm;
        wchar_t valBuf[24];
        bool centerOrigin;
        bool dimmed;
    };

    SliderSpec specs[static_cast<size_t>(SliderId::Count)]{};
    specs[0] = {SliderId::Density,      L"Density",     (static_cast<float>(s.particleCount) - 50.0f) / 1450.0f, L"", false, false};
    swprintf_s(specs[0].valBuf, L"%u", s.particleCount);

    specs[1] = {SliderId::FallSpeed,    L"Fall Speed",  (s.fallSpeed - 0.30f) / 2.20f, L"", false, false};
    swprintf_s(specs[1].valBuf, L"%.2fx", static_cast<double>(s.fallSpeed));

    specs[2] = {SliderId::Wind,         L"Wind",        (s.windDirection + 1.0f) * 0.5f, L"", true, false};
    swprintf_s(specs[2].valBuf, L"%+.2f", static_cast<double>(s.windDirection));

    specs[3] = {SliderId::Gustiness,    L"Gustiness",   s.gustiness, L"", false, false};
    swprintf_s(specs[3].valBuf, L"%d%%", static_cast<int>(std::lround(s.gustiness * 100.0f)));

    specs[4] = {SliderId::ParticleSize, L"Size",        (s.particleSize - 0.50f) / 1.30f, L"", false, false};
    swprintf_s(specs[4].valBuf, L"%.2fx", static_cast<double>(s.particleSize));

    specs[5] = {SliderId::Opacity,      L"Opacity",     (s.particleOpacity - 0.25f) / 0.75f, L"", false, false};
    swprintf_s(specs[5].valBuf, L"%d%%", static_cast<int>(std::lround(s.particleOpacity * 100.0f)));

    const bool snowOnlyDim = (s.kind != WeatherKind::Snow);
    specs[6] = {SliderId::AccumSpeed,   L"Accum. Rate", (s.accumSpeed - 0.20f) / 2.30f, L"", false, snowOnlyDim};
    swprintf_s(specs[6].valBuf, L"%.2fx", static_cast<double>(s.accumSpeed));

    specs[7] = {SliderId::MaxPile,      L"Max Pile",    (s.maxPileScale - 0.40f) / 1.40f, L"", false, snowOnlyDim};
    swprintf_s(specs[7].valBuf, L"%.2fx", static_cast<double>(s.maxPileScale));

    specs[8] = {SliderId::AudioGain,    L"Audio Gain",  (s.audioSensitivity - 0.25f) / 2.25f, L"", false, !s.audioReactive};
    swprintf_s(specs[8].valBuf, L"%.2fx", static_cast<double>(s.audioSensitivity));

    for (size_t i = 0; i < static_cast<size_t>(SliderId::Count); ++i) {
        const SliderSpec& sp = specs[i];
        const float rowTop = kSliderFirstRowTop + static_cast<float>(i) * kSliderRowStep;
        const float cy = rowTop + 12.0f;
        const float alpha = sp.dimmed ? 0.52f : 1.0f;

        drawText(sp.label, fmtBody_.Get(), D2D1::RectF(24.0f, rowTop, 118.0f, rowTop + 24.0f), kColTextPrimary, alpha);
        drawText(sp.valBuf, fmtRight_.Get(), D2D1::RectF(286.0f, rowTop, 328.0f, rowTop + 24.0f), kColTextMuted, alpha);

        // Background track
        const D2D1_RECT_F trackRect = D2D1::RectF(kSliderTrackLeft, cy - 2.5f, kSliderTrackRight, cy + 2.5f);
        fillRounded(trackRect, 2.5f, kColTrackBg, alpha);

        const float clampedNorm = std::clamp(sp.norm, 0.0f, 1.0f);
        const float thumbX = kSliderTrackLeft + clampedNorm * (kSliderTrackRight - kSliderTrackLeft);

        if (sp.centerOrigin) {
            const float midX = 0.5f * (kSliderTrackLeft + kSliderTrackRight);
            brush_->SetColor(HexColor(kColTextMuted, 0.5f));
            renderTarget_->DrawLine(D2D1::Point2F(midX, cy - 5.5f), D2D1::Point2F(midX, cy + 5.5f), brush_.Get(), 1.2f);
            const D2D1_RECT_F fillRect = D2D1::RectF(std::min(midX, thumbX), cy - 2.5f, std::max(midX, thumbX), cy + 2.5f);
            fillRounded(fillRect, 2.5f, kColAccent, alpha);
        } else {
            const D2D1_RECT_F fillRect = D2D1::RectF(kSliderTrackLeft, cy - 2.5f, thumbX, cy + 2.5f);
            fillRounded(fillRect, 2.5f, kColAccent, alpha);
        }

        const D2D1_RECT_F hitRow = D2D1::RectF(kSliderTrackLeft - 6.0f, rowTop, kSliderTrackRight + 6.0f, rowTop + 24.0f);
        const bool activeOrHov = (activeSlider_ == sp.id) || (!dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, hitRow));
        const float thumbR = activeOrHov ? 6.8f : 5.5f;

        brush_->SetColor(HexColor(kColAccent, alpha));
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, cy), thumbR, thumbR), brush_.Get());
        brush_->SetColor(HexColor(kColBgBase, alpha));
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, cy), 2.2f, 2.2f), brush_.Get());
    }

    // -------------------------------------------------------------------------
    // 5. Toggles, Audio Visualizer (Hz) & Target FPS Card (y = 458..690)
    // -------------------------------------------------------------------------
    const D2D1_RECT_F togglesCard = D2D1::RectF(14.0f, 458.0f, 338.0f, 690.0f);
    fillRounded(togglesCard, 8.0f, kColSurface);
    strokeRounded(togglesCard, 8.0f, kColBorder);

    auto drawPillToggle = [&](float left, float top, const wchar_t* label, bool on) {
        const D2D1_RECT_F hitRect = D2D1::RectF(left, top, left + 148.0f, top + 23.0f);
        const bool hov = !dropdownOpen_ && PtInRectDip(hoverDip_.x, hoverDip_.y, hitRect);
        drawText(label, fmtBody_.Get(), D2D1::RectF(left, top, left + 112.0f, top + 23.0f), hov ? kColTextPrimary : kColTextMuted);

        const D2D1_RECT_F pill = D2D1::RectF(left + 114.0f, top + 3.0f, left + 146.0f, top + 20.0f);
        fillRounded(pill, 8.5f, on ? kColAccent : kColTrackBg, on ? 0.88f : 1.0f);
        const float knobX = on ? (pill.right - 8.5f) : (pill.left + 8.5f);
        brush_->SetColor(HexColor(on ? kColBgBase : kColTextPrimary));
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, top + 11.5f), 6.0f, 6.0f), brush_.Get());
    };

    drawPillToggle(24.0f,  464.0f, L"Bottom Snow",     s.bottomEdgeSnow);
    drawPillToggle(182.0f, 464.0f, L"Cursor Wind",     s.cursorWind);
    drawPillToggle(24.0f,  489.0f, L"Rime Frost",      s.rimeFrost);
    drawPillToggle(182.0f, 489.0f, L"Live Weather",    s.liveWeather);
    drawPillToggle(24.0f,  514.0f, L"Audio Sync",      s.audioReactive);
    drawPillToggle(182.0f, 514.0f, L"Hide in Capture", s.hideInCapture);
    drawPillToggle(24.0f,  539.0f, L"Auto-Pause FS",   s.autoPauseFullscreen);
    drawPillToggle(182.0f, 539.0f, L"Battery Saver",   s.batterySaver);
    drawPillToggle(24.0f,  564.0f, L"Run at Login",    startWithWindowsCached_);
    drawPillToggle(182.0f, 564.0f, L"Lightning",       s.stormLightning);

    // Hz Audio Visualizer Corner Placement Row (y = 595..620)
    drawText(L"Hz Bar", fmtBody_.Get(), D2D1::RectF(24.0f, 595.0f, 74.0f, 620.0f), s.audioReactive ? kColTextPrimary : kColTextMuted);
    drawChip(D2D1::RectF(76.0f,  595.0f, 118.0f, 620.0f), L"Off",   s.audioVizPos == AudioVizPosition::Off);
    drawChip(D2D1::RectF(122.0f, 595.0f, 171.0f, 620.0f), L"Top L", s.audioVizPos == AudioVizPosition::TopLeft);
    drawChip(D2D1::RectF(175.0f, 595.0f, 224.0f, 620.0f), L"Top R", s.audioVizPos == AudioVizPosition::TopRight);
    drawChip(D2D1::RectF(228.0f, 595.0f, 277.0f, 620.0f), L"Bot L", s.audioVizPos == AudioVizPosition::BottomLeft);
    drawChip(D2D1::RectF(281.0f, 595.0f, 330.0f, 620.0f), L"Bot R", s.audioVizPos == AudioVizPosition::BottomRight);

    // Hz Visualizer Style Row (y = 626..650)
    drawText(L"Viz Style", fmtBody_.Get(), D2D1::RectF(24.0f, 626.0f, 112.0f, 650.0f), s.audioReactive ? kColTextPrimary : kColTextMuted);
    drawChip(D2D1::RectF(116.0f, 626.0f, 220.0f, 650.0f), L"Equalizer Bars", s.audioVizStyle == AudioVizStyle::Bars);
    drawChip(D2D1::RectF(226.0f, 626.0f, 330.0f, 650.0f), L"Mirrored Wave",  s.audioVizStyle == AudioVizStyle::Wave);

    // Target FPS Row (y = 657..683)
    drawText(L"Target FPS", fmtBody_.Get(), D2D1::RectF(24.0f, 656.0f, 112.0f, 684.0f), kColTextMuted);
    drawChip(D2D1::RectF(116.0f, 657.0f, 184.0f, 683.0f), L"30 FPS", s.fpsCap == FramePacingMode::Fps30);
    drawChip(D2D1::RectF(190.0f, 657.0f, 258.0f, 683.0f), L"60 FPS", s.fpsCap == FramePacingMode::Fps60);
    drawChip(D2D1::RectF(264.0f, 657.0f, 330.0f, 683.0f), L"Native", s.fpsCap == FramePacingMode::Native);

    // -------------------------------------------------------------------------
    // 6. Live Telemetry Status Footer (y = 696..726)
    // -------------------------------------------------------------------------
    fillRounded(D2D1::RectF(0.0f, 696.0f, kFlyoutWidthDip, kFlyoutHeightDip), 0.0f, kColBgFooter);
    brush_->SetColor(HexColor(kColBorder));
    renderTarget_->DrawLine(D2D1::Point2F(0.0f, 696.0f), D2D1::Point2F(kFlyoutWidthDip, 696.0f), brush_.Get(), 1.0f);

    const bool batteryThrottled = host_->IsBatteryThrottled();
    const bool batteryEcoPaused = host_->IsBatteryEcoPaused();
    const wchar_t* liveStatus = host_->GetLiveWeatherStatus();

    wchar_t statusLeft[128]{};
    uint32_t statusColor = kColTextMuted;
    if (s.manualPaused) {
        swprintf_s(statusLeft, L"Paused · Overlay cleared (0%% GPU)");
    } else if (batteryEcoPaused) {
        swprintf_s(statusLeft, L"Paused (Windows Battery Saver)");
        statusColor = kColWarning;
    } else if (autoPausedFs) {
        swprintf_s(statusLeft, L"Auto-Paused (Fullscreen App)");
        statusColor = kColAccent;
    } else if (s.targetMode == TargetMode::SingleWindow && stats.targetStatus == TargetWindowStatus::Closed) {
        swprintf_s(statusLeft, L"Target window closed · %u clumps settling", stats.activeClumps);
        statusColor = kColWarning;
    } else if (s.liveWeather && liveStatus && liveStatus[0] != L'\0') {
        wcsncpy_s(statusLeft, liveStatus, _TRUNCATE);
        statusColor = kColAccent;
    } else {
        const wchar_t* modeTag = (s.targetMode == TargetMode::SingleWindow) ? L"Target" : L"Desktop";
        if (stats.activeClumps > 0) {
            swprintf_s(statusLeft, L"Active: %u (+%u clumps) · %s", stats.activeParticles, stats.activeClumps, modeTag);
        } else {
            swprintf_s(statusLeft, L"Active: %u particles · %s", stats.activeParticles, modeTag);
        }
    }

    const wchar_t* fpsLabel = batteryThrottled
                                  ? L"30* Bat"
                                  : ((s.fpsCap == FramePacingMode::Native) ? L"Native Hz"
                                     : (s.fpsCap == FramePacingMode::Fps30 ? L"30 FPS" : L"60 FPS"));

    drawText(statusLeft, fmtSmall_.Get(), D2D1::RectF(16.0f, 697.0f, 274.0f, 724.0f), statusColor);
    drawText(fpsLabel, fmtRight_.Get(), D2D1::RectF(274.0f, 697.0f, 336.0f, 724.0f), batteryThrottled ? kColWarning : kColAccent, 0.9f);

    // -------------------------------------------------------------------------
    // 7. Z-Top Target Window Dropdown Overlay (when open)
    // -------------------------------------------------------------------------
    if (dropdownOpen_) {
        uint32_t winCount = 0;
        const SelectableWindowEntry* winList = host_->GetTargetWindows(&winCount);
        const int visibleRows = std::clamp<int>(static_cast<int>(winCount), 1, kDropdownMaxVisibleRows);
        const float dropHeight = static_cast<float>(visibleRows) * kDropdownRowHeight + 8.0f;
        const D2D1_RECT_F overlayRect = D2D1::RectF(22.0f, 114.0f, 330.0f, 114.0f + dropHeight);

        fillRounded(overlayRect, 7.0f, kColDropdownBg);
        strokeRounded(overlayRect, 7.0f, kColAccent, 1.2f);

        if (winCount == 0) {
            drawText(
                L"No visible windows found",
                fmtBody_.Get(),
                D2D1::RectF(32.0f, 118.0f, 320.0f, 146.0f),
                kColTextMuted);
        } else {
            const int maxScroll = std::max<int>(0, static_cast<int>(winCount) - visibleRows);
            dropdownScrollOffset_ = std::clamp(dropdownScrollOffset_, 0, maxScroll);

            for (int r = 0; r < visibleRows; ++r) {
                const uint32_t idx = static_cast<uint32_t>(dropdownScrollOffset_ + r);
                if (idx >= winCount) {
                    break;
                }
                const float rTop = 118.0f + static_cast<float>(r) * kDropdownRowHeight;
                const D2D1_RECT_F rowRect = D2D1::RectF(26.0f, rTop, 326.0f, rTop + kDropdownRowHeight - 2.0f);
                const bool rowHov = PtInRectDip(hoverDip_.x, hoverDip_.y, rowRect);
                const bool isCurrent = (winList[idx].hwnd == s.targetWindow);

                if (isCurrent || rowHov) {
                    fillRounded(rowRect, 5.0f, isCurrent ? kColAccent : kColSurfaceHover, isCurrent ? 0.20f : 1.0f);
                }

                drawText(
                    winList[idx].displayLabel,
                    fmtBody_.Get(),
                    D2D1::RectF(34.0f, rTop, 320.0f, rTop + kDropdownRowHeight - 2.0f),
                    isCurrent ? kColAccent : kColTextPrimary);
            }
        }
    }

    // Outer 1px frame border for crisp contrast on Windows 10 & 11 alike.
    strokeRounded(D2D1::RectF(0.5f, 0.5f, kFlyoutWidthDip - 0.5f, kFlyoutHeightDip - 0.5f), 8.0f, kColBorder, 1.0f);

    const HRESULT hr = renderTarget_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseFlyoutRenderResources();
    }
}

void TrayUI::ApplySliderAtX(SliderId slider, float mx) noexcept {
    if (!host_ || slider == SliderId::None) {
        return;
    }

    const float t = std::clamp(
        (mx - kSliderTrackLeft) / (kSliderTrackRight - kSliderTrackLeft),
        0.0f,
        1.0f);

    AppSettings s = host_->GetAppSettings();
    if (slider != SliderId::AudioGain) {
        s.preset = PresetId::Custom;
        s.liveWeather = false;
    }

    switch (slider) {
        case SliderId::Density:
            s.particleCount = static_cast<uint32_t>(std::lround(50.0f + t * 1450.0f));
            break;
        case SliderId::FallSpeed:
            s.fallSpeed = 0.30f + t * 2.20f;
            break;
        case SliderId::Wind: {
            float w = -1.0f + t * 2.0f;
            // Gentle magnetic snap right at 0.00 center mark
            if (std::abs(w) < 0.035f) {
                w = 0.0f;
            }
            s.windDirection = w;
            break;
        }
        case SliderId::Gustiness:
            s.gustiness = t;
            break;
        case SliderId::ParticleSize:
            s.particleSize = 0.50f + t * 1.30f;
            break;
        case SliderId::Opacity:
            s.particleOpacity = 0.25f + t * 0.75f;
            break;
        case SliderId::AccumSpeed:
            s.accumSpeed = 0.20f + t * 2.30f;
            break;
        case SliderId::MaxPile:
            s.maxPileScale = 0.40f + t * 1.40f;
            break;
        case SliderId::AudioGain:
            s.audioSensitivity = 0.25f + t * 2.25f;
            if (!s.audioReactive) {
                s.audioReactive = true;
            }
            break;
        default:
            return;
    }

    s.ClampRanges();
    host_->OnSettingsChanged(s, false);
    RequestFlyoutRedraw();
}

void TrayUI::OnFlyoutMouseDown(float mx, float my) noexcept {
    if (!host_) {
        return;
    }

    // 1. If Target Window dropdown is open, handle dropdown clicks first!
    if (dropdownOpen_) {
        uint32_t winCount = 0;
        const SelectableWindowEntry* winList = host_->GetTargetWindows(&winCount);
        const int visibleRows = std::clamp<int>(static_cast<int>(winCount), 1, kDropdownMaxVisibleRows);
        const float dropHeight = static_cast<float>(visibleRows) * kDropdownRowHeight + 8.0f;
        const D2D1_RECT_F overlayRect = D2D1::RectF(22.0f, 114.0f, 330.0f, 114.0f + dropHeight);

        if (PtInRectDip(mx, my, overlayRect) && winCount > 0) {
            const int clickedRow = static_cast<int>((my - 118.0f) / kDropdownRowHeight);
            const int idx = dropdownScrollOffset_ + clickedRow;
            if (clickedRow >= 0 && clickedRow < visibleRows && idx >= 0 && static_cast<uint32_t>(idx) < winCount) {
                AppSettings s = host_->GetAppSettings();
                s.targetWindow = winList[idx].hwnd;
                s.targetMode = TargetMode::SingleWindow;
                wcsncpy_s(selectedWindowLabel_, winList[idx].displayLabel, _TRUNCATE);
                dropdownOpen_ = false;
                host_->OnSettingsChanged(s, true);
                RequestFlyoutRedraw();
                return;
            }
        }

        // Clicking outside closes the dropdown cleanly.
        dropdownOpen_ = false;
        RequestFlyoutRedraw();
        if (PtInRectDip(mx, my, D2D1::RectF(22.0f, 82.0f, 298.0f, 110.0f))) {
            return;
        }
    }

    AppSettings s = host_->GetAppSettings();

    // Header buttons
    if (PtInRectDip(mx, my, D2D1::RectF(198.0f, 12.0f, 274.0f, 36.0f))) {
        s.manualPaused = !s.manualPaused;
        host_->OnSettingsChanged(s, false);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(280.0f, 12.0f, 306.0f, 36.0f))) {
        pinned_ = !pinned_;
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(312.0f, 12.0f, 338.0f, 36.0f))) {
        HideFlyout();
        return;
    }

    // Mode buttons & Target Window controls
    if (PtInRectDip(mx, my, D2D1::RectF(22.0f, 51.0f, 173.0f, 75.0f))) {
        s.targetMode = TargetMode::DesktopWide;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(179.0f, 51.0f, 330.0f, 75.0f))) {
        s.targetMode = TargetMode::SingleWindow;
        if (s.targetWindow == nullptr) {
            host_->RefreshTargetWindows();
            uint32_t cnt = 0;
            const auto* list = host_->GetTargetWindows(&cnt);
            if (cnt > 0) {
                s.targetWindow = list[0].hwnd;
                wcsncpy_s(selectedWindowLabel_, list[0].displayLabel, _TRUNCATE);
            }
        }
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(22.0f, 82.0f, 298.0f, 110.0f))) {
        host_->RefreshTargetWindows();
        dropdownScrollOffset_ = 0;
        dropdownOpen_ = !dropdownOpen_;
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(304.0f, 82.0f, 330.0f, 110.0f))) {
        host_->RefreshTargetWindows();
        RequestFlyoutRedraw();
        return;
    }

    // Presets & Melt chips (3x3 grid)
    struct PresetHit { D2D1_RECT_F rect; PresetId id; };
    static constexpr PresetHit kPresetHits[] = {
        {{14.0f,  120.0f, 118.0f, 144.0f}, PresetId::GentleSnow},
        {{124.0f, 120.0f, 228.0f, 144.0f}, PresetId::HeavySnow},
        {{234.0f, 120.0f, 338.0f, 144.0f}, PresetId::Blizzard},
        {{14.0f,  149.0f, 118.0f, 173.0f}, PresetId::LightRain},
        {{124.0f, 149.0f, 228.0f, 173.0f}, PresetId::HeavyStorm},
        {{14.0f,  178.0f, 118.0f, 202.0f}, PresetId::AutumnLeaves},
        {{124.0f, 178.0f, 228.0f, 202.0f}, PresetId::Sakura},
        {{234.0f, 178.0f, 338.0f, 202.0f}, PresetId::NightEmbers}
    };
    for (const auto& ph : kPresetHits) {
        if (PtInRectDip(mx, my, ph.rect)) {
            s.liveWeather = false;
            ApplyPresetToSettings(ph.id, s);
            host_->OnSettingsChanged(s, true);
            RequestFlyoutRedraw();
            return;
        }
    }
    if (PtInRectDip(mx, my, D2D1::RectF(234.0f, 149.0f, 338.0f, 173.0f))) {
        host_->OnMeltSnowRequested();
        RequestFlyoutRedraw();
        return;
    }

    // Sliders
    for (int i = 0; i < static_cast<int>(SliderId::Count); ++i) {
        const float rowTop = kSliderFirstRowTop + static_cast<float>(i) * kSliderRowStep;
        if (PtInRectDip(mx, my, D2D1::RectF(kSliderTrackLeft - 8.0f, rowTop, kSliderTrackRight + 8.0f, rowTop + 24.0f))) {
            activeSlider_ = static_cast<SliderId>(i);
            SetCapture(flyoutHwnd_);
            ApplySliderAtX(activeSlider_, mx);
            return;
        }
    }

    // Toggles (5 balanced rows of 2)
    if (PtInRectDip(mx, my, D2D1::RectF(24.0f, 464.0f, 172.0f, 487.0f))) {
        s.bottomEdgeSnow = !s.bottomEdgeSnow;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(182.0f, 464.0f, 330.0f, 487.0f))) {
        s.cursorWind = !s.cursorWind;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(24.0f, 489.0f, 172.0f, 512.0f))) {
        s.rimeFrost = !s.rimeFrost;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(182.0f, 489.0f, 330.0f, 512.0f))) {
        s.liveWeather = !s.liveWeather;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(24.0f, 514.0f, 172.0f, 537.0f))) {
        s.audioReactive = !s.audioReactive;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(182.0f, 514.0f, 330.0f, 537.0f))) {
        s.hideInCapture = !s.hideInCapture;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(24.0f, 539.0f, 172.0f, 562.0f))) {
        s.autoPauseFullscreen = !s.autoPauseFullscreen;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(182.0f, 539.0f, 330.0f, 562.0f))) {
        s.batterySaver = !s.batterySaver;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(24.0f, 564.0f, 172.0f, 587.0f))) {
        const bool desired = !startWithWindowsCached_;
        if (ConfigManager::SetStartWithWindows(desired)) {
            startWithWindowsCached_ = desired;
        }
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(182.0f, 564.0f, 330.0f, 587.0f))) {
        s.stormLightning = !s.stormLightning;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }

    // Hz Audio Visualizer Corner Placement Chips
    struct VizHit { D2D1_RECT_F rect; AudioVizPosition pos; };
    static constexpr VizHit kVizHits[] = {
        {{76.0f,  595.0f, 118.0f, 620.0f}, AudioVizPosition::Off},
        {{122.0f, 595.0f, 171.0f, 620.0f}, AudioVizPosition::TopLeft},
        {{175.0f, 595.0f, 224.0f, 620.0f}, AudioVizPosition::TopRight},
        {{228.0f, 595.0f, 277.0f, 620.0f}, AudioVizPosition::BottomLeft},
        {{281.0f, 595.0f, 330.0f, 620.0f}, AudioVizPosition::BottomRight}
    };
    for (const auto& vh : kVizHits) {
        if (PtInRectDip(mx, my, vh.rect)) {
            s.audioVizPos = vh.pos;
            if (vh.pos != AudioVizPosition::Off && !s.audioReactive) {
                s.audioReactive = true;
            }
            host_->OnSettingsChanged(s, true);
            RequestFlyoutRedraw();
            return;
        }
    }

    // Hz Visualizer Style Chips
    if (PtInRectDip(mx, my, D2D1::RectF(116.0f, 626.0f, 220.0f, 650.0f))) {
        s.audioVizStyle = AudioVizStyle::Bars;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(226.0f, 626.0f, 330.0f, 650.0f))) {
        s.audioVizStyle = AudioVizStyle::Wave;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }

    // Target FPS chips
    if (PtInRectDip(mx, my, D2D1::RectF(116.0f, 657.0f, 184.0f, 683.0f))) {
        s.fpsCap = FramePacingMode::Fps30;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(190.0f, 657.0f, 258.0f, 683.0f))) {
        s.fpsCap = FramePacingMode::Fps60;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
    if (PtInRectDip(mx, my, D2D1::RectF(264.0f, 657.0f, 330.0f, 683.0f))) {
        s.fpsCap = FramePacingMode::Native;
        host_->OnSettingsChanged(s, true);
        RequestFlyoutRedraw();
        return;
    }
}

int TrayUI::ComputeHoveredControlId(float mx, float my) const noexcept {
    if (dropdownOpen_ && host_) {
        uint32_t winCount = 0;
        host_->GetTargetWindows(&winCount);
        const int visibleRows = std::clamp<int>(static_cast<int>(winCount), 1, kDropdownMaxVisibleRows);
        for (int r = 0; r < visibleRows; ++r) {
            const float rTop = 118.0f + static_cast<float>(r) * kDropdownRowHeight;
            if (PtInRectDip(mx, my, D2D1::RectF(26.0f, rTop, 326.0f, rTop + kDropdownRowHeight - 2.0f))) {
                return 500 + r;
            }
        }
        return 499;
    }

    static constexpr D2D1_RECT_F kHoverRects[] = {
        {198.0f, 12.0f,  274.0f, 36.0f},   // 0: Pause
        {280.0f, 12.0f,  306.0f, 36.0f},   // 1: Pin
        {312.0f, 12.0f,  338.0f, 36.0f},   // 2: Close
        {22.0f,  51.0f,  173.0f, 75.0f},   // 3: Full Desktop
        {179.0f, 51.0f,  330.0f, 75.0f},   // 4: Target Window
        {22.0f,  82.0f,  298.0f, 110.0f},  // 5: Dropdown
        {304.0f, 82.0f,  330.0f, 110.0f},  // 6: Refresh
        {14.0f,  120.0f, 118.0f, 144.0f},  // 7: Gentle Snow
        {124.0f, 120.0f, 228.0f, 144.0f},  // 8: Heavy Snow
        {234.0f, 120.0f, 338.0f, 144.0f},  // 9: Blizzard
        {14.0f,  149.0f, 118.0f, 173.0f},  // 10: Light Rain
        {124.0f, 149.0f, 228.0f, 173.0f},  // 11: Heavy Storm
        {234.0f, 149.0f, 338.0f, 173.0f},  // 12: Melt Snow
        {14.0f,  178.0f, 118.0f, 202.0f},  // 13: Autumn Leaves
        {124.0f, 178.0f, 228.0f, 202.0f},  // 14: Sakura
        {234.0f, 178.0f, 338.0f, 202.0f},  // 15: Night Embers
        {24.0f,  464.0f, 172.0f, 487.0f},  // 16: Bottom Snow
        {182.0f, 464.0f, 330.0f, 487.0f},  // 17: Cursor Wind
        {24.0f,  489.0f, 172.0f, 512.0f},  // 18: Rime Frost
        {182.0f, 489.0f, 330.0f, 512.0f},  // 19: Live Weather
        {24.0f,  514.0f, 172.0f, 537.0f},  // 20: Audio Sync
        {182.0f, 514.0f, 330.0f, 537.0f},  // 21: Hide in Capture
        {24.0f,  539.0f, 172.0f, 562.0f},  // 22: Auto-Pause FS
        {182.0f, 539.0f, 330.0f, 562.0f},  // 23: Battery Saver
        {24.0f,  564.0f, 172.0f, 587.0f},  // 24: Run at Login
        {182.0f, 564.0f, 330.0f, 587.0f},  // 25: Lightning
        {76.0f,  595.0f, 118.0f, 620.0f},  // 26: Viz Off
        {122.0f, 595.0f, 171.0f, 620.0f},  // 27: Viz Top L
        {175.0f, 595.0f, 224.0f, 620.0f},  // 28: Viz Top R
        {228.0f, 595.0f, 277.0f, 620.0f},  // 29: Viz Bot L
        {281.0f, 595.0f, 330.0f, 620.0f},  // 30: Viz Bot R
        {116.0f, 626.0f, 220.0f, 650.0f},  // 31: Style Bars
        {226.0f, 626.0f, 330.0f, 650.0f},  // 32: Style Wave
        {116.0f, 657.0f, 184.0f, 683.0f},  // 33: 30 FPS
        {190.0f, 657.0f, 258.0f, 683.0f},  // 34: 60 FPS
        {264.0f, 657.0f, 330.0f, 683.0f}   // 35: Native
    };

    for (size_t i = 0; i < std::size(kHoverRects); ++i) {
        if (PtInRectDip(mx, my, kHoverRects[i])) {
            return static_cast<int>(i);
        }
    }

    for (int i = 0; i < static_cast<int>(SliderId::Count); ++i) {
        const float rowTop = kSliderFirstRowTop + static_cast<float>(i) * kSliderRowStep;
        if (PtInRectDip(mx, my, D2D1::RectF(kSliderTrackLeft - 6.0f, rowTop, kSliderTrackRight + 6.0f, rowTop + 24.0f))) {
            return 100 + i;
        }
    }

    return -1;
}

void TrayUI::OnFlyoutMouseMove(float mx, float my) noexcept {
    hoverDip_ = D2D1::Point2F(mx, my);
    if (activeSlider_ != SliderId::None) {
        ApplySliderAtX(activeSlider_, mx);
        return;
    }

    const int newHoverId = ComputeHoveredControlId(mx, my);
    if (newHoverId != hoveredControlId_) {
        hoveredControlId_ = newHoverId;
        RequestFlyoutRedraw();
    }
}

void TrayUI::OnFlyoutMouseUp() noexcept {
    if (activeSlider_ != SliderId::None) {
        activeSlider_ = SliderId::None;
        ReleaseCapture();
        RequestFlyoutRedraw();
    }
}

void TrayUI::OnFlyoutMouseWheel(short wheelDelta) noexcept {
    if (!dropdownOpen_ || !host_) {
        return;
    }
    uint32_t winCount = 0;
    host_->GetTargetWindows(&winCount);
    const int maxScroll = std::max<int>(0, static_cast<int>(winCount) - kDropdownMaxVisibleRows);
    const int step = (wheelDelta > 0) ? -1 : 1;
    dropdownScrollOffset_ = std::clamp(dropdownScrollOffset_ + step, 0, maxScroll);
    RequestFlyoutRedraw();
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
        trayInstalled_ = false;
        InstallTrayIcon();
        return 0;
    }

    switch (msg) {
        case kWmTrayCallback: {
            const UINT mouseMsg = LOWORD(lParam);
            if (mouseMsg == WM_RBUTTONUP || mouseMsg == WM_CONTEXTMENU) {
                ShowContextMenu();
            } else if (mouseMsg == WM_LBUTTONUP) {
                ToggleFlyout();
            }
            return 0;
        }

        case WM_COMMAND: {
            if (!host_) {
                return 0;
            }
            const UINT_PTR cmd = LOWORD(wParam);
            AppSettings s = host_->GetAppSettings();

            switch (cmd) {
                case kCmdPauseResume:
                    s.manualPaused = !s.manualPaused;
                    host_->OnSettingsChanged(s, false);
                    RequestFlyoutRedraw();
                    break;

                case kCmdModeDesktop:
                    s.targetMode = TargetMode::DesktopWide;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdModeTarget:
                    s.targetMode = TargetMode::SingleWindow;
                    if (s.targetWindow == nullptr) {
                        host_->RefreshTargetWindows();
                        uint32_t cnt = 0;
                        const auto* list = host_->GetTargetWindows(&cnt);
                        if (cnt > 0) {
                            s.targetWindow = list[0].hwnd;
                            wcsncpy_s(selectedWindowLabel_, list[0].displayLabel, _TRUNCATE);
                        }
                    }
                    host_->OnSettingsChanged(s, true);
                    ShowFlyout();
                    break;

                case kCmdPresetGentleSnow:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::GentleSnow, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetHeavySnow:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::HeavySnow, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetBlizzard:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::Blizzard, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetLightRain:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::LightRain, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetHeavyStorm:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::HeavyStorm, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetLeaves:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::AutumnLeaves, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetSakura:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::Sakura, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdPresetEmbers:
                    s.liveWeather = false;
                    ApplyPresetToSettings(PresetId::NightEmbers, s);
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdMeltSnow:
                    host_->OnMeltSnowRequested();
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleFullscreen:
                    s.autoPauseFullscreen = !s.autoPauseFullscreen;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleBatterySaver:
                    s.batterySaver = !s.batterySaver;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleCursorWind:
                    s.cursorWind = !s.cursorWind;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleHideCapture:
                    s.hideInCapture = !s.hideInCapture;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleRimeFrost:
                    s.rimeFrost = !s.rimeFrost;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleLightning:
                    s.stormLightning = !s.stormLightning;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleAudioSync:
                    s.audioReactive = !s.audioReactive;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleLiveWeather:
                    s.liveWeather = !s.liveWeather;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizOff:
                    s.audioVizPos = AudioVizPosition::Off;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizTopLeft:
                    s.audioVizPos = AudioVizPosition::TopLeft;
                    s.audioReactive = true;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizTopRight:
                    s.audioVizPos = AudioVizPosition::TopRight;
                    s.audioReactive = true;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizBottomLeft:
                    s.audioVizPos = AudioVizPosition::BottomLeft;
                    s.audioReactive = true;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizBottomRight:
                    s.audioVizPos = AudioVizPosition::BottomRight;
                    s.audioReactive = true;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizStyleBars:
                    s.audioVizStyle = AudioVizStyle::Bars;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdVizStyleWave:
                    s.audioVizStyle = AudioVizStyle::Wave;
                    host_->OnSettingsChanged(s, true);
                    RequestFlyoutRedraw();
                    break;

                case kCmdToggleStartWindows: {
                    const bool nowEnabled = !ConfigManager::IsStartWithWindowsEnabled();
                    if (ConfigManager::SetStartWithWindows(nowEnabled)) {
                        startWithWindowsCached_ = nowEnabled;
                    }
                    RequestFlyoutRedraw();
                    break;
                }

                case kCmdOpenSettings:
                    ShowFlyout();
                    break;

                case kCmdExit:
                    host_->OnExitRequested();
                    break;

                default:
                    break;
            }
            return 0;
        }

        case WM_CLOSE:
            if (host_) {
                host_->OnExitRequested();
            }
            return 0;

        case WM_ENDSESSION:
            if (wParam != FALSE && host_) {
                host_->OnExitRequested();
            }
            return 0;

        default:
            break;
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

        case WM_TIMER:
            if (wParam == kFlyoutRefreshTimerId && flyoutVisible_) {
                InvalidateRect(flyoutHwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_MOUSEMOVE: {
            if (!trackingMouseLeave_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = flyoutHwnd_;
                if (TrackMouseEvent(&tme)) {
                    trackingMouseLeave_ = true;
                }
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
                RequestFlyoutRedraw();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const D2D1_POINT_2F pt = ClientPxToDip(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            OnFlyoutMouseDown(pt.x, pt.y);
            return 0;
        }

        case WM_LBUTTONUP:
            OnFlyoutMouseUp();
            return 0;

        case WM_CAPTURECHANGED:
            activeSlider_ = SliderId::None;
            return 0;

        case WM_MOUSEWHEEL:
            OnFlyoutMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (dropdownOpen_) {
                    dropdownOpen_ = false;
                    RequestFlyoutRedraw();
                } else {
                    HideFlyout();
                }
                return 0;
            }
            break;

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && !pinned_) {
                HideFlyout();
                return 0;
            }
            break;

        case WM_DPICHANGED: {
            const UINT newDpi = HIWORD(wParam);
            const float rawDpiScale = (newDpi > 0) ? (static_cast<float>(newDpi) / 96.0f) : 1.0f;

            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            const HMONITOR mon = MonitorFromWindow(flyoutHwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(mon, &mi)) {
                SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
            }

            const float workW = static_cast<float>(std::max<LONG>(320, mi.rcWork.right - mi.rcWork.left));
            const float workH = static_cast<float>(std::max<LONG>(480, mi.rcWork.bottom - mi.rcWork.top));
            const float maxFitScaleW = (workW - 20.0f) / kFlyoutWidthDip;
            const float maxFitScaleH = (workH - 20.0f) / kFlyoutHeightDip;
            dpiScale_ = std::clamp(std::min({rawDpiScale, maxFitScaleW, maxFitScaleH}), 0.65f, 3.0f);

            const int winW = static_cast<int>(std::lround(kFlyoutWidthDip * dpiScale_));
            const int winH = static_cast<int>(std::lround(kFlyoutHeightDip * dpiScale_));
            const int margin = static_cast<int>(std::lround(10.0f * dpiScale_));
            int x = suggested ? suggested->left : (mi.rcWork.right - winW - margin);
            int y = suggested ? suggested->top : (mi.rcWork.bottom - winH - margin);
            x = std::clamp<int>(x, mi.rcWork.left + margin, std::max<int>(mi.rcWork.left + margin, mi.rcWork.right - winW - margin));
            y = std::clamp<int>(y, mi.rcWork.top + margin, std::max<int>(mi.rcWork.top + margin, mi.rcWork.bottom - winH - margin));

            SetWindowPos(
                flyoutHwnd_,
                HWND_TOPMOST,
                x,
                y,
                winW,
                winH,
                SWP_NOACTIVATE);
            ReleaseFlyoutRenderResources();
            RequestFlyoutRedraw();
            return 0;
        }

        case WM_CLOSE:
            HideFlyout();
            return 0;

        default:
            break;
    }
    return DefWindowProcW(flyoutHwnd_, msg, wParam, lParam);
}

}  // namespace rime
