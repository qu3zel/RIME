#include "audio_reactor.h"
#include "config.h"
#include "live_weather.h"
#include "overlay.h"
#include "tray_ui.h"
#include "types.h"
#include "weather_engine.h"
#include "window_tracker.h"

#include <algorithm>
#include <memory>

namespace rime {

namespace {
constexpr wchar_t kMutexNameGlobal[] = L"Global\\RimeDesktopWeatherMutex";
constexpr wchar_t kMutexNameLocal[] = L"Local\\RimeDesktopWeatherMutex";
}  // namespace

class RimeApplication final : public ITrayUIHost {
public:
    RimeApplication() noexcept = default;
    ~RimeApplication() noexcept override { Shutdown(); }

    RimeApplication(const RimeApplication&) = delete;
    RimeApplication& operator=(const RimeApplication&) = delete;

    bool Initialize(HINSTANCE hInstance) {
        hInstance_ = hInstance;

        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        qpcFreq_ = freq.QuadPart;

        // Load %LOCALAPPDATA%\Rime\rime.ini settings (if present); otherwise initialize default
        // HeavySnow preset and write initial config into LocalAppData (keeping exe folder clean).
        ApplyPresetToSettings(PresetId::HeavySnow, settings_);
        if (!config_.Load(settings_)) {
            config_.SaveImmediate(settings_);
        }
        // Start in Desktop-Wide mode if Target Window Mode was saved without a live runtime HWND.
        if (settings_.targetMode == TargetMode::SingleWindow && settings_.targetWindow == nullptr) {
            settings_.targetMode = TargetMode::DesktopWide;
        }

        if (!overlay_.Initialize(hInstance_)) {
            return false;
        }
        overlay_.SetFramePacing(settings_.fpsCap);
        overlay_.SetExcludeFromCapture(settings_.hideInCapture);

        if (!trayUi_.Initialize(hInstance_, overlay_.GetD2DFactory(), this)) {
            Shutdown();
            return false;
        }

        if (!tracker_.Initialize(overlay_.GetHwnd(), trayUi_.GetTrayHwnd())) {
            Shutdown();
            return false;
        }
        tracker_.SetSettingsHwnd(trayUi_.GetFlyoutHwnd());

        engine_.ApplySettings(settings_);
        engine_.Initialize(overlay_.GetBounds());
        RECT primaryWork{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &primaryWork, 0)) {
            engine_.SetPrimaryWorkArea(primaryWork);
        }
        audioReactor_.SetEnabled(settings_.audioReactive);
        liveWeather_.SetEnabled(settings_.liveWeather, settings_.weatherCity);

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        lastFrameQpc_ = now.QuadPart;
        if (tracker_.Update(now.QuadPart, qpcFreq_, overlay_.GetBounds(), true)) {
            engine_.SyncSurfaces(
                tracker_.GetSurfaces(),
                tracker_.GetSurfaceCount(),
                tracker_.GetDiffs(),
                tracker_.GetDiffCount(),
                1.0f / 60.0f);
            tracker_.ClearDiffs();
        }

        return true;
    }

