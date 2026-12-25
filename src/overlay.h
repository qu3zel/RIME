#pragma once

#include "types.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>

namespace rime {

class OverlayWindow {
public:
    OverlayWindow() noexcept = default;
    ~OverlayWindow() noexcept;

    OverlayWindow(const OverlayWindow&) = delete;
    OverlayWindow& operator=(const OverlayWindow&) = delete;

    bool Initialize(HINSTANCE hInstance);
    void Shutdown() noexcept;

    // Begins a Direct2D frame and clears to transparent premultiplied black.
    // Returns false if rendering cannot proceed this frame (e.g. transient device recovery).
    bool BeginFrame();

    // Ends Direct2D drawing and presents the swap chain. Automatically recovers from device loss.
    bool EndFrame();

    // Clears the DirectComposition swap chain to fully transparent and halts the frame timer.
    void ClearAndHaltForPause() noexcept;

    // Releases temporary DXGI/D3D11 driver staging buffers from the process working set.
    void TrimDxgiMemory() noexcept;

    // Re-evaluates virtual screen metrics if display resolution or DPI changed.
    bool HandlePendingDisplayChanges();

    // Returns true once when Windows broadcasts SPI_SETDESKWALLPAPER so adaptive palette & Zen wallpaper refresh instantly.
    bool ConsumeWallpaperChange() noexcept {
        const bool v = wallpaperChangePending_;
        wallpaperChangePending_ = false;
        return v;
    }

    // Keeps the overlay above other windows without stealing focus.
    void EnsureTopmost() noexcept;
    void PlaceBelow(HWND flyout) noexcept;

    // Excludes the overlay from screenshots and screen-sharing (Discord/Zoom/OBS/Teams) on Windows 10 2004+.
    bool SetExcludeFromCapture(bool exclude) noexcept;

    // Zen Fullscreen Pomodoro immersion: temporarily makes the topmost overlay interactive
    // (accepting Esc, Space, hover & clicks on the ghost dock) without touching Windows taskbar/icons.
    void SetInteractiveZenMode(bool zenActive) noexcept;
    bool ConsumeZenEscape() noexcept;
    bool ConsumeZenSpace() noexcept;
    bool ConsumeZenClick(int* outLocalX, int* outLocalY) noexcept;
    void GetZenCursor(int* outLocalX, int* outLocalY, float* outIdleSec) const noexcept;

    // Frame pacing via high-resolution waitable timer synced to Native monitor refresh rate.
    void SetFramePacing(FramePacingMode mode) noexcept;
    bool IsFrameDue(int64_t nowQpc) noexcept;
    HANDLE ArmWaitTimerForNextFrame(int64_t nowQpc, bool boostToNativeHz = false, bool pausedOverlay = false) noexcept;

    // Detected hardware display refresh rate (e.g. 60, 120, 144, 165, 240, 360 Hz).
    uint32_t GetNativeRefreshHz() const noexcept { return nativeRefreshHz_; }
    int64_t GetNativeRefreshPeriodQpc() const noexcept { return nativeRefreshPeriodQpc_; }
    uint32_t GetTargetFrameMs() const noexcept {
        if (pacingMode_ == FramePacingMode::Fps30) return 34u;
        if (pacingMode_ == FramePacingMode::Fps60) return 17u;
        return std::max<uint32_t>(4u, (1000u + nativeRefreshHz_ - 1u) / std::max<uint32_t>(30u, nativeRefreshHz_));
    }

    HWND GetHwnd() const noexcept { return hwnd_; }
    ID2D1Factory1* GetD2DFactory() const noexcept { return d2dFactory_.Get(); }
    ID2D1DeviceContext* GetD2DContext() const noexcept { return d2dContext_.Get(); }
    const VirtualScreenBounds& GetBounds() const noexcept { return screenBounds_; }

    // Increments whenever the D3D/D2D device is created or recreated after device loss.
    uint32_t GetDeviceGeneration() const noexcept { return deviceGeneration_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept;
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept;

    static VirtualScreenBounds QueryVirtualScreenBounds() noexcept;

    bool CreateDeviceIndependentResources() noexcept;
    bool CreateDeviceResources() noexcept;
    bool CreateSwapChainTargetBitmap() noexcept;
    bool ResizeSwapChainBuffers() noexcept;
    void ReleaseDeviceResources() noexcept;
    void QueryNativeRefreshTiming() noexcept;

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    ATOM windowClassAtom_ = 0;

    VirtualScreenBounds screenBounds_{};
    bool displayChangePending_ = false;
    bool workAreaChangePending_ = false;
    bool wallpaperChangePending_ = false;
    bool excludeFromCapture_ = false;
    int64_t lastDeviceRetryQpc_ = 0;

    ComPtr<ID2D1Factory1> d2dFactory_;
    ComPtr<ID3D11Device> d3dDevice_;
    ComPtr<ID3D11DeviceContext> d3dContext_;
    ComPtr<IDXGIDevice1> dxgiDevice_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID2D1Device> d2dDevice_;
    ComPtr<ID2D1DeviceContext> d2dContext_;
    ComPtr<ID2D1Bitmap1> targetBitmap_;
    ComPtr<IDCompositionDevice> dcompDevice_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> dcompVisual_;

    uint32_t deviceGeneration_ = 0;

    FramePacingMode pacingMode_ = FramePacingMode::Native;
    UniqueHandle frameTimer_;
    int64_t qpcFreq_ = 0;
    int64_t nextFrameQpc_ = 0;
    uint32_t nativeRefreshHz_ = 60;
    int64_t nativeRefreshPeriodQpc_ = 0;

    // Zen Fullscreen interactive state (zero overhead when false)
    bool zenInteractive_ = false;
    HWND prevForegroundHwnd_ = nullptr;
    bool zenEscapeQueued_ = false;
    bool zenSpaceQueued_ = false;
    bool zenClickQueued_ = false;
    int zenClickX_ = 0;
    int zenClickY_ = 0;
    int zenCursorX_ = -1000;
    int zenCursorY_ = -1000;
    int64_t zenLastMouseMoveQpc_ = 0;
};

}  // namespace rime
