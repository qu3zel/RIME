#include "overlay.h"

#include <dwmapi.h>
#include <dxgi1_3.h>
#include <windowsx.h>
#include <algorithm>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace rime {

namespace {
constexpr wchar_t kOverlayClassName[] = L"RimeDesktopOverlayWindowClass";
constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpDoNotRound = 1;
}  // namespace

OverlayWindow::~OverlayWindow() noexcept {
    Shutdown();
}

VirtualScreenBounds OverlayWindow::QueryVirtualScreenBounds() noexcept {
    VirtualScreenBounds b{};
    b.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    b.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    b.width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    b.height = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    if (b.width <= 0 || b.height <= 0) {
        b.left = 0;
        b.top = 0;
        b.width = std::max(1, GetSystemMetrics(SM_CXSCREEN));
        b.height = std::max(1, GetSystemMetrics(SM_CYSCREEN));
    }

    // Clamp safely within Direct3D 11 maximum texture dimensions (16384x16384).
    b.width = std::clamp(b.width, 1, static_cast<int>(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION));
    b.height = std::clamp(b.height, 1, static_cast<int>(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION));
    return b;
}

bool OverlayWindow::Initialize(HINSTANCE hInstance) {
    hInstance_ = hInstance;

    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    qpcFreq_ = freq.QuadPart;
    QueryNativeRefreshTiming();

    HANDLE timer = CreateWaitableTimerExW(
        nullptr,
        nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!timer) {
        timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }
    frameTimer_.Reset(timer);

    screenBounds_ = QueryVirtualScreenBounds();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_NOCLOSE;
    wc.lpfnWndProc = &OverlayWindow::StaticWndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kOverlayClassName;

    windowClassAtom_ = RegisterClassExW(&wc);
    if (windowClassAtom_ == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    // WS_EX_NOREDIRECTIONBITMAP avoids allocating an unused GDI redirection surface while
    // DirectComposition provides per-pixel premultiplied alpha. WS_EX_LAYERED | WS_EX_TRANSPARENT
    // ensures Win32 hit-testing passes all mouse/touch input cleanly through the overlay.
    const DWORD exStyle = WS_EX_NOREDIRECTIONBITMAP |
                          WS_EX_LAYERED |
                          WS_EX_TRANSPARENT |
                          WS_EX_TOPMOST |
                          WS_EX_TOOLWINDOW |
                          WS_EX_NOACTIVATE;

    hwnd_ = CreateWindowExW(
        exStyle,
        kOverlayClassName,
        L"Rime Weather Overlay",
        WS_POPUP,
        screenBounds_.left,
        screenBounds_.top,
        screenBounds_.width,
        screenBounds_.height,
        nullptr,
        nullptr,
        hInstance_,
        this);

    if (!hwnd_) {
        return false;
    }

    // Prevent DWM transitions or Windows 11 rounded-corner outlines on the full-screen popup.
    const BOOL disableTransitions = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_TRANSITIONS_FORCEDISABLED, &disableTransitions, sizeof(disableTransitions));
    const DWORD cornerPref = kDwmwcpDoNotRound;
    DwmSetWindowAttribute(hwnd_, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    if (!CreateDeviceIndependentResources() || !CreateDeviceResources()) {
        Shutdown();
        return false;
    }

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    return true;
}

void OverlayWindow::Shutdown() noexcept {
    ReleaseDeviceResources();
    d2dFactory_.Reset();
    frameTimer_.Reset();

    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (windowClassAtom_ != 0 && hInstance_) {
        UnregisterClassW(kOverlayClassName, hInstance_);
        windowClassAtom_ = 0;
    }
}

bool OverlayWindow::CreateDeviceIndependentResources() noexcept {
    D2D1_FACTORY_OPTIONS options{};
    options.debugLevel = D2D1_DEBUG_LEVEL_NONE;

    const HRESULT hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        __uuidof(ID2D1Factory1),
        &options,
        reinterpret_cast<void**>(d2dFactory_.ReleaseAndGetAddressOf()));
    return SUCCEEDED(hr);
}

