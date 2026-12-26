#include "ambient_sound.h"
#include "audio_reactor.h"
#include "config.h"
#include "live_weather.h"
#include "media_tracker.h"
#include "overlay.h"
#include "scene_codec.h"
#include "tray_ui.h"
#include "types.h"
#include "update_checker.h"
#include "wallpaper_palette.h"
#include "weather_engine.h"
#include "window_tracker.h"

#include <dwmapi.h>
#include <objbase.h>
#include <algorithm>
#include <cwchar>
#include <memory>

namespace rime {

namespace {
constexpr wchar_t kMutexNameGlobal[] = L"Global\\RimeDesktopWeatherMutex";
constexpr wchar_t kMutexNameLocal[] = L"Local\\RimeDesktopWeatherMutex";

bool MatchCsvExeName(const wchar_t* csv, const wchar_t* targetExe) noexcept {
    if (!csv || csv[0] == L'\0' || !targetExe || targetExe[0] == L'\0') {
        return false;
    }
    const wchar_t* p = csv;
    while (*p != L'\0') {
        while (*p == L' ' || *p == L'\t' || *p == L',' || *p == L';') {
            ++p;
        }
        if (*p == L'\0') {
            break;
        }
        const wchar_t* start = p;
        while (*p != L'\0' && *p != L',' && *p != L';') {
            ++p;
        }
        const wchar_t* end = p;
        while (end > start && (*(end - 1) == L' ' || *(end - 1) == L'\t')) {
            --end;
        }
        const size_t len = static_cast<size_t>(end - start);
        if (len > 0 && len < 64) {
            wchar_t token[64]{};
            std::wmemcpy(token, start, len);
            token[len] = L'\0';
            if (_wcsicmp(token, targetExe) == 0) {
                return true;
            }
        }
    }
    return false;
}

void AppendCsvExeName(wchar_t* csv, size_t cap, const wchar_t* exeName) noexcept {
    if (!csv || cap < 8 || !exeName || exeName[0] == L'\0') {
        return;
    }
    if (MatchCsvExeName(csv, exeName)) {
        return;
    }
    const size_t curLen = std::wcslen(csv);
    const size_t addLen = std::wcslen(exeName);
    const size_t sepLen = (curLen > 0) ? 1u : 0u;
    if (curLen + sepLen + addLen + 1u >= cap) {
        return;
    }
    if (curLen > 0) {
        wcscat_s(csv, cap, L",");
    }
    wcscat_s(csv, cap, exeName);
}

uint32_t QueryWindowsAccentColorRgb() noexcept {
    DWORD argb = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque)) && (argb & 0x00FFFFFFu) != 0u) {
        return static_cast<uint32_t>(argb & 0x00FFFFFFu);
    }
    return 0x7DD3FCu;
}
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
        RefreshFocusStatsForDate(settings_, QueryTodayYmd());
        // Start in Desktop-Wide mode ONLY if Target Window Mode has neither an HWND nor a saved .exe name.
        if (settings_.targetMode == TargetMode::SingleWindow &&
            settings_.targetWindow == nullptr &&
            settings_.targetWindowExe[0] == L'\0') {
            settings_.targetMode = TargetMode::DesktopWide;
        }

        if (!overlay_.Initialize(hInstance_)) {
            return false;
        }
        overlay_.SetFramePacing(settings_.fpsCap);
        overlay_.SetExcludeFromCapture(settings_.hideInCapture);

        windowsAccentRgb_ = QueryWindowsAccentColorRgb();
        engine_.SetWindowsAccentRgb(windowsAccentRgb_);
        RefreshWallpaperAccent(true);

        if (!trayUi_.Initialize(hInstance_, overlay_.GetD2DFactory(), this)) {
            Shutdown();
            return false;
        }

        if (!tracker_.Initialize(overlay_.GetHwnd(), trayUi_.GetTrayHwnd())) {
            Shutdown();
            return false;
        }
        tracker_.SetSettingsHwnd(trayUi_.GetFlyoutHwnd());

        // Immediately match a saved Target Window .exe if its window is already open at startup.
        if (settings_.targetMode == TargetMode::SingleWindow &&
            settings_.targetWindow == nullptr &&
            settings_.targetWindowExe[0] != L'\0') {
            const uint32_t winCount = tracker_.RefreshSelectableWindows();
            const SelectableWindowEntry* wins = tracker_.GetSelectableWindows();
            for (uint32_t i = 0; i < winCount; ++i) {
                if (wins[i].exeName[0] != L'\0' &&
                    _wcsicmp(wins[i].exeName, settings_.targetWindowExe) == 0 &&
                    IsWindow(wins[i].hwnd)) {
                    settings_.targetWindow = wins[i].hwnd;
                    trayUi_.SetSelectedWindowLabel(wins[i].displayLabel);
                    break;
                }
            }
        }

        ApplyEffectiveEngineSettings();
        engine_.Initialize(overlay_.GetBounds());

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
            engine_.SyncShellAndTaskbarOccluders(
                tracker_.GetShellOccluders(),
                tracker_.GetShellOccluderCount(),
                tracker_.GetTaskbarRects(),
                tracker_.GetTaskbarRectCount());
            tracker_.ClearDiffs();
        }
        SyncMonitorClipAndWorkArea();
        UpdateForegroundAppRule();

        audioReactor_.SetEnabled(settings_.audioReactive && activeAppRule_ != AppRuleAction::Pause);
        SyncAmbientSoundState();
        SyncMediaTrackerState();
        liveWeather_.SetEnabled(settings_.liveWeather, settings_.weatherCity);
        trayUi_.UpdateGlobalHotkeys(settings_.globalHotkeys);
        trayUi_.UpdateTypingRawInput(settings_.typingBreeze);
        trayUi_.UpdateTrayTooltip();
        lastAutoCycleQpc_ = now.QuadPart;
        ResetPomodoroToPreset(settings_.pomodoroPreset);
        UpdateDayNightSchedule(now.QuadPart, true);

        return true;
    }

    int Run() {
        MSG msg{};

        while (running_) {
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

            // Retry tray icon install every 2s if Windows was booting or screen was locked on launch.
            if (!trayUi_.IsTrayInstalled() &&
                qpcFreq_ > 0 && (now.QuadPart - lastTrayRetryQpc_) >= (qpcFreq_ * 2)) {
                lastTrayRetryQpc_ = now.QuadPart;
                if (trayUi_.EnsureTrayIconInstalled()) {
                    trayUi_.UpdateTrayTooltip();
                }
            }

            // Refresh Windows Accent color every 5 seconds when WindowsAccent theme is active.
            if (settings_.themePalette == ThemePalette::WindowsAccent &&
                qpcFreq_ > 0 && (now.QuadPart - lastAccentPollQpc_) >= (qpcFreq_ * 5)) {
                lastAccentPollQpc_ = now.QuadPart;
                const uint32_t fresh = QueryWindowsAccentColorRgb();
                if (fresh != windowsAccentRgb_) {
                    windowsAccentRgb_ = fresh;
                    engine_.SetWindowsAccentRgb(windowsAccentRgb_);
                    trayUi_.RequestFlyoutRedraw();
                }
            }

            // Instant wallpaper change detection via Windows SPI_SETDESKWALLPAPER broadcast!
            if (overlay_.ConsumeWallpaperChange()) {
                engine_.ReleaseWallpaperResource();
                if (RefreshWallpaperAccent(true) && settings_.themePalette == ThemePalette::WallpaperAdaptive) {
                    trayUi_.RequestFlyoutRedraw();
                }
            }

            // Refresh Wallpaper Adaptive Palette every 8 seconds ONLY if wallpaper file signature changed.
            if (settings_.themePalette == ThemePalette::WallpaperAdaptive &&
                qpcFreq_ > 0 && (now.QuadPart - lastWallpaperPollQpc_) >= (qpcFreq_ * 8)) {
                lastWallpaperPollQpc_ = now.QuadPart;
                if (RefreshWallpaperAccent(false)) {
                    trayUi_.RequestFlyoutRedraw();
                }
            }

            // Evaluate Fullscreen Auto-Pause when enabled and not manually paused.
            const bool prevAutoPaused = fullscreenAutoPaused_;
            if (settings_.autoPauseFullscreen && !settings_.manualPaused) {
                fullscreenAutoPaused_ = tracker_.IsFullscreenAppActive(now.QuadPart, qpcFreq_, forceFullscreenReeval_);
            } else {
                fullscreenAutoPaused_ = false;
            }
            forceFullscreenReeval_ = false;

            const bool fgChanged = tracker_.ConsumeForegroundChangeFlag();

            // Evaluate Per-App Rules strictly on foreground window changes (zero idle CPU!).
            if (fgChanged) {
                UpdateForegroundAppRule();
                if (!shellFlyoutHwnd_ && !overlayClearedForPause_) {
                    overlay_.EnsureTopmost();
                }
                if (trayUi_.IsFlyoutVisible()) {
                    SetWindowPos(trayUi_.GetFlyoutHwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }

            // Auto-Cycle Atmosphere every 10 minutes (smoothly crossfades presets when enabled & not paused)
            if (settings_.autoCyclePresets && !settings_.liveWeather &&
                !settings_.manualPaused && !fullscreenAutoPaused_ && !batteryEcoPaused_ &&
                activeAppRule_ != AppRuleAction::Pause &&
                qpcFreq_ > 0 && (now.QuadPart - lastAutoCycleQpc_) >= (qpcFreq_ * 600)) {
                lastAutoCycleQpc_ = now.QuadPart;
                OnNextPresetRequested();
            }

            // Auto-reconnect Target Window by .exe name every 1.5s if user's chosen app was relaunched!
            if (settings_.targetMode == TargetMode::SingleWindow &&
                settings_.targetWindowExe[0] != L'\0' &&
                (settings_.targetWindow == nullptr || !IsWindow(settings_.targetWindow)) &&
                qpcFreq_ > 0 && (now.QuadPart - lastTargetReconnectQpc_) >= ((qpcFreq_ * 3) / 2)) {
                lastTargetReconnectQpc_ = now.QuadPart;
                const uint32_t winCount = tracker_.RefreshSelectableWindows();
                const SelectableWindowEntry* wins = tracker_.GetSelectableWindows();
                for (uint32_t i = 0; i < winCount; ++i) {
                    if (wins[i].exeName[0] != L'\0' &&
                        _wcsicmp(wins[i].exeName, settings_.targetWindowExe) == 0 &&
                        IsWindow(wins[i].hwnd)) {
                        settings_.targetWindow = wins[i].hwnd;
                        trayUi_.SetSelectedWindowLabel(wins[i].displayLabel);
                        ApplyEffectiveEngineSettings();
                        trayUi_.RequestFlyoutRedraw();
                        break;
                    }
                }
            }

            // Process Zen Fullscreen Pomodoro keyboard & Ghost Dock interactions cleanly
            if (pomodoro_.zenFullscreen) {
                if (overlay_.ConsumeZenEscape()) {
                    SetZenFullscreen(false);
                } else if (overlay_.ConsumeZenSpace()) {
                    TogglePomodoro();
                } else {
                    int clickX = 0, clickY = 0;
                    if (overlay_.ConsumeZenClick(&clickX, &clickY)) {
                        const ZenDockAction act = engine_.HitTestZenDock(clickX, clickY, overlay_.GetBounds());
                        if (act == ZenDockAction::TogglePause)         TogglePomodoro();
                        else if (act == ZenDockAction::Reset)          ResetPomodoro();
                        else if (act == ZenDockAction::Skip)           SkipPomodoroPhase();
                        else if (act == ZenDockAction::Exit)           SetZenFullscreen(false);
                        else if (act == ZenDockAction::MediaPrev)      { MediaTracker::SendMediaCommand(MediaCommand::Previous); if (settings_.interactiveSfx && settings_.sfxUiFeedback) PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.30f); }
                        else if (act == ZenDockAction::MediaPlayPause) { MediaTracker::SendMediaCommand(MediaCommand::PlayPause); if (settings_.interactiveSfx && settings_.sfxUiFeedback) PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.30f); }
                        else if (act == ZenDockAction::MediaNext)      { MediaTracker::SendMediaCommand(MediaCommand::Next); if (settings_.interactiveSfx && settings_.sfxUiFeedback) PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.30f); }
                    }
                }
            }

            // Dedicated Pomodoro Focus & Break state machine (sub-second accurate; chime + burst on completion!)
            if (pomodoro_.active && !pomodoro_.paused && qpcFreq_ > 0) {
                const double elapsedSec = static_cast<double>(now.QuadPart - pomodoroPhaseStartQpc_) / static_cast<double>(qpcFreq_);
                const double remExact = std::max(0.0, pomodoroBaseRemSec_ - elapsedSec);
                const int rem = static_cast<int>(std::ceil(remExact - 0.001));
                if (rem != pomodoro_.remainingSec) {
                    pomodoro_.remainingSec = rem;
                    trayUi_.RequestFlyoutRedraw();
                }
                if (remExact <= 0.0) {
                    AdvancePomodoroPhase(true);
                }
            }

            // Time-of-Day Automatic Atmosphere Schedule (checks once every 30s -> 0% CPU)
            UpdateDayNightSchedule(now.QuadPart, false);

            // Refresh UI immediately when the async GitHub Update Checker changes state or download progress.
            const UpdateCheckState curUpdState = updateChecker_.GetState();
            const int curUpdPct = updateChecker_.GetDownloadProgress();
            if (curUpdState != lastUpdateState_ || curUpdPct != lastUpdatePct_) {
                lastUpdateState_ = curUpdState;
                lastUpdatePct_ = curUpdPct;
                trayUi_.RequestFlyoutRedraw();
            }
            if (updateChecker_.ConsumeRestartRequested()) {
                OnExitRequested();
                break;
            }

            // Evaluate Laptop Battery Auto-Throttle / Power Saver every 4 seconds.
            UpdateBatteryPowerState(now.QuadPart);

            // Apply fresh asynchronous Live Weather snapshots on the main thread.
            if (settings_.liveWeather) {
                LiveWeatherSnapshot snap{};
                if (liveWeather_.ConsumePendingSnapshot(&snap) && snap.valid) {
                    breakAtmosphereApplied_ = false;
                    ApplyPresetToSettings(snap.preset, settings_);
                    settings_.kind = snap.kind;
                    settings_.particleCount = snap.particleCount;
                    settings_.fallSpeed = snap.fallSpeed;
                    settings_.windDirection = snap.windDirection;
                    settings_.gustiness = snap.gustiness;
                    settings_.stormLightning = snap.stormLightning;
                    settings_.ClampRanges();
                    ApplyEffectiveEngineSettings();
                    SyncAmbientSoundState();
                    trayUi_.UpdateTrayTooltip();
                    trayUi_.RequestFlyoutRedraw();
                }
            }

            if (prevAutoPaused != fullscreenAutoPaused_) {
                trayUi_.RequestFlyoutRedraw();
            }

            const bool flyoutAnimating = trayUi_.IsFlyoutAnimating();
            if (flyoutAnimating) {
                const int64_t nativePeriod = std::max<int64_t>(1, overlay_.GetNativeRefreshPeriodQpc());
                const int64_t stepThreshold = std::max<int64_t>(1, (nativePeriod * 85) / 100);
                if (lastFlyoutAnimQpc_ == 0 || (now.QuadPart - lastFlyoutAnimQpc_) >= stepThreshold) {
                    const float flyDt = (lastFlyoutAnimQpc_ > 0 && qpcFreq_ > 0)
                                            ? std::clamp(static_cast<float>(now.QuadPart - lastFlyoutAnimQpc_) / static_cast<float>(qpcFreq_), 0.001f, 0.05f)
                                            : (1.0f / static_cast<float>(std::max<uint32_t>(30u, overlay_.GetNativeRefreshHz())));
                    lastFlyoutAnimQpc_ = now.QuadPart;
                    trayUi_.StepAnimation(flyDt);
                }
            } else {
                lastFlyoutAnimQpc_ = 0;
            }

            const bool appRulePaused = (activeAppRule_ == AppRuleAction::Pause);
            const bool effectivelyPaused = !pomodoro_.zenFullscreen &&
                                           (settings_.manualPaused || fullscreenAutoPaused_ || batteryEcoPaused_ || appRulePaused);

            if (effectivelyPaused) {
                if (!overlayClearedForPause_) {
                    overlay_.ClearAndHaltForPause();
                    tracker_.SetLocationHookPaused(true);
                    if (audioReactor_.IsEnabled()) {
                        audioReactor_.SetEnabled(false);
                        engine_.SetAudioFrame(AudioFrameData{});
                    }
                    if (ambientSound_.IsEnabled()) {
                        ambientSound_.SetEnabled(false);
                    }
                    if (mediaTracker_.IsEnabled()) {
                        mediaTracker_.SetEnabled(false);
                        engine_.SetMediaNowPlaying(MediaNowPlaying{});
                    }
                    SfxEvent droppedSfx = SfxEvent::None;
                    while (engine_.ConsumeSfxEvent(&droppedSfx)) {}
                    lastAudioEnergy_ = 0.0f;
                    lastAudioBeat_ = 0.0f;
                    lastAudioSignal_ = false;
                    overlayClearedForPause_ = true;
                }

                if (trayUi_.IsFlyoutAnimating()) {
                    LARGE_INTEGER postUiNow{};
                    QueryPerformanceCounter(&postUiNow);
                    HANDLE timerHandle = overlay_.ArmWaitTimerForNextFrame(postUiNow.QuadPart, true, true);
                    if (timerHandle) {
                        MsgWaitForMultipleObjectsEx(1, &timerHandle, 30, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                    } else {
                        MsgWaitForMultipleObjectsEx(0, nullptr, 16, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                    }
                } else {
                    MsgWaitForMultipleObjectsEx(0, nullptr, (fullscreenAutoPaused_ || appRulePaused) ? 400 : 500, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                }

                LARGE_INTEGER wakeQpc{};
                QueryPerformanceCounter(&wakeQpc);
                lastFrameQpc_ = wakeQpc.QuadPart;
                continue;
            }

            const bool justResumed = overlayClearedForPause_;
            overlayClearedForPause_ = false;
            if (justResumed) {
                tracker_.SetLocationHookPaused(false);
                if (settings_.audioReactive && !audioReactor_.IsEnabled()) {
                    audioReactor_.SetEnabled(true);
                }
                SyncAmbientSoundState();
                SyncMediaTrackerState();
            }

            auto syncShellZOrder = [&]() noexcept {
                const HWND flyout = tracker_.QueryShellFlyout();
                if (flyout != shellFlyoutHwnd_) {
                    shellFlyoutHwnd_ = flyout;
                    if (flyout) {
                        overlay_.PlaceBelow(flyout);
                    } else {
                        overlay_.EnsureTopmost();
                        if (trayUi_.IsFlyoutVisible()) {
                            SetWindowPos(trayUi_.GetFlyoutHwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        }
                    }
                } else if (flyout && fgChanged) {
                    overlay_.PlaceBelow(flyout);
                }
            };

            if (justResumed || overlay_.IsFrameDue(now.QuadPart)) {
                float dt = static_cast<float>(now.QuadPart - lastFrameQpc_) / static_cast<float>(qpcFreq_);
                lastFrameQpc_ = now.QuadPart;
                dt = std::clamp(dt, 0.001f, 0.05f);

                const bool displayChanged = overlay_.HandlePendingDisplayChanges();

                const bool trackerUpdated = tracker_.Update(now.QuadPart, qpcFreq_, overlay_.GetBounds(), displayChanged || justResumed || fgChanged);
                if (trackerUpdated) {
                    lastFlyoutPollQpc_ = now.QuadPart;
                    engine_.SyncSurfaces(
                        tracker_.GetSurfaces(),
                        tracker_.GetSurfaceCount(),
                        tracker_.GetDiffs(),
                        tracker_.GetDiffCount(),
                        tracker_.GetLastSnapshotDeltaSec());
                    engine_.SyncShellAndTaskbarOccluders(
                        tracker_.GetShellOccluders(),
                        tracker_.GetShellOccluderCount(),
                        tracker_.GetTaskbarRects(),
                        tracker_.GetTaskbarRectCount());
                    tracker_.ClearDiffs();
                    syncShellZOrder();
                    if (displayChanged) {
                        SyncMonitorClipAndWorkArea();
                    }
                } else {
                    if (displayChanged) {
                        SyncMonitorClipAndWorkArea();
                    }
                    // Lightweight 10 Hz shell popup refresh only when full Update() did not already run this frame.
                    if (qpcFreq_ > 0 && (now.QuadPart - lastFlyoutPollQpc_) >= (qpcFreq_ / 10)) {
                        lastFlyoutPollQpc_ = now.QuadPart;
                        if (tracker_.RefreshShellOccluders(overlay_.GetBounds())) {
                            engine_.SyncShellAndTaskbarOccluders(
                                tracker_.GetShellOccluders(),
                                tracker_.GetShellOccluderCount(),
                                tracker_.GetTaskbarRects(),
                                tracker_.GetTaskbarRectCount());
                        }
                        syncShellZOrder();
                    }
                }

                if (settings_.audioReactive) {
                    AudioFrameData af{};
                    audioReactor_.CopyAudioFrame(&af);
                    lastAudioEnergy_ = af.energy;
                    lastAudioBeat_ = std::max(af.beat, af.kickBass);
                    lastAudioSignal_ = af.signalPresent;
                    engine_.SetAudioFrame(af);
                } else {
                    lastAudioEnergy_ = 0.0f;
                    lastAudioBeat_ = 0.0f;
                    lastAudioSignal_ = false;
                    engine_.SetAudioFrame(AudioFrameData{});
                }

                if (mediaTracker_.IsEnabled()) {
                    MediaNowPlaying np{};
                    mediaTracker_.CopyNowPlaying(&np);
                    engine_.SetMediaNowPlaying(np);
                } else {
                    engine_.SetMediaNowPlaying(MediaNowPlaying{});
                }
                if (settings_.liveWeather) {
                    liveWeather_.CopyStatusText(cachedLiveStatus_, std::size(cachedLiveStatus_));
                    engine_.SetLiveWeatherSummary(cachedLiveStatus_);
                } else {
                    engine_.SetLiveWeatherSummary(L"");
                }
                engine_.SetPomodoroState(pomodoro_);
                if (pomodoro_.zenFullscreen) {
                    int zx = -1000, zy = -1000;
                    float zIdle = 99.0f;
                    overlay_.GetZenCursor(&zx, &zy, &zIdle);
                    engine_.SetZenCursor(zx, zy, zIdle);
                }

                engine_.Update(dt, overlay_.GetBounds());
                if (engine_.ConsumeLightningStrike() && ambientSound_.IsEnabled()) {
                    ambientSound_.TriggerThunder();
                }
                SfxEvent sfxEv = SfxEvent::None;
                while (engine_.ConsumeSfxEvent(&sfxEv)) {
                    if (settings_.interactiveSfx && !effectivelyPaused) {
                        const float sfxVol = std::clamp(0.28f + settings_.ambientSoundVolume * 0.34f, 0.24f, 0.62f);
                        PlayInteractiveSfx(sfxEv, sfxVol);
                    }
                }
                const bool curAmbientDucked = ambientSound_.IsExternalAudioDucking();
                if (curAmbientDucked != lastAmbientDucked_) {
                    lastAmbientDucked_ = curAmbientDucked;
                    if (trayUi_.IsFlyoutVisible()) {
                        trayUi_.RequestFlyoutRedraw();
                    }
                }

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

            LARGE_INTEGER postRenderNow{};
            QueryPerformanceCounter(&postRenderNow);
            HANDLE timerHandle = overlay_.ArmWaitTimerForNextFrame(postRenderNow.QuadPart, trayUi_.IsFlyoutAnimating());
            const DWORD waitTimeoutMs = std::max<DWORD>(40u, overlay_.GetTargetFrameMs() + 10u);
            if (timerHandle) {
                MsgWaitForMultipleObjectsEx(1, &timerHandle, waitTimeoutMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            } else {
                MsgWaitForMultipleObjectsEx(0, nullptr, std::max<DWORD>(16u, overlay_.GetTargetFrameMs()), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            }
        }

        return 0;
    }

    void Shutdown() noexcept {
        RestoreBreakAtmosphereIfNeeded(false);
        config_.FlushImmediate();
        overlay_.SetInteractiveZenMode(false);
        updateChecker_.Shutdown();
        liveWeather_.Shutdown();
        mediaTracker_.Shutdown();
        ambientSound_.Shutdown();
        audioReactor_.Shutdown();
        trayUi_.Shutdown();
        tracker_.Shutdown();
        engine_.ReleaseGpuResources();
        overlay_.Shutdown();
    }

    // -------------------------------------------------------------------------
    // ITrayUIHost implementation
    // -------------------------------------------------------------------------
    const AppSettings& GetAppSettings() const noexcept override { return settings_; }
    EngineStats GetEngineStats() const noexcept override { return engine_.GetStats(); }
    bool IsFullscreenAutoPaused() const noexcept override { return fullscreenAutoPaused_; }
    bool IsBatteryThrottled() const noexcept override { return batteryThrottled_; }
    bool IsBatteryEcoPaused() const noexcept override { return batteryEcoPaused_; }
    uint32_t GetMonitorCount() const noexcept override { return std::max<uint32_t>(1u, tracker_.GetMonitorCount()); }
    uint32_t GetNativeRefreshHz() const noexcept override { return overlay_.GetNativeRefreshHz(); }
    uint32_t GetWindowsAccentRgb() const noexcept override { return windowsAccentRgb_; }
    uint32_t GetWallpaperAccentRgb() const noexcept override { return wallpaperAccentRgb_; }
    void GetLiveAudioMeter(float* outEnergy, float* outBeat, bool* outSignal) const noexcept override {
        const bool active = settings_.audioReactive && !overlayClearedForPause_;
        if (outEnergy) *outEnergy = active ? lastAudioEnergy_ : 0.0f;
        if (outBeat) *outBeat = active ? lastAudioBeat_ : 0.0f;
        if (outSignal) *outSignal = active && lastAudioSignal_;
    }
    bool IsAmbientAudioDucked() const noexcept override {
        return ambientSound_.IsExternalAudioDucking();
    }
    const wchar_t* GetLastExternalAppExe() const noexcept override { return lastExternalAppExe_; }
    AppRuleAction GetActiveAppRuleAction() const noexcept override { return activeAppRule_; }

    void TogglePomodoro() noexcept override {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        if (!pomodoro_.active) {
            pomodoro_.active = true;
            pomodoro_.paused = false;
            if (pomodoro_.remainingSec <= 0) {
                ResetPomodoroToPreset(settings_.pomodoroPreset);
                pomodoro_.active = true;
            }
            pomodoroBaseRemSec_ = static_cast<double>(pomodoro_.remainingSec);
            pomodoroPhaseStartQpc_ = now.QuadPart;
        } else if (!pomodoro_.paused) {
            if (qpcFreq_ > 0) {
                const double elapsed = static_cast<double>(now.QuadPart - pomodoroPhaseStartQpc_) / static_cast<double>(qpcFreq_);
                pomodoroBaseRemSec_ = std::max(0.0, pomodoroBaseRemSec_ - elapsed);
                pomodoro_.remainingSec = static_cast<int>(std::ceil(pomodoroBaseRemSec_ - 0.001));
            }
            pomodoro_.paused = true;
        } else {
            pomodoro_.paused = false;
            pomodoroPhaseStartQpc_ = now.QuadPart;
        }
        SyncAmbientSoundState();
        if (settings_.interactiveSfx && settings_.sfxUiFeedback) {
            PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.36f);
        }
        trayUi_.RequestFlyoutRedraw();
    }

    void ResetPomodoro() noexcept override {
        const bool wasZen = pomodoro_.zenFullscreen;
        RestoreBreakAtmosphereIfNeeded(true);
        ResetPomodoroToPreset(settings_.pomodoroPreset);
        pomodoro_.zenFullscreen = wasZen;
        SyncAmbientSoundState();
        if (settings_.interactiveSfx && settings_.sfxUiFeedback) {
            PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.32f);
        }
        trayUi_.RequestFlyoutRedraw();
    }

    void SkipPomodoroPhase() noexcept override {
        AdvancePomodoroPhase(false);
        if (settings_.interactiveSfx && settings_.sfxUiFeedback) {
            PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.36f);
        }
    }

    void SetZenFullscreen(bool enter) noexcept override {
        if (enter == pomodoro_.zenFullscreen) {
            return;
        }
        pomodoro_.zenFullscreen = enter;
        if (enter) {
            trayUi_.HideFlyout();
            if (!pomodoro_.active || pomodoro_.paused) {
                TogglePomodoro();
            }
            overlay_.SetInteractiveZenMode(true);
        } else {
            overlay_.SetInteractiveZenMode(false);
            engine_.ReleaseWallpaperResource();
            overlay_.TrimDxgiMemory();
        }
        SyncAmbientSoundState();
        SyncMediaTrackerState();
        trayUi_.RequestFlyoutRedraw();
    }

    PomodoroState GetPomodoroState() const noexcept override {
        return pomodoro_;
    }

    void OnCheckUpdatesRequested() noexcept override {
        const UpdateCheckState st = updateChecker_.GetState();
        if (st == UpdateCheckState::UpdateAvailable) {
            updateChecker_.DownloadAndApplyAsync();
            trayUi_.RequestFlyoutRedraw();
            return;
        }
        updateChecker_.CheckAsync();
        trayUi_.RequestFlyoutRedraw();
    }

    UpdateCheckState GetUpdateCheckState() const noexcept override {
        return updateChecker_.GetState();
    }

    int GetUpdateDownloadProgress() const noexcept override {
        return updateChecker_.GetDownloadProgress();
    }

    const wchar_t* GetUpdateLatestTag() const noexcept override {
        updateChecker_.CopyLatestTag(cachedUpdateTag_, std::size(cachedUpdateTag_));
        return cachedUpdateTag_;
    }

    const wchar_t* GetLiveWeatherStatus() const noexcept override {
        if (!settings_.liveWeather) {
            return L"";
        }
        liveWeather_.CopyStatusText(cachedLiveStatus_, std::size(cachedLiveStatus_));
        return cachedLiveStatus_;
    }

    void OnSettingsChanged(const AppSettings& updated, bool immediateSave) noexcept override {
        const PresetId prevPreset = settings_.preset;
        const bool prevAutoCycle = settings_.autoCyclePresets;
        const FramePacingMode prevFps = settings_.fpsCap;
        const bool prevAutoFs = settings_.autoPauseFullscreen;
        const bool prevHideCapture = settings_.hideInCapture;
        const bool prevBatterySaver = settings_.batterySaver;
        const bool prevAudioReactive = settings_.audioReactive;
        const bool prevLiveWeather = settings_.liveWeather;
        wchar_t prevCity[64]{};
        wcsncpy_s(prevCity, settings_.weatherCity, _TRUNCATE);
        const bool prevHotkeys = settings_.globalHotkeys;
        const bool prevTyping = settings_.typingBreeze;
        const int32_t prevMonitorIdx = settings_.monitorIndex;
        const ThemePalette prevTheme = settings_.themePalette;
        const PomodoroPreset prevPomoPreset = settings_.pomodoroPreset;
        const int32_t prevCustomF = settings_.pomoCustomFocusMin;
        const int32_t prevCustomB = settings_.pomoCustomBreakMin;
        const bool prevBreakAtmo = settings_.pomoBreakAtmosphere;
        const bool prevSched = settings_.scheduleEnabled;
        const PresetId prevSchedDay = settings_.scheduleDayPreset;
        const PresetId prevSchedNight = settings_.scheduleNightPreset;
        const int32_t prevSchedDayH = settings_.scheduleDayHour;
        const int32_t prevSchedNightH = settings_.scheduleNightHour;
        const bool prevInteractiveSfx = settings_.interactiveSfx;
        const bool prevSfxFrost = settings_.sfxFrostWipe;
        const bool prevSfxIcicle = settings_.sfxIcicleSnap;
        const bool prevSfxRipple = settings_.sfxClickRipple;
        const bool prevSfxDiorama = settings_.sfxDiorama;
        const bool prevSfxUi = settings_.sfxUiFeedback;

        const bool prevManualWeatherChange = (updated.kind != settings_.kind) || (updated.preset != settings_.preset);
        settings_ = updated;
        settings_.ClampRanges();

        if (breakAtmosphereApplied_ && prevManualWeatherChange) {
            breakAtmosphereApplied_ = false;  // Respect user's explicit weather choice during Break
        }

        if ((settings_.pomodoroPreset != prevPomoPreset ||
             (settings_.pomodoroPreset == PomodoroPreset::Custom &&
              (settings_.pomoCustomFocusMin != prevCustomF || settings_.pomoCustomBreakMin != prevCustomB))) &&
            !pomodoro_.active) {
            ResetPomodoroToPreset(settings_.pomodoroPreset);
        }
        if (prevBreakAtmo && !settings_.pomoBreakAtmosphere) {
            RestoreBreakAtmosphereIfNeeded(false);
        }

        if (settings_.themePalette == ThemePalette::WindowsAccent && prevTheme != ThemePalette::WindowsAccent) {
            windowsAccentRgb_ = QueryWindowsAccentColorRgb();
            engine_.SetWindowsAccentRgb(windowsAccentRgb_);
        }
        if (settings_.themePalette == ThemePalette::WallpaperAdaptive && prevTheme != ThemePalette::WallpaperAdaptive) {
            RefreshWallpaperAccent(false);
        }
        if (settings_.globalHotkeys != prevHotkeys) {
            trayUi_.UpdateGlobalHotkeys(settings_.globalHotkeys);
        }
        if (settings_.typingBreeze != prevTyping) {
            trayUi_.UpdateTypingRawInput(settings_.typingBreeze);
        }
        if (settings_.monitorIndex != prevMonitorIdx) {
            SyncMonitorClipAndWorkArea();
        }
        if (settings_.audioReactive != prevAudioReactive) {
            const bool allowAudioNow =
                settings_.audioReactive &&
                (pomodoro_.zenFullscreen ||
                 (!overlayClearedForPause_ && !settings_.manualPaused &&
                  !fullscreenAutoPaused_ && !batteryEcoPaused_ && (activeAppRule_ != AppRuleAction::Pause)));
            audioReactor_.SetEnabled(allowAudioNow);
            if (!allowAudioNow) {
                engine_.SetAudioFrame(AudioFrameData{});
            }
        }
        if (settings_.liveWeather != prevLiveWeather ||
            (settings_.liveWeather && _wcsicmp(settings_.weatherCity, prevCity) != 0)) {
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

        UpdateForegroundAppRule();
        ApplyEffectiveEngineSettings();
        SyncAmbientSoundState();
        if (settings_.interactiveSfx && !prevManualWeatherChange) {
            if (!prevSfxFrost && settings_.sfxFrostWipe) {
                PlayInteractiveSfx(SfxEvent::FrostBrush, 0.36f);
            } else if (!prevSfxIcicle && settings_.sfxIcicleSnap) {
                PlayInteractiveSfx(SfxEvent::IcicleSnap, 0.30f);
            } else if (!prevSfxRipple && settings_.sfxClickRipple) {
                PlayInteractiveSfx(SfxEvent::FrostChime, 0.28f);
            } else if (!prevSfxDiorama && settings_.sfxDiorama) {
                PlayInteractiveSfx(SfxEvent::MugClink, 0.30f);
            } else if ((!prevSfxUi && settings_.sfxUiFeedback) || (!prevInteractiveSfx && settings_.sfxUiFeedback)) {
                PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.32f);
            }
        }
        SyncMediaTrackerState();
        trayUi_.UpdateTrayTooltip();

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const bool schedParamsChanged = (settings_.scheduleDayPreset != prevSchedDay ||
                                         settings_.scheduleNightPreset != prevSchedNight ||
                                         settings_.scheduleDayHour != prevSchedDayH ||
                                         settings_.scheduleNightHour != prevSchedNightH);
        if (settings_.scheduleEnabled && (!prevSched || schedParamsChanged)) {
            lastScheduleBucket_ = -1;
            UpdateDayNightSchedule(now.QuadPart, true);
        }
        if (settings_.autoCyclePresets && (!prevAutoCycle || settings_.preset != prevPreset)) {
            lastAutoCycleQpc_ = now.QuadPart;
        }
        if (immediateSave) {
            config_.SaveImmediate(BuildPersistableSettings());
        } else {
            config_.ScheduleSave(BuildPersistableSettings(), now.QuadPart);
        }
    }

    void OnMeltSnowRequested() noexcept override {
        if (!pomodoro_.zenFullscreen &&
            (settings_.manualPaused || fullscreenAutoPaused_ || batteryEcoPaused_ || activeAppRule_ == AppRuleAction::Pause)) {
            engine_.ClearSnowImmediate();
            overlay_.ClearAndHaltForPause();
        } else {
            engine_.TriggerSmoothMelt();
        }
    }

    void OnNextPresetRequested() noexcept override {
        static constexpr PresetId kCycle[13] = {
            PresetId::GentleSnow, PresetId::HeavySnow, PresetId::Blizzard, PresetId::LightRain,
            PresetId::HeavyStorm, PresetId::AutumnLeaves, PresetId::Sakura, PresetId::NightEmbers,
            PresetId::Starfall, PresetId::Aurora, PresetId::Fireflies, PresetId::Dandelion,
            PresetId::LoFiBokeh
        };
        size_t nextIdx = 0;
        for (size_t i = 0; i < std::size(kCycle); ++i) {
            if (kCycle[i] == settings_.preset) {
                nextIdx = (i + 1u) % std::size(kCycle);
                break;
            }
        }
        AppSettings next = settings_;
        ApplyPresetToSettings(kCycle[nextIdx], next);
        OnSettingsChanged(next, true);
    }

    void OnSaveUserPreset(int slotIndex) noexcept override {
        SaveCurrentToUserPreset(settings_, slotIndex);
        ApplyEffectiveEngineSettings();
        config_.SaveImmediate(BuildPersistableSettings());
        trayUi_.RequestFlyoutRedraw();
    }

    void OnApplyMoodScene(MoodSceneId sceneId) noexcept override {
        AppSettings next = settings_;
        ApplyMoodScene(sceneId, next);
        OnSettingsChanged(next, true);
        if (settings_.interactiveSfx && settings_.sfxUiFeedback) {
            PlayInteractiveSfx(SfxEvent::FrostChime, 0.34f);
        }
        trayUi_.RequestFlyoutRedraw();
    }

    bool OnCopySceneCode() noexcept override {
        wchar_t code[96]{};
        if (!EncodeSceneCode(settings_, code, std::size(code))) {
            return false;
        }
        if (!OpenClipboard(trayUi_.GetTrayHwnd())) {
            return false;
        }
        EmptyClipboard();
        const size_t chars = std::wcslen(code) + 1u;
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, chars * sizeof(wchar_t));
        bool ok = false;
        if (hMem) {
            void* dst = GlobalLock(hMem);
            if (dst) {
                std::memcpy(dst, code, chars * sizeof(wchar_t));
                GlobalUnlock(hMem);
                if (SetClipboardData(CF_UNICODETEXT, hMem) != nullptr) {
                    ok = true;
                } else {
                    GlobalFree(hMem);
                }
            } else {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
        if (ok && settings_.interactiveSfx && settings_.sfxUiFeedback) {
            PlayInteractiveSfx(SfxEvent::PomodoroTick, 0.32f);
        }
        return ok;
    }

    bool OnPasteSceneCode() noexcept override {
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(trayUi_.GetTrayHwnd())) {
            return false;
        }
        wchar_t clipBuf[256]{};
        bool gotText = false;
        if (HANDLE hData = GetClipboardData(CF_UNICODETEXT)) {
            const size_t maxChars = GlobalSize(hData) / sizeof(wchar_t);
            if (const auto* src = static_cast<const wchar_t*>(GlobalLock(hData))) {
                const size_t copyCap = std::min<size_t>(maxChars, std::size(clipBuf) - 1u);
                size_t n = 0;
                while (n < copyCap && src[n] != L'\0') {
                    clipBuf[n] = src[n];
                    ++n;
                }
                clipBuf[n] = L'\0';
                gotText = true;
                GlobalUnlock(hData);
            }
        }
        CloseClipboard();
        if (!gotText || clipBuf[0] == L'\0') {
            return false;
        }
        AppSettings next = settings_;
        if (!DecodeSceneCode(clipBuf, next)) {
            return false;
        }
        OnSettingsChanged(next, true);
        if (settings_.interactiveSfx && settings_.sfxUiFeedback) {
            PlayInteractiveSfx(SfxEvent::StarSparkle, 0.36f);
        }
        trayUi_.RequestFlyoutRedraw();
        return true;
    }

    void OnAddAppRule(const wchar_t* exeName, AppRuleAction action) noexcept override {
        if (!exeName || exeName[0] == L'\0') {
            return;
        }
        if (action == AppRuleAction::Pause) {
            AppendCsvExeName(settings_.appPauseExes, std::size(settings_.appPauseExes), exeName);
        } else if (action == AppRuleAction::Gentle) {
            AppendCsvExeName(settings_.appGentleExes, std::size(settings_.appGentleExes), exeName);
        }
        settings_.perAppRules = true;
        UpdateForegroundAppRule();
        ApplyEffectiveEngineSettings();
        config_.SaveImmediate(BuildPersistableSettings());
    }

    void OnClearAppRules() noexcept override {
        settings_.appPauseExes[0] = L'\0';
        settings_.appGentleExes[0] = L'\0';
        activeAppRule_ = AppRuleAction::None;
        ApplyEffectiveEngineSettings();
        config_.SaveImmediate(BuildPersistableSettings());
    }

    void OnTypingKeyActivity() noexcept override {
        if (settings_.typingBreeze && !overlayClearedForPause_) {
            engine_.NotifyTypingPulse();
        }
    }

    void OnFlyoutBoundsChanged() noexcept override {
        tracker_.RefreshShellOccluders(overlay_.GetBounds());
        engine_.SyncShellAndTaskbarOccluders(
            tracker_.GetShellOccluders(),
            tracker_.GetShellOccluderCount(),
            tracker_.GetTaskbarRects(),
            tracker_.GetTaskbarRectCount());
    }

    void OnFlyoutClosed() noexcept override {
        tracker_.RefreshShellOccluders(overlay_.GetBounds());
        engine_.SyncShellAndTaskbarOccluders(
            tracker_.GetShellOccluders(),
            tracker_.GetShellOccluderCount(),
            tracker_.GetTaskbarRects(),
            tracker_.GetTaskbarRectCount());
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
    void SyncMonitorClipAndWorkArea() noexcept {
        RECT monRect{};
        RECT workRect{};
        if (settings_.monitorIndex >= 0 && tracker_.GetMonitorBoundsByIndex(settings_.monitorIndex, &monRect, &workRect)) {
            engine_.SetActiveMonitorClip(true, monRect, workRect);
        } else {
            engine_.SetActiveMonitorClip(false, RECT{0, 0, 0, 0}, RECT{0, 0, 0, 0});
            RECT primaryWork{};
            if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &primaryWork, 0)) {
                engine_.SetPrimaryWorkArea(primaryWork);
            }
        }
    }

    void PlayInteractiveSfx(SfxEvent ev, float volume) noexcept {
        const bool ducking = ambientSound_.IsExternalAudioDucking();
        if (ducking && settings_.ambientDuckMode == AmbientDuckMode::Mute) {
            return;
        }
        const float scaled = (ducking && settings_.ambientDuckMode == AmbientDuckMode::Lower)
                                 ? (volume * 0.45f)
                                 : volume;
        ambientSound_.PlaySfx(ev, scaled);
    }

    void UpdateForegroundAppRule() noexcept {
        wchar_t fgExe[64]{};
        tracker_.QueryForegroundExeName(fgExe, std::size(fgExe));
        if (fgExe[0] != L'\0') {
            wcsncpy_s(lastExternalAppExe_, fgExe, _TRUNCATE);
        }
        // When Rime's own Settings Flyout is foreground, fgExe is empty -> evaluate rules against
        // the active external app behind the flyout so opening settings never unpauses Rime!
        const wchar_t* evalExe = (fgExe[0] != L'\0') ? fgExe : lastExternalAppExe_;

        AppRuleAction newAction = AppRuleAction::None;
        if (settings_.perAppRules && evalExe[0] != L'\0') {
            if (MatchCsvExeName(settings_.appPauseExes, evalExe)) {
                newAction = AppRuleAction::Pause;
            } else if (MatchCsvExeName(settings_.appGentleExes, evalExe)) {
                newAction = AppRuleAction::Gentle;
            }
        }

        if (newAction != activeAppRule_) {
            activeAppRule_ = newAction;
            ApplyEffectiveEngineSettings();
            trayUi_.RequestFlyoutRedraw();
        }
    }

    void SyncAmbientSoundState() noexcept {
        const bool zenForceAmbient = pomodoro_.active && !pomodoro_.paused && settings_.zenAutoAmbient;
        const bool wantSound = settings_.ambientSound || zenForceAmbient;
        const bool allowSound =
            wantSound &&
            (pomodoro_.zenFullscreen ||
             (!overlayClearedForPause_ && !settings_.manualPaused &&
              !fullscreenAutoPaused_ && !batteryEcoPaused_ && (activeAppRule_ != AppRuleAction::Pause)));
        // When Pomodoro Focus auto-cues ambient sound and user left desktop ambient in Auto mode,
        // cue cozy Fireplace hearth crackle unless active weather already uses Rain or Embers!
        AmbientSoundMode effAmbMode = settings_.ambientSoundMode;
        if (zenForceAmbient && !settings_.ambientSound && effAmbMode == AmbientSoundMode::Auto &&
            settings_.kind != WeatherKind::Rain && settings_.kind != WeatherKind::Embers) {
            effAmbMode = AmbientSoundMode::Fireplace;
        }
        const bool isBlizzard = (settings_.preset == PresetId::Blizzard) ||
                                (settings_.kind == WeatherKind::Snow && settings_.gustiness >= 0.65f);
        ambientSound_.SetParams(
            effAmbMode,
            settings_.kind,
            settings_.ambientSoundVolume,
            settings_.windDirection,
            settings_.gustiness,
            settings_.particleCount,
            isBlizzard);
        ambientSound_.SetMixerLevels(
            settings_.ambientMixRain,
            settings_.ambientMixFire,
            settings_.ambientMixWind,
            settings_.ambientMixCrickets,
            settings_.ambientMixOcean,
            settings_.ambientMixFocus);
        ambientSound_.SetDuckMode(settings_.ambientDuckMode);
        ambientSound_.SetEnabled(allowSound);
    }

    void SyncMediaTrackerState() noexcept {
        const bool wantMedia = (settings_.desktopWidget && settings_.widgetShowMedia) || pomodoro_.zenFullscreen;
        const bool allowMedia =
            wantMedia &&
            (pomodoro_.zenFullscreen ||
             (!overlayClearedForPause_ && !settings_.manualPaused &&
              !fullscreenAutoPaused_ && !batteryEcoPaused_ && (activeAppRule_ != AppRuleAction::Pause)));
        mediaTracker_.SetEnabled(allowMedia);
        if (!allowMedia) {
            engine_.SetMediaNowPlaying(MediaNowPlaying{});
        }
    }

    void ResetPomodoroToPreset(PomodoroPreset preset) noexcept {
        const PomodoroDurations dur = GetPomodoroDurations(preset, settings_.pomoCustomFocusMin, settings_.pomoCustomBreakMin);
        pomodoro_.active = false;
        pomodoro_.paused = false;
        pomodoro_.phase = PomodoroPhase::Focus;
        pomodoro_.remainingSec = dur.focusSec;
        pomodoro_.totalSec = dur.focusSec;
        pomodoro_.completedSessions = 0;
        pomodoroBaseRemSec_ = dur.focusSec;
    }

    AppSettings BuildPersistableSettings() const noexcept {
        if (!breakAtmosphereApplied_) {
            return settings_;
        }
        AppSettings persist = settings_;
        persist.kind = preBreakSettings_.kind;
        persist.preset = preBreakSettings_.preset;
        persist.particleCount = preBreakSettings_.particleCount;
        persist.fallSpeed = preBreakSettings_.fallSpeed;
        persist.windDirection = preBreakSettings_.windDirection;
        persist.gustiness = preBreakSettings_.gustiness;
        persist.particleSize = preBreakSettings_.particleSize;
        persist.particleOpacity = preBreakSettings_.particleOpacity;
        persist.accumSpeed = preBreakSettings_.accumSpeed;
        persist.maxPileScale = preBreakSettings_.maxPileScale;
        persist.stormLightning = preBreakSettings_.stormLightning;
        persist.ClampRanges();
        return persist;
    }

    void ApplyBreakAtmosphereIfEnabled() noexcept {
        if (!settings_.pomoBreakAtmosphere || settings_.liveWeather || breakAtmosphereApplied_) {
            return;
        }
        preBreakSettings_ = settings_;
        breakAtmosphereApplied_ = true;
        SYSTEMTIME st{};
        GetLocalTime(&st);
        const bool isDay = (st.wHour >= 7 && st.wHour < 19);
        ApplyPresetToSettings(isDay ? PresetId::Sakura : PresetId::Fireflies, settings_);
        ApplyEffectiveEngineSettings();
        SyncAmbientSoundState();
    }

    void RestoreBreakAtmosphereIfNeeded(bool applyToEngine) noexcept {
        if (!breakAtmosphereApplied_) {
            return;
        }
        breakAtmosphereApplied_ = false;
        // Restore only weather atmosphere fields (preserve updated Focus stats & non-weather toggles!).
        settings_.kind = preBreakSettings_.kind;
        settings_.preset = preBreakSettings_.preset;
        settings_.particleCount = preBreakSettings_.particleCount;
        settings_.fallSpeed = preBreakSettings_.fallSpeed;
        settings_.windDirection = preBreakSettings_.windDirection;
        settings_.gustiness = preBreakSettings_.gustiness;
        settings_.particleSize = preBreakSettings_.particleSize;
        settings_.particleOpacity = preBreakSettings_.particleOpacity;
        settings_.accumSpeed = preBreakSettings_.accumSpeed;
        settings_.maxPileScale = preBreakSettings_.maxPileScale;
        settings_.stormLightning = preBreakSettings_.stormLightning;
        settings_.ClampRanges();
        if (applyToEngine) {
            ApplyEffectiveEngineSettings();
            SyncAmbientSoundState();
        }
    }

    void AdvancePomodoroPhase(bool playEffects) noexcept {
        const PomodoroDurations dur = GetPomodoroDurations(settings_.pomodoroPreset, settings_.pomoCustomFocusMin, settings_.pomoCustomBreakMin);
        if (playEffects) {
            if (settings_.ambientChime) {
                ambientSound_.TriggerChime(0.48f);
            }
            if (!overlayClearedForPause_ || pomodoro_.zenFullscreen) {
                engine_.TriggerCelebrationBurst();
            }
        }
        if (pomodoro_.phase == PomodoroPhase::Focus) {
            ++pomodoro_.completedSessions;
            if (playEffects) {
                const uint32_t focusedMin = static_cast<uint32_t>(std::max(1, pomodoro_.totalSec / 60));
                RecordCompletedFocusSession(settings_, focusedMin, QueryTodayYmd());
                config_.SaveImmediate(BuildPersistableSettings());
            }
            if ((pomodoro_.completedSessions % 4) == 0) {
                pomodoro_.phase = PomodoroPhase::LongBreak;
                pomodoro_.totalSec = dur.longBreakSec;
            } else {
                pomodoro_.phase = PomodoroPhase::ShortBreak;
                pomodoro_.totalSec = dur.shortBreakSec;
            }
            ApplyBreakAtmosphereIfEnabled();
        } else {
            pomodoro_.phase = PomodoroPhase::Focus;
            pomodoro_.totalSec = dur.focusSec;
            RestoreBreakAtmosphereIfNeeded(true);
        }
        pomodoro_.remainingSec = pomodoro_.totalSec;
        pomodoroBaseRemSec_ = pomodoro_.totalSec;
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        pomodoroPhaseStartQpc_ = now.QuadPart;
        trayUi_.RequestFlyoutRedraw();
    }

    void UpdateDayNightSchedule(int64_t nowQpc, bool force) noexcept {
        if (!force && qpcFreq_ > 0 && (nowQpc - lastSchedulePollQpc_) < (qpcFreq_ * 30)) {
            return;
        }
        lastSchedulePollQpc_ = nowQpc;

        // Roll over daily Focus stats cleanly at midnight even during multi-day uptime.
        const uint32_t todayYmd = QueryTodayYmd();
        if (settings_.focusLastDayYmd != 0u && settings_.focusLastDayYmd != todayYmd) {
            const uint32_t prevToday = settings_.focusTodayMinutes;
            const uint32_t prevStreak = settings_.focusStreakDays;
            RefreshFocusStatsForDate(settings_, todayYmd);
            if (settings_.focusTodayMinutes != prevToday || settings_.focusStreakDays != prevStreak) {
                trayUi_.RequestFlyoutRedraw();
            }
        }

        if (!settings_.scheduleEnabled || settings_.liveWeather || breakAtmosphereApplied_) {
            if (!settings_.scheduleEnabled || settings_.liveWeather) {
                lastScheduleBucket_ = -1;
            }
            return;
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);
        const int h = static_cast<int>(st.wHour);
        const int dayH = settings_.scheduleDayHour;
        const int nightH = settings_.scheduleNightHour;
        const bool isDay = (dayH < nightH) ? (h >= dayH && h < nightH) : (h >= dayH || h < nightH);
        const int bucket = isDay ? 1 : 0;
        if (bucket != lastScheduleBucket_) {
            lastScheduleBucket_ = bucket;
            const PresetId targetPreset = isDay ? settings_.scheduleDayPreset : settings_.scheduleNightPreset;
            if (settings_.preset != targetPreset) {
                ApplyPresetToSettings(targetPreset, settings_);
                ApplyEffectiveEngineSettings();
                SyncAmbientSoundState();
                trayUi_.UpdateTrayTooltip();
                trayUi_.RequestFlyoutRedraw();
            }
        }
    }

    void ApplyEffectiveEngineSettings() noexcept {
        if (activeAppRule_ == AppRuleAction::Gentle) {
            AppSettings gentle = settings_;
            gentle.particleCount = std::max<uint32_t>(75u, (settings_.particleCount * 35u) / 100u);
            gentle.fallSpeed = std::min(settings_.fallSpeed, 0.72f);
            gentle.gustiness = std::min(settings_.gustiness, 0.25f);
            gentle.stormLightning = false;
            engine_.ApplySettings(gentle);
        } else {
            engine_.ApplySettings(settings_);
        }
    }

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
    int64_t lastAccentPollQpc_ = 0;
    int64_t lastTrayRetryQpc_ = 0;
    int64_t lastFlyoutPollQpc_ = 0;
    int64_t lastFlyoutAnimQpc_ = 0;
    int64_t lastAutoCycleQpc_ = 0;
    int64_t lastTargetReconnectQpc_ = 0;
    float lastAudioEnergy_ = 0.0f;
    float lastAudioBeat_ = 0.0f;
    bool lastAudioSignal_ = false;
    bool lastAmbientDucked_ = false;
    HWND shellFlyoutHwnd_ = nullptr;
    bool RefreshWallpaperAccent(bool force) noexcept {
        uint64_t sig = 0;
        if (!QueryWallpaperSignature(&sig)) {
            return false;
        }
        if (!force && sig != 0 && sig == lastWallpaperSig_) {
            return false;
        }
        lastWallpaperSig_ = sig;
        const uint32_t fresh = ExtractWallpaperAccentRgb(windowsAccentRgb_);
        const bool changed = (fresh != wallpaperAccentRgb_) || force;
        wallpaperAccentRgb_ = fresh;
        engine_.SetWallpaperAccentRgb(wallpaperAccentRgb_);
        return changed;
    }

    uint32_t windowsAccentRgb_ = 0x7DD3FCu;
    uint32_t wallpaperAccentRgb_ = 0x7DD3FCu;
    uint64_t lastWallpaperSig_ = 0;
    int64_t lastWallpaperPollQpc_ = 0;
    AppRuleAction activeAppRule_ = AppRuleAction::None;
    wchar_t lastExternalAppExe_[64]{};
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
    AmbientSoundEngine ambientSound_;
    MediaTracker mediaTracker_;
    LiveWeatherClient liveWeather_;
    UpdateChecker updateChecker_;
    UpdateCheckState lastUpdateState_ = UpdateCheckState::Idle;
    int lastUpdatePct_ = -1;
    mutable wchar_t cachedLiveStatus_[128]{};
    mutable wchar_t cachedUpdateTag_[32]{};
    PomodoroState pomodoro_{};
    bool breakAtmosphereApplied_ = false;
    AppSettings preBreakSettings_{};
    int64_t pomodoroPhaseStartQpc_ = 0;
    double pomodoroBaseRemSec_ = 1500.0;
    int64_t lastSchedulePollQpc_ = 0;
    int lastScheduleBucket_ = -1;
    TrayUI trayUi_;
};

}  // namespace rime

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE /*hPrevInstance*/,
    PWSTR /*pCmdLine*/,
    int /*nCmdShow*/) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Per-session single-instance mutex: allows multi-user Windows sessions cleanly and prevents
    // elevated + unelevated duplicates in the same desktop session.
    HANDLE rawMutex = CreateMutexW(nullptr, FALSE, rime::kMutexNameLocal);
    rime::UniqueHandle instanceMutex(rawMutex);
    if (!instanceMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (SUCCEEDED(coHr)) {
            CoUninitialize();
        }
        return 0;
    }

    int exitCode = 0;
    {
        auto app = std::make_unique<rime::RimeApplication>();
        if (!app->Initialize(hInstance)) {
            app->Shutdown();
            app.reset();
            instanceMutex.Reset();
            if (SUCCEEDED(coHr)) {
                CoUninitialize();
            }
            return 1;
        }

        exitCode = app->Run();
        app->Shutdown();
    }
    instanceMutex.Reset();
    if (SUCCEEDED(coHr)) {
        CoUninitialize();
    }
    return exitCode;
}
