#pragma once

#include "types.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <shellapi.h>

namespace rime {

// Host callbacks invoked by TrayUI on live slider/toggle/menu interactions.
class ITrayUIHost {
public:
    virtual ~ITrayUIHost() = default;

    virtual const AppSettings& GetAppSettings() const noexcept = 0;
    virtual EngineStats GetEngineStats() const noexcept = 0;
    virtual bool IsFullscreenAutoPaused() const noexcept = 0;
    virtual bool IsBatteryThrottled() const noexcept { return false; }
    virtual bool IsBatteryEcoPaused() const noexcept { return false; }
    virtual const wchar_t* GetLiveWeatherStatus() const noexcept { return L""; }

    virtual void OnSettingsChanged(const AppSettings& updated, bool immediateSave) noexcept = 0;
    virtual void OnMeltSnowRequested() noexcept = 0;
    virtual void OnFlyoutClosed() noexcept {}
    virtual void OnExitRequested() noexcept = 0;

    virtual uint32_t RefreshTargetWindows() noexcept = 0;
    virtual const SelectableWindowEntry* GetTargetWindows(uint32_t* outCount) const noexcept = 0;
};

class TrayUI {
public:
    static constexpr float kFlyoutWidthDip = 352.0f;
    static constexpr float kFlyoutHeightDip = 726.0f;

    TrayUI() noexcept = default;
    ~TrayUI() noexcept;

    TrayUI(const TrayUI&) = delete;
    TrayUI& operator=(const TrayUI&) = delete;

    bool Initialize(HINSTANCE hInstance, ID2D1Factory1* sharedD2DFactory, ITrayUIHost* host) noexcept;
    void Shutdown() noexcept;

    HWND GetTrayHwnd() const noexcept { return trayHwnd_; }
    HWND GetFlyoutHwnd() const noexcept { return flyoutHwnd_; }
    bool IsFlyoutVisible() const noexcept { return flyoutVisible_; }

    void ShowFlyout() noexcept;
    void HideFlyout() noexcept;
    void ToggleFlyout() noexcept;
    void RequestFlyoutRedraw() noexcept;

private:
    enum class SliderId : int {
        None = -1,
        Density = 0,
        FallSpeed = 1,
        Wind = 2,
        Gustiness = 3,
        ParticleSize = 4,
        Opacity = 5,
        AccumSpeed = 6,
        MaxPile = 7,
        AudioGain = 8,
        Count = 9
    };

    static HICON CreateCrispWeatherTrayIcon() noexcept;

    bool CreateTrayWindow() noexcept;
    bool CreateFlyoutWindow() noexcept;
    bool InstallTrayIcon() noexcept;
    void RemoveTrayIcon() noexcept;
    void ShowContextMenu() noexcept;

    bool EnsureFlyoutRenderResources() noexcept;
    void ReleaseFlyoutRenderResources() noexcept;
    void PositionFlyoutNearTray() noexcept;
    void RenderFlyout() noexcept;

    // Mouse / keyboard interaction helpers (in DIP space)
    D2D1_POINT_2F ClientPxToDip(int pxX, int pxY) const noexcept;
    int ComputeHoveredControlId(float mx, float my) const noexcept;
    void OnFlyoutMouseDown(float mx, float my) noexcept;
    void OnFlyoutMouseMove(float mx, float my) noexcept;
    void OnFlyoutMouseUp() noexcept;
    void OnFlyoutMouseWheel(short wheelDelta) noexcept;
    void ApplySliderAtX(SliderId slider, float mx) noexcept;

    static LRESULT CALLBACK StaticTrayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept;
    static LRESULT CALLBACK StaticFlyoutWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept;

    LRESULT HandleTrayMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept;
    LRESULT HandleFlyoutMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept;

    HINSTANCE hInstance_ = nullptr;
    ID2D1Factory1* d2dFactory_ = nullptr;  // Non-owning shared factory from OverlayWindow
    ITrayUIHost* host_ = nullptr;

    HWND trayHwnd_ = nullptr;
    HWND flyoutHwnd_ = nullptr;
    ATOM trayClassAtom_ = 0;
    ATOM flyoutClassAtom_ = 0;
    UINT taskbarCreatedMsg_ = 0;

    NOTIFYICONDATAW nid_{};
    HICON trayIcon_ = nullptr;
    HICON appLargeIcon_ = nullptr;
    bool trayInstalled_ = false;

    // Flyout state
    bool flyoutVisible_ = false;
    bool pinned_ = false;
    bool trackingMouseLeave_ = false;
    bool startWithWindowsCached_ = false;
    float dpiScale_ = 1.0f;

    D2D1_POINT_2F hoverDip_{-100.0f, -100.0f};
    int hoveredControlId_ = -1;
    SliderId activeSlider_ = SliderId::None;

    bool dropdownOpen_ = false;
    int dropdownScrollOffset_ = 0;
    wchar_t selectedWindowLabel_[152]{};

    // DirectWrite (device-independent, tiny footprint) & lazy Flyout D2D render resources
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IDWriteTextFormat> fmtTitle_;
    ComPtr<IDWriteTextFormat> fmtBody_;
    ComPtr<IDWriteTextFormat> fmtCenter_;
    ComPtr<IDWriteTextFormat> fmtRight_;
    ComPtr<IDWriteTextFormat> fmtSmall_;

    ComPtr<ID2D1HwndRenderTarget> renderTarget_;
    ComPtr<ID2D1SolidColorBrush> brush_;
};

}  // namespace rime