bool OverlayWindow::CreateDeviceResources() noexcept {
    ReleaseDeviceResources();

    const UINT creationFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;
    static constexpr D3D_FEATURE_LEVEL kFeatureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    D3D_FEATURE_LEVEL createdLevel = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        creationFlags,
        kFeatureLevels,
        static_cast<UINT>(std::size(kFeatureLevels)),
        D3D11_SDK_VERSION,
        d3dDevice_.ReleaseAndGetAddressOf(),
        &createdLevel,
        d3dContext_.ReleaseAndGetAddressOf());

    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            creationFlags,
            kFeatureLevels,
            static_cast<UINT>(std::size(kFeatureLevels)),
            D3D11_SDK_VERSION,
            d3dDevice_.ReleaseAndGetAddressOf(),
            &createdLevel,
            d3dContext_.ReleaseAndGetAddressOf());
        if (FAILED(hr)) {
            return false;
        }
    }

    auto fail = [this]() noexcept -> bool {
        ReleaseDeviceResources();
        return false;
    };

    if (FAILED(d3dDevice_.As(&dxgiDevice_))) {
        return fail();
    }

    // Minimize queued frames to reduce memory footprint and composition latency.
    dxgiDevice_->SetMaximumFrameLatency(1);

    if (FAILED(d2dFactory_->CreateDevice(dxgiDevice_.Get(), d2dDevice_.ReleaseAndGetAddressOf()))) {
        return fail();
    }

    if (FAILED(d2dDevice_->CreateDeviceContext(
            D2D1_DEVICE_CONTEXT_OPTIONS_NONE,
            d2dContext_.ReleaseAndGetAddressOf()))) {
        return fail();
    }

    // 1 DIP == 1 physical pixel since the process is Per-Monitor DPI Aware V2.
    d2dContext_->SetDpi(96.0f, 96.0f);
    d2dContext_->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
    d2dContext_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    ComPtr<IDXGIAdapter> dxgiAdapter;
    if (FAILED(dxgiDevice_->GetAdapter(dxgiAdapter.ReleaseAndGetAddressOf()))) {
        return fail();
    }

    ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(dxgiAdapter->GetParent(
            __uuidof(IDXGIFactory2),
            reinterpret_cast<void**>(dxgiFactory.ReleaseAndGetAddressOf())))) {
        return fail();
    }

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = static_cast<UINT>(screenBounds_.width);
    scDesc.Height = static_cast<UINT>(screenBounds_.height);
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.Stereo = FALSE;
    scDesc.SampleDesc.Count = 1;
    scDesc.SampleDesc.Quality = 0;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    scDesc.Flags = 0;

    hr = dxgiFactory->CreateSwapChainForComposition(
        d3dDevice_.Get(),
        &scDesc,
        nullptr,
        swapChain_.ReleaseAndGetAddressOf());
    if (FAILED(hr)) {
        return fail();
    }

    if (!CreateSwapChainTargetBitmap()) {
        return fail();
    }

    hr = DCompositionCreateDevice(
        dxgiDevice_.Get(),
        __uuidof(IDCompositionDevice),
        reinterpret_cast<void**>(dcompDevice_.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
        return fail();
    }

    if (FAILED(dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, dcompTarget_.ReleaseAndGetAddressOf()))) {
        return fail();
    }

    if (FAILED(dcompDevice_->CreateVisual(dcompVisual_.ReleaseAndGetAddressOf()))) {
        return fail();
    }

    if (FAILED(dcompVisual_->SetContent(swapChain_.Get()))) {
        return fail();
    }

    if (FAILED(dcompTarget_->SetRoot(dcompVisual_.Get()))) {
        return fail();
    }

    if (FAILED(dcompDevice_->Commit())) {
        return fail();
    }

    ++deviceGeneration_;
    return true;
}

