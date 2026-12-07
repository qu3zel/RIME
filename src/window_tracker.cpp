#include "window_tracker.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>

namespace rime {

namespace {
constexpr uintptr_t kDesktopFloorBaseId = 0xF0000001u;
constexpr int kTopSnowOcclusionBandPx = 34;
constexpr int kBottomSnowOcclusionBandPx = 22;

bool EqualsLiteral(const wchar_t* a, const wchar_t* b) noexcept {
    return std::wcscmp(a, b) == 0;
}

bool IsDesktopShellOrTrayClass(const wchar_t* className) noexcept {
    return EqualsLiteral(className, L"Progman") ||
           EqualsLiteral(className, L"WorkerW") ||
           EqualsLiteral(className, L"Shell_TrayWnd") ||
           EqualsLiteral(className, L"Shell_SecondaryTrayWnd");
}

bool IsIgnoredWindowClass(const wchar_t* className) noexcept {
    return IsDesktopShellOrTrayClass(className) ||
           EqualsLiteral(className, L"NotifyIconOverflowWindow") ||
           EqualsLiteral(className, L"TopLevelWindowForOverflowXamlIsland") ||
           EqualsLiteral(className, L"XamlExplorerHostIslandWindow") ||
           EqualsLiteral(className, L"#32768") ||
           EqualsLiteral(className, L"SysShadow") ||
           EqualsLiteral(className, L"tooltips_class32") ||
           EqualsLiteral(className, L"IME") ||
           EqualsLiteral(className, L"MSCTFIME UI");
}

bool GetDwmFrameBounds(HWND hwnd, RECT* outRect) noexcept {
    if (SUCCEEDED(DwmGetWindowAttribute(
            hwnd,
            DWMWA_EXTENDED_FRAME_BOUNDS,
            outRect,
            static_cast<DWORD>(sizeof(RECT))))) {
        return true;
    }
    return GetWindowRect(hwnd, outRect) != FALSE;
}

void QueryProcessExeBaseName(HWND hwnd, wchar_t* outExe, size_t outCount) noexcept {
    if (!outExe || outCount == 0) {
        return;
    }
    outExe[0] = L'\0';

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) {
        return;
    }

    UniqueHandle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!proc) {
        return;
    }

    wchar_t fullPath[MAX_PATH]{};
    DWORD size = MAX_PATH;
    if (QueryFullProcessImageNameW(proc.Get(), 0, fullPath, &size) && size > 0) {
        const wchar_t* slash = std::wcsrchr(fullPath, L'\\');
        const wchar_t* base = slash ? (slash + 1) : fullPath;
        wcsncpy_s(outExe, outCount, base, _TRUNCATE);
    }
}
}  // namespace

WindowTracker* WindowTracker::instance_ = nullptr;

WindowTracker::~WindowTracker() noexcept {
    Shutdown();
}

bool WindowTracker::Initialize(HWND overlayHwnd, HWND trayHwnd) noexcept {
    overlayHwnd_ = overlayHwnd;
    trayHwnd_ = trayHwnd;
    instance_ = this;

    const DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;

    hooks_[0] = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND,
        EVENT_SYSTEM_FOREGROUND,
        nullptr,
        &WindowTracker::StaticWinEventProc,
        0,
        0,
        flags);

    hooks_[1] = SetWinEventHook(
        EVENT_SYSTEM_MOVESIZESTART,
        EVENT_SYSTEM_MOVESIZEEND,
        nullptr,
        &WindowTracker::StaticWinEventProc,
        0,
        0,
        flags);

    hooks_[2] = SetWinEventHook(
        EVENT_SYSTEM_MINIMIZESTART,
        EVENT_SYSTEM_MINIMIZEEND,
        nullptr,
        &WindowTracker::StaticWinEventProc,
        0,
        0,
        flags);

    hooks_[3] = SetWinEventHook(
        EVENT_OBJECT_DESTROY,
        EVENT_OBJECT_HIDE,
        nullptr,
        &WindowTracker::StaticWinEventProc,
        0,
        0,
        flags);

    hooks_[4] = SetWinEventHook(
        EVENT_OBJECT_LOCATIONCHANGE,
        EVENT_OBJECT_LOCATIONCHANGE,
        nullptr,
        &WindowTracker::StaticWinEventProc,
        0,
        0,
        flags);

    dirty_ = true;
    return true;
}

