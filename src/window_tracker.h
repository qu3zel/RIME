#pragma once

#include "types.h"

namespace rime {

class WindowTracker {
public:
    static constexpr size_t kMaxTrackedWindows = 64;
    static constexpr size_t kMaxMonitors = 8;
    static constexpr size_t kMaxSurfaces = kMaxTrackedWindows + kMaxMonitors;
    static constexpr size_t kMaxDiffs = 64;
    static constexpr size_t kMaxSelectableWindows = 36;
    static constexpr size_t kMaxShellOccluders = 16;

    WindowTracker() noexcept = default;
    ~WindowTracker() noexcept;

    WindowTracker(const WindowTracker&) = delete;
    WindowTracker& operator=(const WindowTracker&) = delete;

    bool Initialize(HWND overlayHwnd, HWND trayHwnd) noexcept;
    void SetSettingsHwnd(HWND settingsHwnd) noexcept { settingsHwnd_ = settingsHwnd; }
    // Temporarily pauses the system-wide EVENT_OBJECT_LOCATIONCHANGE hook while paused so mouse
    // movements in fullscreen games or on desktop never wake the idle message loop.
    void SetLocationHookPaused(bool paused) noexcept;
    void Shutdown() noexcept;

    // Updates tracked windows & occlusion spans only when WinEvent triggers fire,
    // forceRefresh is requested, or the lightweight fallback interval elapses.
    bool Update(
        int64_t nowQpc,
        int64_t qpcFreq,
        const VirtualScreenBounds& screenBounds,
        bool forceRefresh = false) noexcept;

    // Populates the user-facing list of visible top-level windows (title + executable name)
    // for the Target Window dropdown.
    uint32_t RefreshSelectableWindows() noexcept;
    const SelectableWindowEntry* GetSelectableWindows() const noexcept { return selectableWindows_.data(); }
    uint32_t GetSelectableWindowCount() const noexcept { return selectableCount_; }

    // Reliable fullscreen app/game detector combining SHQueryUserNotificationState with
    // foreground window vs. physical monitor bounds (ignoring desktop shell windows).
    bool IsFullscreenAppActive(int64_t nowQpc, int64_t qpcFreq, bool forceCheck = false) noexcept;

    const TrackedSurface* GetSurfaces() const noexcept { return surfaces_.data(); }
    uint32_t GetSurfaceCount() const noexcept { return surfaceCount_; }

    const WindowEventDiff* GetDiffs() const noexcept { return diffs_.data(); }
    uint32_t GetDiffCount() const noexcept { return diffCount_; }
    float GetLastSnapshotDeltaSec() const noexcept { return lastSnapshotDeltaSec_; }
    void ClearDiffs() noexcept { diffCount_ = 0; }

    bool ConsumeForegroundChangeFlag() noexcept {
        const bool v = foregroundChanged_;
        foregroundChanged_ = false;
        return v;
    }

    uint32_t GetMonitorCount() const noexcept { return monitorCount_; }
    bool GetMonitorBoundsByIndex(int32_t monitorIndex, RECT* outMonRect, RECT* outWorkRect) const noexcept;
    void QueryForegroundExeName(wchar_t* outExe, size_t outCount) const noexcept;

    // Refreshes currently visible shell popups/flyouts (System Tray overflow, Quick Settings,
    // Calendar, Start, Search, Context Menus, and Rime's Settings Flyout) for pixel-perfect
    // Direct2D occlusion and Z-order layering. Returns true if occluders changed.
    bool RefreshShellOccluders(const VirtualScreenBounds& screenBounds) noexcept;
    const RECT* GetShellOccluders() const noexcept { return shellOccluders_.data(); }
    uint32_t GetShellOccluderCount() const noexcept { return shellOccluderCount_; }
    const RECT* GetTaskbarRects() const noexcept { return taskbarRects_.data(); }
    uint32_t GetTaskbarRectCount() const noexcept { return taskbarRectCount_; }

    // Returns the topmost visible external shell flyout that must stay ABOVE the weather overlay.
    HWND QueryShellFlyout() const noexcept { return topShellFlyoutHwnd_; }

private:
    struct RawWindowEntry {
        HWND hwnd = nullptr;
        RECT bounds{0, 0, 0, 0};
        bool isMaximized = false;
    };