bool OverlayWindow::CreateSwapChainTargetBitmap() noexcept {
    if (!swapChain_ || !d2dContext_) {
        return false;
    }

    ComPtr<IDXGISurface> backBuffer;
    const HRESULT hr = swapChain_->GetBuffer(
        0,
        __uuidof(IDXGISurface),
        reinterpret_cast<void**>(backBuffer.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
        return false;
    }

    D2D1_BITMAP_PROPERTIES1 props{};
    props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;
    props.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;

    if (FAILED(d2dContext_->CreateBitmapFromDxgiSurface(
            backBuffer.Get(),
            &props,
            targetBitmap_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    d2dContext_->SetTarget(targetBitmap_.Get());
    return true;
}

bool OverlayWindow::ResizeSwapChainBuffers() noexcept {
    if (!swapChain_ || !d2dContext_) {
        return CreateDeviceResources();
    }

    d2dContext_->SetTarget(nullptr);
    targetBitmap_.Reset();

    const HRESULT hr = swapChain_->ResizeBuffers(
        2,
        static_cast<UINT>(screenBounds_.width),
        static_cast<UINT>(screenBounds_.height),
        DXGI_FORMAT_B8G8R8A8_UNORM,
        0);

    if (FAILED(hr)) {
        return CreateDeviceResources();
    }

    if (!CreateSwapChainTargetBitmap()) {
        return CreateDeviceResources();
    }

    if (dcompDevice_) {
        dcompDevice_->Commit();
    }
    TrimDxgiMemory();
    return true;
}

void OverlayWindow::ReleaseDeviceResources() noexcept {
    if (d2dContext_) {
        d2dContext_->SetTarget(nullptr);
    }
    if (dcompTarget_) {
        dcompTarget_->SetRoot(nullptr);
    }
    if (dcompVisual_) {
        dcompVisual_->SetContent(nullptr);
    }
    dcompVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    targetBitmap_.Reset();
    d2dContext_.Reset();
    d2dDevice_.Reset();
    swapChain_.Reset();
    dxgiDevice_.Reset();
    d3dContext_.Reset();
    d3dDevice_.Reset();
}

bool OverlayWindow::HandlePendingDisplayChanges() {
    if (!displayChangePending_ && !workAreaChangePending_) {
        return false;
    }
    const bool workAreaChanged = workAreaChangePending_;
    displayChangePending_ = false;
    workAreaChangePending_ = false;

    const VirtualScreenBounds updated = QueryVirtualScreenBounds();
    const bool sizeChanged = (updated.width != screenBounds_.width || updated.height != screenBounds_.height);
    const bool posChanged = (updated.left != screenBounds_.left || updated.top != screenBounds_.top);
    screenBounds_ = updated;
    QueryNativeRefreshTiming();

    if (hwnd_ && (sizeChanged || posChanged)) {
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            screenBounds_.left,
            screenBounds_.top,
            screenBounds_.width,
            screenBounds_.height,
            SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    if (sizeChanged) {
        ResizeSwapChainBuffers();
    }
    return sizeChanged || posChanged || workAreaChanged;
}

void OverlayWindow::EnsureTopmost() noexcept {
    if (hwnd_) {
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
    }
}

void OverlayWindow::PlaceBelow(HWND flyout) noexcept {
    if (hwnd_ && flyout) {
        SetWindowPos(hwnd_, flyout, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
    }
}

bool OverlayWindow::SetExcludeFromCapture(bool exclude) noexcept {
    excludeFromCapture_ = exclude;
    if (!hwnd_) {
        return false;
    }
    const DWORD affinity = exclude ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    return SetWindowDisplayAffinity(hwnd_, affinity) != FALSE;
}

void OverlayWindow::SetInteractiveZenMode(bool zenActive) noexcept {
    if (zenActive == zenInteractive_) {
        return;
    }
    zenInteractive_ = zenActive;
    zenEscapeQueued_ = false;
    zenSpaceQueued_ = false;
    zenClickQueued_ = false;
    if (!hwnd_) {
        return;
    }

    if (zenActive) {
        const HWND curFg = GetForegroundWindow();
        prevForegroundHwnd_ = (curFg && curFg != hwnd_) ? curFg : nullptr;
        const DWORD zenEx = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, static_cast<LONG_PTR>(zenEx));
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            screenBounds_.left,
            screenBounds_.top,
            screenBounds_.width,
            screenBounds_.height,
            SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
        SetFocus(hwnd_);
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        zenLastMouseMoveQpc_ = now.QuadPart;
        POINT pt{};
        if (GetCursorPos(&pt)) {
            zenCursorX_ = pt.x - screenBounds_.left;
            zenCursorY_ = pt.y - screenBounds_.top;
        }
    } else {
        const DWORD normalEx = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                               WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, static_cast<LONG_PTR>(normalEx));
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        // Relinquish foreground activation so transparent click-through overlay never traps keyboard input!
        if (GetForegroundWindow() == hwnd_) {
            if (prevForegroundHwnd_ && IsWindow(prevForegroundHwnd_) && IsWindowVisible(prevForegroundHwnd_)) {
                SetForegroundWindow(prevForegroundHwnd_);
            } else if (HWND shell = GetShellWindow()) {
                SetForegroundWindow(shell);
            }
        }
        prevForegroundHwnd_ = nullptr;
    }
}

bool OverlayWindow::ConsumeZenEscape() noexcept {
    const bool v = zenEscapeQueued_;
    zenEscapeQueued_ = false;
    return v;
}

bool OverlayWindow::ConsumeZenSpace() noexcept {
    const bool v = zenSpaceQueued_;
    zenSpaceQueued_ = false;
    return v;
}

bool OverlayWindow::ConsumeZenClick(int* outLocalX, int* outLocalY) noexcept {
    if (!zenClickQueued_) {
        return false;
    }
    zenClickQueued_ = false;
    if (outLocalX) *outLocalX = zenClickX_;
    if (outLocalY) *outLocalY = zenClickY_;
    return true;
}

void OverlayWindow::GetZenCursor(int* outLocalX, int* outLocalY, float* outIdleSec) const noexcept {
    if (outLocalX) *outLocalX = zenCursorX_;
    if (outLocalY) *outLocalY = zenCursorY_;
    if (outIdleSec) {
        if (qpcFreq_ > 0 && zenLastMouseMoveQpc_ > 0) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            *outIdleSec = static_cast<float>(std::max<int64_t>(0, now.QuadPart - zenLastMouseMoveQpc_)) /
                          static_cast<float>(qpcFreq_);
        } else {
            *outIdleSec = 99.0f;
        }
    }
}

bool OverlayWindow::BeginFrame() {
    if (!d2dContext_) {
        // Throttle device recreation during transient GPU driver TDR / sleep-wake transitions (250 ms backoff).
        if (qpcFreq_ > 0 && lastDeviceRetryQpc_ > 0) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            if ((now.QuadPart - lastDeviceRetryQpc_) < (qpcFreq_ / 4)) {
                return false;
            }
        }
        LARGE_INTEGER attemptQpc{};
        QueryPerformanceCounter(&attemptQpc);
        lastDeviceRetryQpc_ = attemptQpc.QuadPart;
        if (!CreateDeviceResources()) {
            return false;
        }
        lastDeviceRetryQpc_ = 0;
    }

    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    return true;
}

bool OverlayWindow::EndFrame() {
    if (!d2dContext_) {
        return false;
    }

    auto isDeviceLostHr = [](HRESULT hr) noexcept -> bool {
        return hr == D2DERR_RECREATE_TARGET ||
               hr == DXGI_ERROR_DEVICE_REMOVED ||
               hr == DXGI_ERROR_DEVICE_RESET ||
               hr == DXGI_ERROR_DEVICE_HUNG;
    };

    auto recoverDevice = [&]() noexcept -> bool {
        ReleaseDeviceResources();
        LARGE_INTEGER attemptQpc{};
        QueryPerformanceCounter(&attemptQpc);
        lastDeviceRetryQpc_ = attemptQpc.QuadPart;
        if (CreateDeviceResources()) {
            lastDeviceRetryQpc_ = 0;
            return true;
        }
        return false;
    };

    HRESULT hr = d2dContext_->EndDraw();
    if (isDeviceLostHr(hr)) {
        return recoverDevice();
    }
    if (!swapChain_) {
        return recoverDevice();
    }

    // Present immediately on our high-resolution QPC schedule locked to the monitor's exact refresh period.
    // Avoids DirectComposition Present1(1, 0) queue jitter on 144Hz/165Hz/240Hz displays.
    DXGI_PRESENT_PARAMETERS presentParams{};
    hr = swapChain_->Present1(0, 0, &presentParams);

    if (isDeviceLostHr(hr)) {
        return recoverDevice();
    }
    return SUCCEEDED(hr);
}

void OverlayWindow::ClearAndHaltForPause() noexcept {
    if (frameTimer_) {
        CancelWaitableTimer(frameTimer_.Get());
    }
    nextFrameQpc_ = 0;

    if (BeginFrame()) {
        EndFrame();
    }
    if (dcompDevice_) {
        dcompDevice_->Commit();
    }
    TrimDxgiMemory();
}

void OverlayWindow::TrimDxgiMemory() noexcept {
    if (!dxgiDevice_) {
        return;
    }
    ComPtr<IDXGIDevice3> dxgiDevice3;
    if (SUCCEEDED(dxgiDevice_.As(&dxgiDevice3)) && dxgiDevice3) {
        dxgiDevice3->Trim();
    }
}

void OverlayWindow::QueryNativeRefreshTiming() noexcept {
    double bestHz = 60.0;
    int64_t dwmPeriodQpc = 0;

    DWM_TIMING_INFO timing{};
    timing.cbSize = sizeof(timing);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &timing))) {
        if (timing.rateRefresh.uiDenominator > 0 && timing.rateRefresh.uiNumerator > 0) {
            const double dwmHz = static_cast<double>(timing.rateRefresh.uiNumerator) /
                                 static_cast<double>(timing.rateRefresh.uiDenominator);
            if (dwmHz >= 30.0 && dwmHz <= 360.0) {
                bestHz = dwmHz;
            }
        }
        if (timing.qpcRefreshPeriod > 0 && qpcFreq_ > 0) {
            const double periodHz = static_cast<double>(qpcFreq_) / static_cast<double>(timing.qpcRefreshPeriod);
            if (periodHz >= 30.0 && periodHz <= 360.0) {
                dwmPeriodQpc = static_cast<int64_t>(timing.qpcRefreshPeriod);
                bestHz = periodHz;
            }
        }
    }

    // Also inspect primary display mode frequency as a sanity/fallback check.
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmDisplayFrequency >= 30u && dm.dmDisplayFrequency <= 360u) {
        if (dwmPeriodQpc <= 0) {
            bestHz = static_cast<double>(dm.dmDisplayFrequency);
        }
    }

    nativeRefreshHz_ = static_cast<uint32_t>(std::clamp(static_cast<int>(bestHz + 0.5), 30, 360));
    if (dwmPeriodQpc > 0) {
        nativeRefreshPeriodQpc_ = dwmPeriodQpc;
    } else if (qpcFreq_ > 0) {
        nativeRefreshPeriodQpc_ = std::max<int64_t>(1, qpcFreq_ / static_cast<int64_t>(nativeRefreshHz_));
    } else {
        nativeRefreshPeriodQpc_ = 0;
    }
}