void WindowTracker::Shutdown() noexcept {
    for (HWINEVENTHOOK& hook : hooks_) {
        if (hook) {
            UnhookWinEvent(hook);
            hook = nullptr;
        }
    }
    if (instance_ == this) {
        instance_ = nullptr;
    }
}

bool WindowTracker::IsOwnWindow(HWND hwnd) const noexcept {
    return hwnd == overlayHwnd_ || hwnd == trayHwnd_ || (settingsHwnd_ != nullptr && hwnd == settingsHwnd_);
}

void CALLBACK WindowTracker::StaticWinEventProc(
    HWINEVENTHOOK /*hWinEventHook*/,
    DWORD event,
    HWND hwnd,
    LONG idObject,
    LONG idChild,
    DWORD /*idEventThread*/,
    DWORD /*dwmsEventTime*/) noexcept {
    if (instance_) {
        instance_->OnWinEvent(event, hwnd, idObject, idChild);
    }
}

void WindowTracker::OnWinEvent(DWORD event, HWND hwnd, LONG idObject, LONG idChild) noexcept {
    if (!hwnd || IsOwnWindow(hwnd)) {
        return;
    }

    if (event >= EVENT_OBJECT_CREATE) {
        if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) {
            return;
        }
        if (event == EVENT_OBJECT_LOCATIONCHANGE) {
            const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            if ((style & WS_CHILD) != 0) {
                return;
            }
        }
    }

    dirty_ = true;
    if (event == EVENT_SYSTEM_FOREGROUND ||
        event == EVENT_SYSTEM_MINIMIZESTART ||
        event == EVENT_SYSTEM_MINIMIZEEND) {
        foregroundChanged_ = true;
        lastFullscreenCheckQpc_ = 0;  // Trigger immediate fullscreen re-evaluation
    }
}

bool WindowTracker::Update(
    int64_t nowQpc,
    int64_t qpcFreq,
    const VirtualScreenBounds& screenBounds,
    bool forceRefresh) noexcept {
    // SetWinEventHook delivers real-time 0ms window events; relax idle UIPI fallback to ~300 ms
    // to minimize background DWM / EnumWindows overhead when windows are stationary.
    const int64_t fallbackInterval = (qpcFreq > 0) ? ((qpcFreq * 3) / 10) : 0;
    const bool fallbackDue = (lastSnapshotQpc_ == 0) ||
                             (fallbackInterval > 0 && (nowQpc - lastSnapshotQpc_) >= fallbackInterval);

    if (!forceRefresh && !dirty_ && !fallbackDue) {
        return false;
    }

    if (lastSnapshotQpc_ > 0 && qpcFreq > 0 && nowQpc > lastSnapshotQpc_) {
        const float rawElapsed = static_cast<float>(nowQpc - lastSnapshotQpc_) / static_cast<float>(qpcFreq);
        lastSnapshotDeltaSec_ = std::clamp(rawElapsed, 0.004f, 0.35f);
    } else {
        lastSnapshotDeltaSec_ = 1.0f / 60.0f;
    }

    dirty_ = false;
    lastSnapshotQpc_ = nowQpc;
    cachedScreenBounds_ = screenBounds;

    // Cache monitor/taskbar geometry; refresh immediately on display/workarea change or every ~2s.
    const int64_t monitorInterval = (qpcFreq > 0) ? (qpcFreq * 2) : 0;
    if (forceRefresh || monitorCount_ == 0 || lastMonitorQueryQpc_ == 0 ||
        (monitorInterval > 0 && (nowQpc - lastMonitorQueryQpc_) >= monitorInterval)) {
        lastMonitorQueryQpc_ = nowQpc;
        QueryMonitors();
    }

    RebuildSnapshot(screenBounds);
    return true;
}

