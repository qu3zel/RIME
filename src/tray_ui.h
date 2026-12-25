#pragma once

#include "types.h"
#include "update_checker.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <shellapi.h>
#include <array>

namespace rime {

// Host callbacks invoked by TrayUI on live slider/toggle/menu/hotkey interactions.
class ITrayUIHost {
public:
    virtual ~ITrayUIHost() = default;

    virtual const AppSettings& GetAppSettings() const noexcept = 0;
    virtual EngineStats GetEngineStats() const noexcept = 0;
    virtual bool IsFullscreenAutoPaused() const noexcept = 0;
    virtual bool IsBatteryThrottled() const noexcept { return false; }
    virtual bool IsBatteryEcoPaused() const noexcept { return false; }
    virtual const wchar_t* GetLiveWeatherStatus() const noexcept { return L""; }

    virtual uint32_t GetMonitorCount() const noexcept { return 1; }
    virtual uint32_t GetNativeRefreshHz() const noexcept { return 60; }
    virtual uint32_t GetWindowsAccentRgb() const noexcept { return 0x7DD3FCu; }
    virtual uint32_t GetWallpaperAccentRgb() const noexcept { return 0x7DD3FCu; }
    virtual void GetLiveAudioMeter(float* outEnergy, float* outBeat, bool* outSignal) const noexcept {
        if (outEnergy) *outEnergy = 0.0f;
        if (outBeat) *outBeat = 0.0f;
        if (outSignal) *outSignal = false;
    }
    virtual bool IsAmbientAudioDucked() const noexcept { return false; }
    virtual const wchar_t* GetLastExternalAppExe() const noexcept { return L""; }
    virtual AppRuleAction GetActiveAppRuleAction() const noexcept { return AppRuleAction::None; }

    virtual void TogglePomodoro() noexcept {}
    virtual void ResetPomodoro() noexcept {}
    virtual void SkipPomodoroPhase() noexcept {}
    virtual void SetZenFullscreen(bool enter) noexcept { (void)enter; }
    virtual PomodoroState GetPomodoroState() const noexcept { return PomodoroState{}; }
    virtual void OnCheckUpdatesRequested() noexcept {}
    virtual UpdateCheckState GetUpdateCheckState() const noexcept { return UpdateCheckState::Idle; }
    virtual int GetUpdateDownloadProgress() const noexcept { return 0; }
    virtual const wchar_t* GetUpdateLatestTag() const noexcept { return L""; }

    virtual void OnSettingsChanged(const AppSettings& updated, bool immediateSave) noexcept = 0;
    virtual void OnMeltSnowRequested() noexcept = 0;
    virtual void OnNextPresetRequested() noexcept {}
    virtual void OnSaveUserPreset(int slotIndex) noexcept { (void)slotIndex; }
    virtual void OnApplyMoodScene(MoodSceneId sceneId) noexcept { (void)sceneId; }
    virtual bool OnCopySceneCode() noexcept { return false; }
    virtual bool OnPasteSceneCode() noexcept { return false; }
    virtual void OnAddAppRule(const wchar_t* exeName, AppRuleAction action) noexcept { (void)exeName; (void)action; }
    virtual void OnClearAppRules() noexcept {}
    virtual void OnTypingKeyActivity() noexcept {}
    virtual void OnFlyoutBoundsChanged() noexcept {}
    virtual void OnFlyoutClosed() noexcept {}
    virtual void OnExitRequested() noexcept = 0;

    virtual uint32_t RefreshTargetWindows() noexcept = 0;
    virtual const SelectableWindowEntry* GetTargetWindows(uint32_t* outCount) const noexcept = 0;
};

class TrayUI {
public:
    static constexpr float kFlyoutWidthDip = 388.0f;
    static constexpr float kFlyoutHeightDip = 668.0f;

    TrayUI() noexcept = default;
    ~TrayUI() noexcept;

    TrayUI(const TrayUI&) = delete;
    TrayUI& operator=(const TrayUI&) = delete;

    bool Initialize(HINSTANCE hInstance, ID2D1Factory1* sharedD2DFactory, ITrayUIHost* host) noexcept;
    void Shutdown() noexcept;

    HWND GetTrayHwnd() const noexcept { return trayHwnd_; }
    HWND GetFlyoutHwnd() const noexcept { return flyoutHwnd_; }
    bool IsTrayInstalled() const noexcept { return trayInstalled_; }
    bool EnsureTrayIconInstalled() noexcept { return trayInstalled_ ? true : InstallTrayIcon(); }
    bool IsFlyoutVisible() const noexcept { return flyoutVisible_; }
    bool IsFlyoutAnimating() const noexcept {
        if (closingAnim_) return true;
        if (!flyoutVisible_) return false;
        if (flyoutDirty_ || springsActive_ || openAnim_ < 0.999f || activeSlider_ != SliderId::None || sceneToastTimer_ > 0.0f) return true;
        if (host_ && !host_->GetAppSettings().manualPaused) return true;
        return editingCity_;
    }

    // Synchronizes global Win32 hotkeys (Ctrl+Alt+P/M/N) and privacy-safe Raw Input typing pulse.
    void UpdateGlobalHotkeys(bool enabled) noexcept;
    void UpdateTypingRawInput(bool enabled) noexcept;