void OverlayWindow::SetFramePacing(FramePacingMode mode) noexcept {
    pacingMode_ = mode;
    nextFrameQpc_ = 0;
}

bool OverlayWindow::IsFrameDue(int64_t nowQpc) noexcept {
    if (qpcFreq_ <= 0) {
        return true;
    }

    int64_t intervalQpc = 0;
    if (pacingMode_ == FramePacingMode::Native) {
        intervalQpc = (nativeRefreshPeriodQpc_ > 0)
                          ? nativeRefreshPeriodQpc_
                          : std::max<int64_t>(1, qpcFreq_ / static_cast<int64_t>(std::max<uint32_t>(30u, nativeRefreshHz_)));
    } else {
        const uint32_t targetFps = (pacingMode_ == FramePacingMode::Fps30) ? 30u : 60u;
        intervalQpc = std::max<int64_t>(1, qpcFreq_ / static_cast<int64_t>(targetFps));
    }

    if (nextFrameQpc_ <= 0) {
        nextFrameQpc_ = nowQpc + intervalQpc;
        return true;
    }

    if (nowQpc < nextFrameQpc_) {
        return false;
    }

    nextFrameQpc_ += intervalQpc;
    // Prevent burst catch-up if system slept or paused, while preserving steady phase otherwise.
    if (nextFrameQpc_ <= nowQpc) {
        nextFrameQpc_ = nowQpc + intervalQpc;
    }
    return true;
}