bool WindowTracker::IsTrackableWindow(HWND hwnd, RECT* outBounds, bool* outMaximized) const noexcept {
    if (!hwnd || IsOwnWindow(hwnd)) {
        return false;
    }
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);

    if ((style & WS_CHILD) != 0) {
        return false;
    }

    // Ignore click-through transparent overlays.
    if ((exStyle & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) == (WS_EX_LAYERED | WS_EX_TRANSPARENT)) {
        return false;
    }

    if ((exStyle & WS_EX_TOOLWINDOW) != 0 && (exStyle & WS_EX_APPWINDOW) == 0) {
        if ((style & WS_CAPTION) != WS_CAPTION) {
            return false;
        }
    }

    if ((exStyle & WS_EX_NOACTIVATE) != 0 && (exStyle & WS_EX_APPWINDOW) == 0 && (style & WS_CAPTION) != WS_CAPTION) {
        return false;
    }

    wchar_t className[64]{};
    if (GetClassNameW(hwnd, className, static_cast<int>(std::size(className))) > 0) {
        if (IsIgnoredWindowClass(className)) {
            return false;
        }
    }

    RECT bounds{};
    if (!GetDwmFrameBounds(hwnd, &bounds)) {
        return false;
    }

    const int w = bounds.right - bounds.left;
    const int h = bounds.bottom - bounds.top;
    if (w < 40 || h < 24) {
        return false;
    }

    if (cachedScreenBounds_.width > 0 && cachedScreenBounds_.height > 0) {
        if (bounds.right <= cachedScreenBounds_.left ||
            bounds.left >= cachedScreenBounds_.Right() ||
            bounds.bottom <= cachedScreenBounds_.top ||
            bounds.top >= cachedScreenBounds_.Bottom()) {
            return false;
        }
    }

    *outBounds = bounds;
    *outMaximized = (IsZoomed(hwnd) != FALSE);
    return true;
}

BOOL CALLBACK WindowTracker::StaticEnumWindowsProc(HWND hwnd, LPARAM lParam) noexcept {
    auto* self = reinterpret_cast<WindowTracker*>(lParam);
    if (self->currWindowCount_ >= kMaxTrackedWindows) {
        return FALSE;
    }

    RECT bounds{};
    bool isMaximized = false;
    if (self->IsTrackableWindow(hwnd, &bounds, &isMaximized)) {
        self->currWindows_[self->currWindowCount_++] = {hwnd, bounds, isMaximized};
    }
    return TRUE;
}

BOOL CALLBACK WindowTracker::StaticEnumSelectableProc(HWND hwnd, LPARAM lParam) noexcept {
    auto* self = reinterpret_cast<WindowTracker*>(lParam);
    if (self->selectableCount_ >= kMaxSelectableWindows) {
        return FALSE;
    }

    RECT bounds{};
    bool isMaximized = false;
    if (!self->IsTrackableWindow(hwnd, &bounds, &isMaximized)) {
        return TRUE;
    }

    wchar_t rawTitle[128]{};
    const int titleLen = GetWindowTextW(hwnd, rawTitle, static_cast<int>(std::size(rawTitle)));
    wchar_t exeName[48]{};
    QueryProcessExeBaseName(hwnd, exeName, std::size(exeName));

    // Require at least a visible window title or process executable name.
    if (titleLen <= 0 && exeName[0] == L'\0') {
        return TRUE;
    }

    SelectableWindowEntry& entry = self->selectableWindows_[self->selectableCount_++];
    entry.hwnd = hwnd;

    if (titleLen > 0) {
        // Truncate overly long window titles cleanly with ellipsis.
        if (titleLen > 52) {
            wcsncpy_s(entry.title, rawTitle, 49);
            wcscat_s(entry.title, L"...");
        } else {
            wcsncpy_s(entry.title, rawTitle, _TRUNCATE);
        }
    } else {
        wcsncpy_s(entry.title, L"Untitled Window", _TRUNCATE);
    }

    wcsncpy_s(entry.exeName, exeName, _TRUNCATE);

    if (entry.exeName[0] != L'\0') {
        swprintf_s(entry.displayLabel, L"%s (%s)", entry.title, entry.exeName);
    } else {
        wcsncpy_s(entry.displayLabel, entry.title, _TRUNCATE);
    }
    return TRUE;
}