    void ShowFlyout() noexcept;
    void HideFlyout() noexcept;
    void ToggleFlyout() noexcept;
    void RequestFlyoutRedraw() noexcept;
    void UpdateTrayTooltip() noexcept;
    void SetSelectedWindowLabel(const wchar_t* label) noexcept;

    // Steps all UI spring transitions, open/close fade-slide, and live Hero Header atmosphere
    // at the user's exact Native monitor refresh rate (60/120/144/165/240/360 Hz).
    // Returns true if the flyout needs immediate redraw on this refresh tick.
    bool StepAnimation(float dt) noexcept;

private:
    enum class FlyoutTab : uint8_t {
        Weather = 0,
        Effects = 1,
        Scene = 2,
        Focus = 3,
        System = 4
    };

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
        AmbientVol = 9,
        DioramaOffset = 10,
        MixRain = 11,
        MixFire = 12,
        MixWind = 13,
        MixCrickets = 14,
        MixOcean = 15,
        MixFocus = 16,
        Count = 17
    };

    struct HeaderParticle {
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float size = 1.5f;
        float phase = 0.0f;
        float alpha = 0.5f;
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
    void FinalizeClose() noexcept;
    void SyncAnimationTargetsImmediate() noexcept;
    void InitHeaderParticles() noexcept;
    void RenderFlyout() noexcept;
    void RenderFlyoutTo(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br) noexcept;
    void UpdateDwmThemeMode(bool isLight) noexcept;
    void CommitCityEdit(bool apply, bool explicitSubmit = false) noexcept;
    void SwitchTab(int targetIdx) noexcept;
    void DrawWeatherHeroIcon(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, float cx, float cy, WeatherKind kind, bool lightning, D2D1_COLOR_F col, bool isLight) noexcept;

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
    bool hotkeysRegistered_ = false;
    bool rawTypingRegistered_ = false;
    bool hasSystemBackdrop_ = false;

    // Flyout state
    FlyoutTab activeTab_ = FlyoutTab::Weather;
    bool flyoutVisible_ = false;
    bool closingAnim_ = false;
    bool pinned_ = false;
    bool trackingMouseLeave_ = false;
    bool startWithWindowsCached_ = false;
    bool flyoutDirty_ = false;
    bool springsActive_ = false;
    bool lastCaretOn_ = false;
    float ambientPaintAccum_ = 0.0f;
    ULONGLONG lastAutoHideTickMs_ = 0;
    float dpiScale_ = 1.0f;
    int flyoutRestX_ = 0;
    int flyoutRestY_ = 0;

    D2D1_POINT_2F hoverDip_{-100.0f, -100.0f};
    int hoveredControlId_ = -1;
    SliderId activeSlider_ = SliderId::None;

    bool dropdownOpen_ = false;
    bool sfxPopoverOpen_ = false;
    int dropdownScrollOffset_ = 0;
    wchar_t selectedWindowLabel_[152]{};
    bool editingCity_ = false;
    wchar_t cityEditBuf_[64]{};
    bool isLightTheme_ = false;
    bool cachedSysLightTheme_ = false;
    int cachedDwmDark_ = -1;  // -1 unset, 0 light, 1 dark

    // Native-Hz Spring & Easing Animation State (zero heap allocations)
    float animClock_ = 0.0f;
    float openAnim_ = 0.0f;           // 0 -> 1 cubic/spring fade + subtle rise
    float tabIndicatorPos_ = 0.0f;    // Continuous [0..3] liquid sliding tab pill
    float tabSlideOffset_ = 0.0f;     // Horizontal slide offset on tab switch
    float tabFadeAlpha_ = 1.0f;       // Crossfade alpha on tab switch
    float accentR_ = 0.49f;
    float accentG_ = 0.83f;
    float accentB_ = 0.99f;
    float moodTopR_ = 0.12f;
    float moodTopG_ = 0.17f;
    float moodTopB_ = 0.25f;
    std::array<float, 32> toggleAnim_{};
    std::array<float, 17> sliderVisual_{};
    std::array<float, 11> sliderHoverAnim_{};
    std::array<HeaderParticle, 24> headerParticles_{};
    float audioUiLevel_ = 0.0f;
    float audioUiBeat_ = 0.0f;
    bool audioUiSignal_ = false;
    bool animInitialized_ = false;
    float sceneToastTimer_ = 0.0f;
    int sceneToastKind_ = 0;  // 0=none, 1=copied, 2=applied, 3=invalid

    // DirectWrite (Segoe UI Variable on Win11, graceful fallback to Segoe UI on Win10)
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IDWriteTextFormat> fmtHero_;
    ComPtr<IDWriteTextFormat> fmtFocusClock_;
    ComPtr<IDWriteTextFormat> fmtSection_;
    ComPtr<IDWriteTextFormat> fmtBody_;
    ComPtr<IDWriteTextFormat> fmtBodyMed_;
    ComPtr<IDWriteTextFormat> fmtCenter_;
    ComPtr<IDWriteTextFormat> fmtRight_;
    ComPtr<IDWriteTextFormat> fmtCaption_;

    ComPtr<ID2D1HwndRenderTarget> renderTarget_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1LinearGradientBrush> heroGradBrush_;
    float heroGradR_ = -1.0f;
    float heroGradG_ = -1.0f;
    float heroGradB_ = -1.0f;
};

}  // namespace rime