HANDLE OverlayWindow::ArmWaitTimerForNextFrame(int64_t nowQpc, bool boostToNativeHz, bool pausedOverlay) noexcept {
    if (!frameTimer_ || qpcFreq_ <= 0) {
        return nullptr;
    }

    const int64_t nativeInterval = (nativeRefreshPeriodQpc_ > 0)
                                       ? nativeRefreshPeriodQpc_
                                       : std::max<int64_t>(1, qpcFreq_ / static_cast<int64_t>(std::max<uint32_t>(30u, nativeRefreshHz_)));

    int64_t remainingQpc = nativeInterval;
    if (!pausedOverlay) {
        int64_t overlayInterval = nativeInterval;
        if (pacingMode_ != FramePacingMode::Native) {
            const uint32_t targetFps = (pacingMode_ == FramePacingMode::Fps30) ? 30u : 60u;
            overlayInterval = std::max<int64_t>(1, qpcFreq_ / static_cast<int64_t>(targetFps));
        }

        if (nextFrameQpc_ <= 0) {
            nextFrameQpc_ = nowQpc + overlayInterval;
        }

        remainingQpc = std::max<int64_t>(0, nextFrameQpc_ - nowQpc);
        // When the Settings Flyout is actively animating (spring transitions / live header preview),
        // wake at the user's exact Native Hz even if the desktop overlay is capped to 30/60 FPS!
        if (boostToNativeHz && remainingQpc > nativeInterval) {
            remainingQpc = nativeInterval;
        }
    }

    // Relative WaitableTimer due time in negative 100-nanosecond intervals.
    const int64_t dueTime100ns = -((remainingQpc * 10000000LL) / qpcFreq_);

    LARGE_INTEGER due{};
    due.QuadPart = std::min<int64_t>(-1000LL, dueTime100ns);
    SetWaitableTimer(frameTimer_.Get(), &due, 0, nullptr, nullptr, FALSE);
    return frameTimer_.Get();
}