uint32_t WindowTracker::RefreshSelectableWindows() noexcept {
    selectableCount_ = 0;
    EnumWindows(&WindowTracker::StaticEnumSelectableProc, reinterpret_cast<LPARAM>(this));
    return selectableCount_;
}

bool WindowTracker::IsFullscreenAppActive(int64_t nowQpc, int64_t qpcFreq, bool forceCheck) noexcept {
    const int64_t interval = (qpcFreq > 0) ? (qpcFreq / 4) : 0;  // 250 ms throttle
    if (!forceCheck && lastFullscreenCheckQpc_ != 0 && interval > 0 &&
        (nowQpc - lastFullscreenCheckQpc_) < interval) {
        return cachedFullscreenActive_;
    }

    lastFullscreenCheckQpc_ = nowQpc;
    cachedFullscreenActive_ = EvaluateFullscreenNow();
    return cachedFullscreenActive_;
}

bool WindowTracker::EvaluateFullscreenNow() const noexcept {
    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    const bool hasQuns = SUCCEEDED(SHQueryUserNotificationState(&quns));
    if (hasQuns && quns == QUNS_RUNNING_D3D_FULL_SCREEN) {
        return true;
    }

    const HWND fg = GetForegroundWindow();
    if (!fg || IsOwnWindow(fg) || !IsWindowVisible(fg) || IsIconic(fg)) {
        return false;
    }

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    wchar_t className[64]{};
    if (GetClassNameW(fg, className, static_cast<int>(std::size(className))) > 0) {
        if (IsDesktopShellOrTrayClass(className) || IsIgnoredWindowClass(className)) {
            return false;
        }
    }

    const HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!mon) {
        return false;
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return false;
    }

    RECT bounds{};
    if (!GetDwmFrameBounds(fg, &bounds)) {
        return false;
    }

    const bool coversMonitor =
        (bounds.left <= mi.rcMonitor.left + 1) &&
        (bounds.top <= mi.rcMonitor.top + 1) &&
        (bounds.right >= mi.rcMonitor.right - 1) &&
        (bounds.bottom >= mi.rcMonitor.bottom - 1);

    if (!coversMonitor) {
        return false;
    }

    // Avoid false positives when taskbar is set to auto-hide (rcWork == rcMonitor) and a standard
    // captioned desktop window is merely maximized rather than running borderless fullscreen.
    const LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    const bool hasStandardCaption = ((style & WS_CAPTION) == WS_CAPTION);
    if (hasStandardCaption && IsZoomed(fg)) {
        return false;
    }

    if (hasQuns && (quns == QUNS_BUSY || quns == QUNS_PRESENTATION_MODE)) {
        return true;
    }
    return !hasStandardCaption;
}

BOOL CALLBACK WindowTracker::StaticEnumMonitorsProc(
    HMONITOR hMonitor,
    HDC /*hdcMonitor*/,
    LPRECT /*lprcMonitor*/,
    LPARAM dwData) noexcept {
    auto* self = reinterpret_cast<WindowTracker*>(dwData);
    if (self->monitorCount_ >= kMaxMonitors) {
        return FALSE;
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMonitor, &mi)) {
        MonitorFloorInfo info{};
        info.hMonitor = hMonitor;
        info.monitorRect = mi.rcMonitor;
        info.workRect = mi.rcWork;
        info.floorY = mi.rcWork.bottom;
        self->monitors_[self->monitorCount_++] = info;
    }
    return TRUE;
}