    struct MonitorFloorInfo {
        HMONITOR hMonitor = nullptr;
        RECT monitorRect{0, 0, 0, 0};
        RECT workRect{0, 0, 0, 0};
        int floorY = 0;
        bool isPrimary = false;
    };

    static void CALLBACK StaticWinEventProc(
        HWINEVENTHOOK hWinEventHook,
        DWORD event,
        HWND hwnd,
        LONG idObject,
        LONG idChild,
        DWORD idEventThread,
        DWORD dwmsEventTime) noexcept;

    static BOOL CALLBACK StaticEnumWindowsProc(HWND hwnd, LPARAM lParam) noexcept;
    static BOOL CALLBACK StaticEnumShellOccludersProc(HWND hwnd, LPARAM lParam) noexcept;
    static BOOL CALLBACK StaticEnumSelectableProc(HWND hwnd, LPARAM lParam) noexcept;
    static BOOL CALLBACK StaticEnumMonitorsProc(
        HMONITOR hMonitor,
        HDC hdcMonitor,
        LPRECT lprcMonitor,
        LPARAM dwData) noexcept;

    void OnWinEvent(DWORD event, HWND hwnd, LONG idObject, LONG idChild) noexcept;
    bool IsOwnWindow(HWND hwnd) const noexcept;
    bool IsTrackableWindow(HWND hwnd, RECT* outBounds, bool* outMaximized) const noexcept;
    bool IsShellPopupOccluder(HWND hwnd, RECT* outBounds, bool* outIsExternalFlyout) const noexcept;
    bool IsNearlyFullMonitor(const RECT& r) const noexcept;
    void QueryMonitors() noexcept;
    bool IsPointInAnyMonitor(int x, int y) const noexcept;
    int FindFloorYForWindow(const RECT& winBounds) const noexcept;
    void RebuildSnapshot(const VirtualScreenBounds& screenBounds) noexcept;
    void ComputeDiffs() noexcept;
    bool EvaluateFullscreenNow() const noexcept;

    static WindowTracker* instance_;

    HWND overlayHwnd_ = nullptr;
    HWND trayHwnd_ = nullptr;
    HWND settingsHwnd_ = nullptr;
    std::array<HWINEVENTHOOK, 5> hooks_{};

    bool dirty_ = true;
    bool foregroundChanged_ = false;
    bool locationHookPaused_ = false;
    int64_t lastSnapshotQpc_ = 0;
    int64_t lastMonitorQueryQpc_ = 0;
    float lastSnapshotDeltaSec_ = 1.0f / 60.0f;

    bool cachedFullscreenActive_ = false;
    int64_t lastFullscreenCheckQpc_ = 0;

    VirtualScreenBounds cachedScreenBounds_{};

    std::array<MonitorFloorInfo, kMaxMonitors> monitors_{};
    uint32_t monitorCount_ = 0;

    std::array<RawWindowEntry, kMaxTrackedWindows> prevWindows_{};
    uint32_t prevWindowCount_ = 0;

    std::array<RawWindowEntry, kMaxTrackedWindows> currWindows_{};
    uint32_t currWindowCount_ = 0;

    std::array<TrackedSurface, kMaxSurfaces> surfaces_{};
    uint32_t surfaceCount_ = 0;

    std::array<WindowEventDiff, kMaxDiffs> diffs_{};
    uint32_t diffCount_ = 0;

    std::array<SelectableWindowEntry, kMaxSelectableWindows> selectableWindows_{};
    uint32_t selectableCount_ = 0;

    std::array<RECT, kMaxShellOccluders> shellOccluders_{};
    uint32_t shellOccluderCount_ = 0;
    std::array<RECT, kMaxShellOccluders> pendingShellOccluders_{};
    uint32_t pendingShellOccluderCount_ = 0;
    HWND topShellFlyoutHwnd_ = nullptr;
    HWND pendingTopShellFlyoutHwnd_ = nullptr;

    std::array<RECT, kMaxMonitors> taskbarRects_{};
    uint32_t taskbarRectCount_ = 0;
};

}  // namespace rime
