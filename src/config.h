#pragma once

#include "types.h"

namespace rime {

class ConfigManager {
public:
    ConfigManager() noexcept;
    ~ConfigManager() noexcept = default;

    ConfigManager(const ConfigManager&) = delete;
    ConfigManager& operator=(const ConfigManager&) = delete;

    // Resolves `<exe_dir>\rime.ini` and loads saved settings if the file exists.
    bool Load(AppSettings& inOutSettings) noexcept;

    // Marks settings dirty; flushes to disk once 500 ms have elapsed without further edits.
    void ScheduleSave(const AppSettings& settings, int64_t nowQpc) noexcept;

    // Checks debounce deadline and writes to disk if due.
    void FlushIfDue(int64_t nowQpc, int64_t qpcFreq) noexcept;

    // Immediately writes pending changes to `rime.ini` (called on shutdown).
    bool SaveImmediate(const AppSettings& settings) noexcept;
    void FlushImmediate() noexcept;

    const wchar_t* GetIniPath() const noexcept { return iniPath_; }

    // Safe HKCU\Software\Microsoft\Windows\CurrentVersion\Run helpers.
    static bool IsStartWithWindowsEnabled() noexcept;
    static bool SetStartWithWindows(bool enabled) noexcept;

private:
    void ResolvePaths() noexcept;

    wchar_t iniPath_[MAX_PATH]{};
    bool pathResolved_ = false;

    bool savePending_ = false;
    int64_t lastDirtyQpc_ = 0;
    AppSettings stagedSettings_{};
};

}  // namespace rime