void WindowTracker::QueryMonitors() noexcept {
    monitorCount_ = 0;
    EnumDisplayMonitors(nullptr, nullptr, &WindowTracker::StaticEnumMonitorsProc, reinterpret_cast<LPARAM>(this));

    if (monitorCount_ == 0) {
        RECT workRect{};
        if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &workRect, 0)) {
            workRect = {
                cachedScreenBounds_.left,
                cachedScreenBounds_.top,
                cachedScreenBounds_.Right(),
                cachedScreenBounds_.Bottom()
            };
        }
        MonitorFloorInfo fallback{};
        fallback.monitorRect = {
            cachedScreenBounds_.left,
            cachedScreenBounds_.top,
            cachedScreenBounds_.Right(),
            cachedScreenBounds_.Bottom()
        };
        fallback.workRect = workRect;
        fallback.floorY = workRect.bottom;
        monitors_[monitorCount_++] = fallback;
    }

    const wchar_t* trayClasses[] = {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"};
    for (const wchar_t* trayClass : trayClasses) {
        HWND trayHwnd = nullptr;
        while ((trayHwnd = FindWindowExW(nullptr, trayHwnd, trayClass, nullptr)) != nullptr) {
            if (!IsWindowVisible(trayHwnd)) {
                continue;
            }
            RECT trayRect{};
            if (!GetDwmFrameBounds(trayHwnd, &trayRect)) {
                continue;
            }
            const int trayMidX = (trayRect.left + trayRect.right) / 2;
            for (uint32_t m = 0; m < monitorCount_; ++m) {
                auto& mon = monitors_[m];
                const int monHeight = mon.monitorRect.bottom - mon.monitorRect.top;
                if (trayMidX >= mon.monitorRect.left && trayMidX < mon.monitorRect.right) {
                    if (trayRect.top >= mon.monitorRect.top + (monHeight * 2) / 3 &&
                        trayRect.bottom >= mon.monitorRect.bottom - 4 &&
                        trayRect.top < mon.monitorRect.bottom) {
                        mon.floorY = std::min<int>(mon.floorY, trayRect.top);
                    }
                }
            }
        }
    }
}

bool WindowTracker::IsPointInAnyMonitor(int x, int y) const noexcept {
    for (uint32_t m = 0; m < monitorCount_; ++m) {
        const RECT& r = monitors_[m].monitorRect;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
            return true;
        }
    }
    return false;
}

int WindowTracker::FindFloorYForWindow(const RECT& winBounds) const noexcept {
    const int midX = (winBounds.left + winBounds.right) / 2;
    const int midY = (winBounds.top + winBounds.bottom) / 2;

    for (uint32_t m = 0; m < monitorCount_; ++m) {
        const RECT& r = monitors_[m].monitorRect;
        if (midX >= r.left && midX < r.right && midY >= r.top && midY < r.bottom) {
            return monitors_[m].floorY;
        }
    }
    return cachedScreenBounds_.Bottom();
}