LRESULT CALLBACK OverlayWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    OverlayWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<OverlayWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OverlayWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    switch (msg) {
        case WM_NCHITTEST:
            return zenInteractive_ ? HTCLIENT : HTTRANSPARENT;

        case WM_MOUSEACTIVATE:
            return zenInteractive_ ? MA_ACTIVATE : MA_NOACTIVATE;

        case WM_MOUSEMOVE:
            if (zenInteractive_) {
                const int nx = GET_X_LPARAM(lParam);
                const int ny = GET_Y_LPARAM(lParam);
                if (std::abs(nx - zenCursorX_) > 2 || std::abs(ny - zenCursorY_) > 2) {
                    zenCursorX_ = nx;
                    zenCursorY_ = ny;
                    LARGE_INTEGER now{};
                    QueryPerformanceCounter(&now);
                    zenLastMouseMoveQpc_ = now.QuadPart;
                }
                return 0;
            }
            break;

        case WM_LBUTTONDOWN:
            if (zenInteractive_) {
                zenClickX_ = GET_X_LPARAM(lParam);
                zenClickY_ = GET_Y_LPARAM(lParam);
                zenCursorX_ = zenClickX_;
                zenCursorY_ = zenClickY_;
                LARGE_INTEGER now{};
                QueryPerformanceCounter(&now);
                zenLastMouseMoveQpc_ = now.QuadPart;
                zenClickQueued_ = true;
                return 0;
            }
            break;

        case WM_KEYDOWN:
            if (zenInteractive_) {
                if (wParam == VK_ESCAPE) {
                    zenEscapeQueued_ = true;
                    return 0;
                }
                if (wParam == VK_SPACE) {
                    zenSpaceQueued_ = true;
                    return 0;
                }
            }
            break;

        case WM_ACTIVATE:
            if (zenInteractive_ && LOWORD(wParam) == WA_INACTIVE) {
                // User pressed Alt+Tab or Win key -> cleanly exit Zen Fullscreen so they are never trapped!
                zenEscapeQueued_ = true;
                return 0;
            }
            break;

        case WM_SETCURSOR:
            if (zenInteractive_ && LOWORD(lParam) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_ERASEBKGND:
            return 1;

        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            displayChangePending_ = true;
            return 0;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                displayChangePending_ = true;
                nextFrameQpc_ = 0;
            }
            break;

        case WM_SETTINGCHANGE:
            if (wParam == SPI_SETWORKAREA) {
                workAreaChangePending_ = true;
            } else if (wParam == SPI_SETDESKWALLPAPER) {
                wallpaperChangePending_ = true;
            }
            break;

        case WM_CLOSE:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

}  // namespace rime