    int Run() {
        MSG msg{};

        while (running_) {
            // Bound per-iteration message draining so high-rate mouse movement over the Settings Flyout
            // can never starve scheduled 60 FPS overlay simulation & rendering!
            int msgBudget = 64;
            while (msgBudget-- > 0 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    running_ = false;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            if (!running_) {
                break;
            }

            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);

            // Flush debounced rime.ini writes (500 ms after last slider adjustment).
            config_.FlushIfDue(now.QuadPart, qpcFreq_);

            // Evaluate Fullscreen Auto-Pause when enabled and not manually paused.
            const bool prevAutoPaused = fullscreenAutoPaused_;
            if (settings_.autoPauseFullscreen && !settings_.manualPaused) {
                fullscreenAutoPaused_ = tracker_.IsFullscreenAppActive(now.QuadPart, qpcFreq_, forceFullscreenReeval_);
            } else {
                fullscreenAutoPaused_ = false;
            }
            forceFullscreenReeval_ = false;

            // Evaluate Laptop Battery Auto-Throttle / Power Saver every 4 seconds.
            UpdateBatteryPowerState(now.QuadPart);

            // Apply fresh asynchronous Live Weather snapshots on the main thread.
            if (settings_.liveWeather) {
                LiveWeatherSnapshot snap{};
                if (liveWeather_.ConsumePendingSnapshot(&snap) && snap.valid) {
                    ApplyPresetToSettings(snap.preset, settings_);
                    settings_.kind = snap.kind;
                    settings_.particleCount = snap.particleCount;
                    settings_.fallSpeed = snap.fallSpeed;
                    settings_.windDirection = snap.windDirection;
                    settings_.gustiness = snap.gustiness;
                    settings_.stormLightning = snap.stormLightning;
                    settings_.ClampRanges();
                    engine_.ApplySettings(settings_);
                    trayUi_.RequestFlyoutRedraw();
                }
            }

            if (prevAutoPaused != fullscreenAutoPaused_) {
                trayUi_.RequestFlyoutRedraw();
            }

            const bool effectivelyPaused = settings_.manualPaused || fullscreenAutoPaused_ || batteryEcoPaused_;

            if (effectivelyPaused) {
                if (!overlayClearedForPause_) {
                    // Clear DirectComposition swap chain to 100% transparent, halt frame timer,
                    // AND suspend WASAPI audio capture for true 0% CPU / 0% GPU during fullscreen games or pause!
                    overlay_.ClearAndHaltForPause();
                    if (audioReactor_.IsEnabled()) {
                        audioReactor_.SetEnabled(false);
                        engine_.SetAudioFrame(AudioFrameData{});
                    }
                    overlayClearedForPause_ = true;
                }

                // Zero-overhead sleep: 0% GPU, ~0% CPU.
                if (fullscreenAutoPaused_ && !settings_.manualPaused) {
                    MsgWaitForMultipleObjectsEx(0, nullptr, 450, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                } else {
                    MsgWaitForMultipleObjectsEx(0, nullptr, 500, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                }

                LARGE_INTEGER wakeQpc{};
                QueryPerformanceCounter(&wakeQpc);
                lastFrameQpc_ = wakeQpc.QuadPart;
                continue;
            }

            const bool justResumed = overlayClearedForPause_;
            overlayClearedForPause_ = false;
            if (justResumed && settings_.audioReactive && !audioReactor_.IsEnabled()) {
                audioReactor_.SetEnabled(true);
            }

            // Only step & render the weather overlay when the scheduled frame deadline is actually due
            // (prevents UI mouse messages from either over-rendering or drifting nextFrameQpc_ forward!).
            if (justResumed || overlay_.IsFrameDue(now.QuadPart)) {
                float dt = static_cast<float>(now.QuadPart - lastFrameQpc_) / static_cast<float>(qpcFreq_);
                lastFrameQpc_ = now.QuadPart;
                dt = std::clamp(dt, 0.001f, 0.05f);

                const bool displayChanged = overlay_.HandlePendingDisplayChanges();
                if (displayChanged) {
                    RECT primaryWork{};
                    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &primaryWork, 0)) {
                        engine_.SetPrimaryWorkArea(primaryWork);
                    }
                }

                if (tracker_.Update(now.QuadPart, qpcFreq_, overlay_.GetBounds(), displayChanged || justResumed)) {
                    engine_.SyncSurfaces(
                        tracker_.GetSurfaces(),
                        tracker_.GetSurfaceCount(),
                        tracker_.GetDiffs(),
                        tracker_.GetDiffCount(),
                        tracker_.GetLastSnapshotDeltaSec());
                    tracker_.ClearDiffs();
                }

                if (tracker_.ConsumeForegroundChangeFlag()) {
                    overlay_.EnsureTopmost();
                    if (trayUi_.IsFlyoutVisible()) {
                        SetWindowPos(
                            trayUi_.GetFlyoutHwnd(),
                            HWND_TOPMOST,
                            0,
                            0,
                            0,
                            0,
                            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                }

                if (settings_.audioReactive) {
                    AudioFrameData af{};
                    audioReactor_.CopyAudioFrame(&af);
                    engine_.SetAudioFrame(af);
                } else {
                    engine_.SetAudioFrame(AudioFrameData{});
                }

                engine_.Update(dt, overlay_.GetBounds());

                if (overlay_.BeginFrame()) {
                    engine_.Render(
                        overlay_.GetD2DFactory(),
                        overlay_.GetD2DContext(),
                        overlay_.GetDeviceGeneration(),
                        overlay_.GetBounds());
                    overlay_.EndFrame();
                    if (!initialDxgiTrimDone_) {
                        initialDxgiTrimDone_ = true;
                        overlay_.TrimDxgiMemory();
                    }
                }
            }

            // Re-query QPC after rendering so wait timer waits strictly for the remaining slice until next frame.
            LARGE_INTEGER postRenderNow{};
            QueryPerformanceCounter(&postRenderNow);
            HANDLE timerHandle = overlay_.ArmWaitTimerForNextFrame(postRenderNow.QuadPart);
            if (timerHandle) {
                MsgWaitForMultipleObjectsEx(
                    1,
                    &timerHandle,
                    25,
                    QS_ALLINPUT,
                    MWMO_INPUTAVAILABLE);
            } else {
                MsgWaitForMultipleObjectsEx(0, nullptr, 16, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            }
        }

        return 0;
    }

    void Shutdown() noexcept {
        config_.FlushImmediate();
        liveWeather_.Shutdown();
        audioReactor_.Shutdown();
        trayUi_.Shutdown();
        tracker_.Shutdown();
        engine_.ReleaseGpuResources();
        overlay_.Shutdown();
    }

    // -------------------------------------------------------------------------
    // ITrayUIHost implementation
    // -------------------------------------------------------------------------
    const AppSettings& GetAppSettings() const noexcept override {
        return settings_;
    }

    EngineStats GetEngineStats() const noexcept override {
        return engine_.GetStats();
    }

    bool IsFullscreenAutoPaused() const noexcept override {
        return fullscreenAutoPaused_;
    }

    bool IsBatteryThrottled() const noexcept override {
        return batteryThrottled_;
    }

    bool IsBatteryEcoPaused() const noexcept override {
        return batteryEcoPaused_;
    }

    const wchar_t* GetLiveWeatherStatus() const noexcept override {
        if (!settings_.liveWeather) {
            return L"";
        }
        liveWeather_.CopyStatusText(cachedLiveStatus_, std::size(cachedLiveStatus_));
        return cachedLiveStatus_;
    }

    void OnSettingsChanged(const AppSettings& updated, bool immediateSave) noexcept override {
        const FramePacingMode prevFps = settings_.fpsCap;
        const bool prevAutoFs = settings_.autoPauseFullscreen;
        const bool prevHideCapture = settings_.hideInCapture;
        const bool prevBatterySaver = settings_.batterySaver;
        const bool prevAudioReactive = settings_.audioReactive;
        const bool prevLiveWeather = settings_.liveWeather;

        settings_ = updated;
        settings_.ClampRanges();

        if (settings_.audioReactive != prevAudioReactive) {
            const bool allowAudioNow =
                settings_.audioReactive && !overlayClearedForPause_ && !settings_.manualPaused &&
                !fullscreenAutoPaused_ && !batteryEcoPaused_;
            audioReactor_.SetEnabled(allowAudioNow);
            if (!allowAudioNow) {
                engine_.SetAudioFrame(AudioFrameData{});
            }
        }
        if (settings_.liveWeather != prevLiveWeather) {
            liveWeather_.SetEnabled(settings_.liveWeather, settings_.weatherCity);
        }

        if (settings_.batterySaver != prevBatterySaver) {
            forceBatteryReeval_ = true;
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            UpdateBatteryPowerState(now.QuadPart);
        }
        if (settings_.fpsCap != prevFps || settings_.batterySaver != prevBatterySaver) {
            overlay_.SetFramePacing(batteryThrottled_ ? FramePacingMode::Fps30 : settings_.fpsCap);
        }
        if (settings_.autoPauseFullscreen != prevAutoFs) {
            forceFullscreenReeval_ = true;
        }
        if (settings_.hideInCapture != prevHideCapture) {
            overlay_.SetExcludeFromCapture(settings_.hideInCapture);
        }

        engine_.ApplySettings(settings_);

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        if (immediateSave) {
            config_.SaveImmediate(settings_);
        } else {
            config_.ScheduleSave(settings_, now.QuadPart);
        }
    }

    void OnMeltSnowRequested() noexcept override {
        if (settings_.manualPaused || fullscreenAutoPaused_ || batteryEcoPaused_) {
            engine_.ClearSnowImmediate();
            overlay_.ClearAndHaltForPause();
        } else {
            engine_.TriggerSmoothMelt();
        }
    }

    void OnFlyoutClosed() noexcept override {
        overlay_.TrimDxgiMemory();
    }

    void OnExitRequested() noexcept override {
        running_ = false;
        PostQuitMessage(0);
    }

    uint32_t RefreshTargetWindows() noexcept override {
        return tracker_.RefreshSelectableWindows();
    }

    const SelectableWindowEntry* GetTargetWindows(uint32_t* outCount) const noexcept override {
        if (outCount) {
            *outCount = tracker_.GetSelectableWindowCount();
        }
        return tracker_.GetSelectableWindows();
    }

private:
    void UpdateBatteryPowerState(int64_t nowQpc) noexcept {
        if (!forceBatteryReeval_ && qpcFreq_ > 0 && (nowQpc - lastBatteryCheckQpc_) < (qpcFreq_ * 4)) {
            return;
        }
        lastBatteryCheckQpc_ = nowQpc;
        forceBatteryReeval_ = false;

        bool newThrottled = false;
        bool newEcoPaused = false;
        if (settings_.batterySaver) {
            SYSTEM_POWER_STATUS sps{};
            if (GetSystemPowerStatus(&sps)) {
                const bool hasBattery = ((sps.BatteryFlag & 128u) == 0u) && (sps.BatteryFlag != 255u);
                const bool onDcBattery = hasBattery && (sps.ACLineStatus == 0u);
                if (onDcBattery) {
                    newThrottled = true;
                    // Windows Energy/Battery Saver active -> pause cleanly at 0% GPU.
                    if (sps.SystemStatusFlag == 1u) {
                        newEcoPaused = true;
                    }
                }
            }
        }

        if (newThrottled != batteryThrottled_ || newEcoPaused != batteryEcoPaused_) {
            batteryThrottled_ = newThrottled;
            batteryEcoPaused_ = newEcoPaused;
            overlay_.SetFramePacing(batteryThrottled_ ? FramePacingMode::Fps30 : settings_.fpsCap);
            trayUi_.RequestFlyoutRedraw();
        }
    }

    HINSTANCE hInstance_ = nullptr;
    bool running_ = true;
    bool fullscreenAutoPaused_ = false;
    bool forceFullscreenReeval_ = true;
    bool batteryThrottled_ = false;
    bool batteryEcoPaused_ = false;
    bool forceBatteryReeval_ = true;
    int64_t lastBatteryCheckQpc_ = 0;
    bool overlayClearedForPause_ = false;
    bool initialDxgiTrimDone_ = false;

    int64_t qpcFreq_ = 1;
    int64_t lastFrameQpc_ = 0;

    AppSettings settings_{};
    ConfigManager config_;
    OverlayWindow overlay_;
    WindowTracker tracker_;
    WeatherEngine engine_;
    AudioReactor audioReactor_;
    LiveWeatherClient liveWeather_;
    mutable wchar_t cachedLiveStatus_[128]{};
    TrayUI trayUi_;
};

}  // namespace rime

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE /*hPrevInstance*/,
    PWSTR /*pCmdLine*/,
    int /*nCmdShow*/) {
    // Enable Per-Monitor V2 DPI awareness first so DWM physical bounds and Direct2D align 1:1.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Enforce single-instance execution via named Mutex.
    HANDLE rawMutex = CreateMutexW(nullptr, FALSE, rime::kMutexNameGlobal);
    if (!rawMutex && GetLastError() == ERROR_ACCESS_DENIED) {
        rawMutex = CreateMutexW(nullptr, FALSE, rime::kMutexNameLocal);
    }
    rime::UniqueHandle instanceMutex(rawMutex);
    if (!instanceMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0;
    }

    // Single up-front heap allocation keeps fixed particle/heightmap pools off the 1 MB Win32 stack.
    auto app = std::make_unique<rime::RimeApplication>();
    if (!app->Initialize(hInstance)) {
        return 1;
    }

    const int exitCode = app->Run();
    app->Shutdown();
    return exitCode;
}