void WindowTracker::RebuildSnapshot(const VirtualScreenBounds& screenBounds) noexcept {
    prevWindows_ = currWindows_;
    prevWindowCount_ = currWindowCount_;

    currWindowCount_ = 0;
    EnumWindows(&WindowTracker::StaticEnumWindowsProc, reinterpret_cast<LPARAM>(this));

    ComputeDiffs();

    surfaceCount_ = 0;
    const int vLeft = screenBounds.left;
    const int vRight = screenBounds.Right();

    // 1. Build tracked window surfaces in top-to-bottom Z-order and subtract higher-Z occluders.
    for (uint32_t i = 0; i < currWindowCount_ && surfaceCount_ < kMaxSurfaces; ++i) {
        const RawWindowEntry& entry = currWindows_[i];
        TrackedSurface surf{};
        surf.hwnd = entry.hwnd;
        surf.bounds = entry.bounds;
        surf.isDesktopFloor = false;

        const int clampedLeft = std::max<int>(vLeft, entry.bounds.left);
        const int clampedRight = std::min<int>(vRight, entry.bounds.right);

        if (clampedRight > clampedLeft) {
            const int midX = (clampedLeft + clampedRight) / 2;
            const bool spaceAboveTop = IsPointInAnyMonitor(midX, entry.bounds.top - 3);

            if (!entry.isMaximized && spaceAboveTop) {
                surf.topExposed.ResetSingle(clampedLeft, clampedRight);
                for (uint32_t j = 0; j < i; ++j) {
                    const RECT& occ = currWindows_[j].bounds;
                    if (occ.bottom > entry.bounds.top - kTopSnowOcclusionBandPx &&
                        occ.top <= entry.bounds.top + 4) {
                        surf.topExposed.Subtract(occ.left, occ.right);
                    }
                }
            }

            const int floorY = FindFloorYForWindow(entry.bounds);
            if (!entry.isMaximized &&
                entry.bounds.bottom <= floorY - 3 &&
                entry.bounds.bottom > screenBounds.top + 12) {
                surf.bottomExposed.ResetSingle(clampedLeft, clampedRight);
                for (uint32_t j = 0; j < i; ++j) {
                    const RECT& occ = currWindows_[j].bounds;
                    if (occ.bottom > entry.bounds.bottom - kBottomSnowOcclusionBandPx &&
                        occ.top <= entry.bounds.bottom + 2) {
                        surf.bottomExposed.Subtract(occ.left, occ.right);
                    }
                }
            }
        }

        surfaces_[surfaceCount_++] = surf;
    }

    // 2. Append persistent Desktop / Taskbar floor surfaces per monitor.
    for (uint32_t m = 0; m < monitorCount_ && surfaceCount_ < kMaxSurfaces; ++m) {
        const MonitorFloorInfo& mon = monitors_[m];
        TrackedSurface floorSurf{};
        floorSurf.hwnd = reinterpret_cast<HWND>(kDesktopFloorBaseId + m);
        floorSurf.bounds = {
            mon.monitorRect.left,
            mon.floorY,
            mon.monitorRect.right,
            mon.monitorRect.bottom
        };
        floorSurf.isDesktopFloor = true;

        const int clampedLeft = std::max<int>(vLeft, mon.monitorRect.left);
        const int clampedRight = std::min<int>(vRight, mon.monitorRect.right);
        floorSurf.topExposed.ResetSingle(clampedLeft, clampedRight);

        for (uint32_t j = 0; j < currWindowCount_; ++j) {
            const RECT& occ = currWindows_[j].bounds;
            if (occ.top < mon.floorY - 8 && occ.bottom > mon.floorY + 6) {
                floorSurf.topExposed.Subtract(occ.left, occ.right);
            }
        }

        surfaces_[surfaceCount_++] = floorSurf;
    }
}

void WindowTracker::ComputeDiffs() noexcept {
    for (uint32_t p = 0; p < prevWindowCount_; ++p) {
        const RawWindowEntry& prev = prevWindows_[p];
        const RawWindowEntry* match = nullptr;

        for (uint32_t c = 0; c < currWindowCount_; ++c) {
            if (currWindows_[c].hwnd == prev.hwnd) {
                match = &currWindows_[c];
                break;
            }
        }

        if (!match) {
            if (diffCount_ < kMaxDiffs) {
                WindowEventDiff d{};
                d.type = WindowDiffType::Vanished;
                d.hwnd = prev.hwnd;
                d.oldBounds = prev.bounds;
                diffs_[diffCount_++] = d;
            }
            continue;
        }

        const int prevW = prev.bounds.right - prev.bounds.left;
        const int prevH = prev.bounds.bottom - prev.bounds.top;
        const int currW = match->bounds.right - match->bounds.left;
        const int currH = match->bounds.bottom - match->bounds.top;
        const int dx = match->bounds.left - prev.bounds.left;
        const int dy = match->bounds.top - prev.bounds.top;

        if (prevW != currW || prevH != currH) {
            if (diffCount_ < kMaxDiffs) {
                WindowEventDiff d{};
                d.type = WindowDiffType::Resized;
                d.hwnd = prev.hwnd;
                d.oldBounds = prev.bounds;
                d.newBounds = match->bounds;
                d.dx = dx;
                d.dy = dy;
                diffs_[diffCount_++] = d;
            }
        } else if (dx != 0 || dy != 0) {
            if (diffCount_ < kMaxDiffs) {
                WindowEventDiff d{};
                d.type = WindowDiffType::Moved;
                d.hwnd = prev.hwnd;
                d.oldBounds = prev.bounds;
                d.newBounds = match->bounds;
                d.dx = dx;
                d.dy = dy;
                diffs_[diffCount_++] = d;
            }
        }
    }
}

}  // namespace rime
