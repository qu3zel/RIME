#include "config.h"

#include <shlobj.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

namespace rime {

namespace {
constexpr wchar_t kRunRegistrySubKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunRegistryValueName[] = L"Rime";

const char* TrimLeft(const char* s) noexcept {
    while (*s == ' ' || *s == '\t' || *s == '\r') {
        ++s;
    }
    return s;
}

void TrimRight(char* s) noexcept {
    size_t len = std::strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
}

bool EqualsIgnoreCaseAscii(const char* a, const char* b) noexcept {
    while (*a && *b) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool ParseBoolValue(const char* val, bool fallback) noexcept {
    if (EqualsIgnoreCaseAscii(val, "1") ||
        EqualsIgnoreCaseAscii(val, "true") ||
        EqualsIgnoreCaseAscii(val, "yes") ||
        EqualsIgnoreCaseAscii(val, "on")) {
        return true;
    }
    if (EqualsIgnoreCaseAscii(val, "0") ||
        EqualsIgnoreCaseAscii(val, "false") ||
        EqualsIgnoreCaseAscii(val, "no") ||
        EqualsIgnoreCaseAscii(val, "off")) {
        return false;
    }
    return fallback;
}

const char* WeatherKindToName(WeatherKind k) noexcept {
    switch (k) {
        case WeatherKind::Rain:   return "Rain";
        case WeatherKind::Leaves: return "Leaves";
        case WeatherKind::Sakura: return "Sakura";
        case WeatherKind::Embers: return "Embers";
        case WeatherKind::Snow:
        default:                  return "Snow";
    }
}

WeatherKind NameToWeatherKind(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Rain"))   return WeatherKind::Rain;
    if (EqualsIgnoreCaseAscii(val, "Leaves")) return WeatherKind::Leaves;
    if (EqualsIgnoreCaseAscii(val, "Sakura")) return WeatherKind::Sakura;
    if (EqualsIgnoreCaseAscii(val, "Embers")) return WeatherKind::Embers;
    return WeatherKind::Snow;
}

const char* PresetToName(PresetId p) noexcept {
    switch (p) {
        case PresetId::GentleSnow:   return "GentleSnow";
        case PresetId::HeavySnow:    return "HeavySnow";
        case PresetId::Blizzard:     return "Blizzard";
        case PresetId::LightRain:    return "LightRain";
        case PresetId::HeavyStorm:   return "HeavyStorm";
        case PresetId::AutumnLeaves: return "AutumnLeaves";
        case PresetId::Sakura:       return "Sakura";
        case PresetId::NightEmbers:  return "NightEmbers";
        case PresetId::Custom:
        default:                     return "Custom";
    }
}

PresetId NameToPreset(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "GentleSnow"))   return PresetId::GentleSnow;
    if (EqualsIgnoreCaseAscii(val, "HeavySnow"))    return PresetId::HeavySnow;
    if (EqualsIgnoreCaseAscii(val, "Blizzard"))     return PresetId::Blizzard;
    if (EqualsIgnoreCaseAscii(val, "LightRain"))    return PresetId::LightRain;
    if (EqualsIgnoreCaseAscii(val, "HeavyStorm"))   return PresetId::HeavyStorm;
    if (EqualsIgnoreCaseAscii(val, "AutumnLeaves")) return PresetId::AutumnLeaves;
    if (EqualsIgnoreCaseAscii(val, "Sakura"))       return PresetId::Sakura;
    if (EqualsIgnoreCaseAscii(val, "NightEmbers"))  return PresetId::NightEmbers;
    return PresetId::Custom;
}

const char* AudioVizPosToName(AudioVizPosition p) noexcept {
    switch (p) {
        case AudioVizPosition::Off:         return "Off";
        case AudioVizPosition::TopLeft:     return "TopLeft";
        case AudioVizPosition::TopRight:    return "TopRight";
        case AudioVizPosition::BottomLeft:  return "BottomLeft";
        case AudioVizPosition::BottomRight:
        default:                            return "BottomRight";
    }
}

AudioVizPosition NameToAudioVizPos(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Off"))         return AudioVizPosition::Off;
    if (EqualsIgnoreCaseAscii(val, "TopLeft"))     return AudioVizPosition::TopLeft;
    if (EqualsIgnoreCaseAscii(val, "TopRight"))    return AudioVizPosition::TopRight;
    if (EqualsIgnoreCaseAscii(val, "BottomLeft"))  return AudioVizPosition::BottomLeft;
    if (EqualsIgnoreCaseAscii(val, "BottomRight")) return AudioVizPosition::BottomRight;
    return AudioVizPosition::BottomRight;
}
}  // namespace

ConfigManager::ConfigManager() noexcept {
    ResolvePaths();
}

void ConfigManager::ResolvePaths() noexcept {
    if (pathResolved_) {
        return;
    }

    // 1. Resolve primary AppData location: %LOCALAPPDATA%\Rime\rime.ini
    wchar_t baseDir[MAX_PATH]{};
    bool hasBaseDir = false;

    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, baseDir)) &&
        baseDir[0] != L'\0') {
        hasBaseDir = true;
    } else {
        const DWORD envLen = GetEnvironmentVariableW(L"LOCALAPPDATA", baseDir, MAX_PATH);
        if (envLen > 0 && envLen < MAX_PATH) {
            hasBaseDir = true;
        }
    }

    if (!hasBaseDir) {
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, baseDir)) &&
            baseDir[0] != L'\0') {
            hasBaseDir = true;
        } else {
            const DWORD tempLen = GetTempPathW(MAX_PATH, baseDir);
            if (tempLen > 0 && tempLen < MAX_PATH) {
                hasBaseDir = true;
            }
        }
    }

    if (hasBaseDir) {
        size_t len = std::wcslen(baseDir);
        while (len > 0 && (baseDir[len - 1] == L'\\' || baseDir[len - 1] == L'/')) {
            baseDir[--len] = L'\0';
        }
        swprintf_s(iniDir_, L"%s\\Rime", baseDir);
        swprintf_s(iniPath_, L"%s\\rime.ini", iniDir_);
    } else {
        iniDir_[0] = L'\0';
        wcsncpy_s(iniPath_, L"rime.ini", _TRUNCATE);
    }

    // 2. Resolve optional legacy `<exe_dir>\rime.ini` strictly for one-time read migration.
    wchar_t exePath[MAX_PATH]{};
    const DWORD exeLen = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (exeLen > 0 && exeLen < MAX_PATH) {
        wchar_t* lastSlash = std::wcsrchr(exePath, L'\\');
        wchar_t* lastFwd = std::wcsrchr(exePath, L'/');
        wchar_t* sep = (lastSlash > lastFwd) ? lastSlash : lastFwd;
        if (sep) {
            *(sep + 1) = L'\0';
            swprintf_s(legacyIniPath_, L"%srime.ini", exePath);
        }
    }

    pathResolved_ = true;
}

bool ConfigManager::EnsureConfigDirectory() const noexcept {
    if (iniDir_[0] == L'\0') {
        return true;
    }
    if (CreateDirectoryW(iniDir_, nullptr)) {
        return true;
    }
    const DWORD err = GetLastError();
    if (err == ERROR_ALREADY_EXISTS) {
        return true;
    }
    // Create missing parent directories if needed (e.g. fresh profile).
    wchar_t partial[MAX_PATH]{};
    wcsncpy_s(partial, iniDir_, _TRUNCATE);
    for (wchar_t* p = partial; *p != L'\0'; ++p) {
        if ((*p == L'\\' || *p == L'/') && p > partial && *(p - 1) != L':') {
            const wchar_t saved = *p;
            *p = L'\0';
            CreateDirectoryW(partial, nullptr);
            *p = saved;
        }
    }
    return CreateDirectoryW(iniDir_, nullptr) != FALSE || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool ConfigManager::Load(AppSettings& inOutSettings) noexcept {
    ResolvePaths();

    if (LoadFromFile(iniPath_, inOutSettings)) {
        return true;
    }

    // One-time seamless migration if a legacy `<exe_dir>\rime.ini` exists from an older build.
    if (legacyIniPath_[0] != L'\0' &&
        _wcsicmp(legacyIniPath_, iniPath_) != 0 &&
        LoadFromFile(legacyIniPath_, inOutSettings)) {
        SaveImmediate(inOutSettings);
        return true;
    }

    return false;
}

bool ConfigManager::LoadFromFile(const wchar_t* filePath, AppSettings& inOutSettings) noexcept {
    if (!filePath || filePath[0] == L'\0') {
        return false;
    }

    UniqueHandle file(CreateFileW(
        filePath,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!file) {
        return false;
    }

    char buffer[4096]{};
    DWORD bytesRead = 0;
    if (!ReadFile(file.Get(), buffer, static_cast<DWORD>(sizeof(buffer) - 1), &bytesRead, nullptr) || bytesRead == 0) {
        return false;
    }
    buffer[bytesRead] = '\0';

    char* cursor = buffer;
    // Skip UTF-8 BOM if present.
    if (bytesRead >= 3 &&
        static_cast<uint8_t>(cursor[0]) == 0xEF &&
        static_cast<uint8_t>(cursor[1]) == 0xBB &&
        static_cast<uint8_t>(cursor[2]) == 0xBF) {
        cursor += 3;
    }

    while (*cursor != '\0') {
        char* lineEnd = std::strchr(cursor, '\n');
        if (lineEnd) {
            *lineEnd = '\0';
        }

        const char* trimmed = TrimLeft(cursor);
        if (*trimmed != '\0' && *trimmed != ';' && *trimmed != '#' && *trimmed != '[') {
            char lineCopy[256]{};
            strncpy_s(lineCopy, trimmed, _TRUNCATE);
            char* eq = std::strchr(lineCopy, '=');
            if (eq) {
                *eq = '\0';
                char* key = lineCopy;
                TrimRight(key);
                const char* valStart = TrimLeft(eq + 1);
                char val[128]{};
                strncpy_s(val, valStart, _TRUNCATE);
                TrimRight(val);

                if (EqualsIgnoreCaseAscii(key, "weather")) {
                    inOutSettings.kind = NameToWeatherKind(val);
                } else if (EqualsIgnoreCaseAscii(key, "preset")) {
                    inOutSettings.preset = NameToPreset(val);
                } else if (EqualsIgnoreCaseAscii(key, "mode")) {
                    // Always boot into DesktopWide if no runtime target HWND exists yet, unless user saved DesktopWide.
                    inOutSettings.targetMode = EqualsIgnoreCaseAscii(val, "TargetWindow")
                                                   ? TargetMode::SingleWindow
                                                   : TargetMode::DesktopWide;
                } else if (EqualsIgnoreCaseAscii(key, "particle_count")) {
                    inOutSettings.particleCount = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "fall_speed")) {
                    inOutSettings.fallSpeed = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "wind_direction")) {
                    inOutSettings.windDirection = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "gustiness")) {
                    inOutSettings.gustiness = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "particle_size")) {
                    inOutSettings.particleSize = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "particle_opacity")) {
                    inOutSettings.particleOpacity = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "accum_speed")) {
                    inOutSettings.accumSpeed = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "max_pile_scale")) {
                    inOutSettings.maxPileScale = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "bottom_edge_snow")) {
                    inOutSettings.bottomEdgeSnow = ParseBoolValue(val, inOutSettings.bottomEdgeSnow);
                } else if (EqualsIgnoreCaseAscii(key, "cursor_wind")) {
                    inOutSettings.cursorWind = ParseBoolValue(val, inOutSettings.cursorWind);
                } else if (EqualsIgnoreCaseAscii(key, "auto_pause_fullscreen")) {
                    inOutSettings.autoPauseFullscreen = ParseBoolValue(val, inOutSettings.autoPauseFullscreen);
                } else if (EqualsIgnoreCaseAscii(key, "hide_in_capture")) {
                    inOutSettings.hideInCapture = ParseBoolValue(val, inOutSettings.hideInCapture);
                } else if (EqualsIgnoreCaseAscii(key, "rime_frost")) {
                    inOutSettings.rimeFrost = ParseBoolValue(val, inOutSettings.rimeFrost);
                } else if (EqualsIgnoreCaseAscii(key, "storm_lightning")) {
                    inOutSettings.stormLightning = ParseBoolValue(val, inOutSettings.stormLightning);
                } else if (EqualsIgnoreCaseAscii(key, "battery_saver")) {
                    inOutSettings.batterySaver = ParseBoolValue(val, inOutSettings.batterySaver);
                } else if (EqualsIgnoreCaseAscii(key, "audio_reactive")) {
                    inOutSettings.audioReactive = ParseBoolValue(val, inOutSettings.audioReactive);
                } else if (EqualsIgnoreCaseAscii(key, "audio_sensitivity")) {
                    inOutSettings.audioSensitivity = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "audio_viz_pos")) {
                    inOutSettings.audioVizPos = NameToAudioVizPos(val);
                } else if (EqualsIgnoreCaseAscii(key, "audio_viz_style")) {
                    inOutSettings.audioVizStyle = EqualsIgnoreCaseAscii(val, "Wave")
                                                      ? AudioVizStyle::Wave
                                                      : AudioVizStyle::Bars;
                } else if (EqualsIgnoreCaseAscii(key, "live_weather")) {
                    inOutSettings.liveWeather = ParseBoolValue(val, inOutSettings.liveWeather);
                } else if (EqualsIgnoreCaseAscii(key, "weather_city")) {
                    MultiByteToWideChar(CP_UTF8, 0, val, -1, inOutSettings.weatherCity, static_cast<int>(std::size(inOutSettings.weatherCity)));
                    inOutSettings.weatherCity[std::size(inOutSettings.weatherCity) - 1] = L'\0';
                } else if (EqualsIgnoreCaseAscii(key, "fps_cap")) {
                    if (EqualsIgnoreCaseAscii(val, "Native") || EqualsIgnoreCaseAscii(val, "0")) {
                        inOutSettings.fpsCap = FramePacingMode::Native;
                    } else if (EqualsIgnoreCaseAscii(val, "30")) {
                        inOutSettings.fpsCap = FramePacingMode::Fps30;
                    } else {
                        inOutSettings.fpsCap = FramePacingMode::Fps60;
                    }
                }
            }
        }

        if (!lineEnd) {
            break;
        }
        cursor = lineEnd + 1;
    }

    inOutSettings.ClampRanges();
    return true;
}

void ConfigManager::ScheduleSave(const AppSettings& settings, int64_t nowQpc) noexcept {
    stagedSettings_ = settings;
    savePending_ = true;
    lastDirtyQpc_ = nowQpc;
}

void ConfigManager::FlushIfDue(int64_t nowQpc, int64_t qpcFreq) noexcept {
    if (!savePending_ || qpcFreq <= 0) {
        return;
    }

    // 500 ms debounce during slider dragging.
    const int64_t debounceTicks = qpcFreq / 2;
    if ((nowQpc - lastDirtyQpc_) >= debounceTicks) {
        SaveImmediate(stagedSettings_);
        savePending_ = false;
    }
}

void ConfigManager::FlushImmediate() noexcept {
    if (savePending_) {
        SaveImmediate(stagedSettings_);
        savePending_ = false;
    }
}

bool ConfigManager::SaveImmediate(const AppSettings& settings) noexcept {
    ResolvePaths();

    AppSettings clean = settings;
    clean.ClampRanges();

    const char* fpsStr = (clean.fpsCap == FramePacingMode::Native) ? "Native" :
                         (clean.fpsCap == FramePacingMode::Fps30)  ? "30" : "60";

    char cityUtf8[192]{};
    if (clean.weatherCity[0] != L'\0') {
        WideCharToMultiByte(CP_UTF8, 0, clean.weatherCity, -1, cityUtf8, static_cast<int>(sizeof(cityUtf8)), nullptr, nullptr);
        cityUtf8[sizeof(cityUtf8) - 1] = '\0';
    }

    char out[2048]{};
    const int written = std::snprintf(
        out,
        sizeof(out),
        "; Rime Desktop Weather Configuration\r\n"
        "[Rime]\r\n"
        "weather=%s\r\n"
        "preset=%s\r\n"
        "mode=%s\r\n"
        "particle_count=%u\r\n"
        "fall_speed=%.3f\r\n"
        "wind_direction=%.3f\r\n"
        "gustiness=%.3f\r\n"
        "particle_size=%.3f\r\n"
        "particle_opacity=%.3f\r\n"
        "accum_speed=%.3f\r\n"
        "max_pile_scale=%.3f\r\n"
        "bottom_edge_snow=%d\r\n"
        "cursor_wind=%d\r\n"
        "auto_pause_fullscreen=%d\r\n"
        "hide_in_capture=%d\r\n"
        "rime_frost=%d\r\n"
        "storm_lightning=%d\r\n"
        "battery_saver=%d\r\n"
        "audio_reactive=%d\r\n"
        "audio_sensitivity=%.3f\r\n"
        "audio_viz_pos=%s\r\n"
        "audio_viz_style=%s\r\n"
        "live_weather=%d\r\n"
        "weather_city=%s\r\n"
        "fps_cap=%s\r\n",
        WeatherKindToName(clean.kind),
        PresetToName(clean.preset),
        (clean.targetMode == TargetMode::SingleWindow) ? "TargetWindow" : "DesktopWide",
        clean.particleCount,
        static_cast<double>(clean.fallSpeed),
        static_cast<double>(clean.windDirection),
        static_cast<double>(clean.gustiness),
        static_cast<double>(clean.particleSize),
        static_cast<double>(clean.particleOpacity),
        static_cast<double>(clean.accumSpeed),
        static_cast<double>(clean.maxPileScale),
        clean.bottomEdgeSnow ? 1 : 0,
        clean.cursorWind ? 1 : 0,
        clean.autoPauseFullscreen ? 1 : 0,
        clean.hideInCapture ? 1 : 0,
        clean.rimeFrost ? 1 : 0,
        clean.stormLightning ? 1 : 0,
        clean.batterySaver ? 1 : 0,
        clean.audioReactive ? 1 : 0,
        static_cast<double>(clean.audioSensitivity),
        AudioVizPosToName(clean.audioVizPos),
        (clean.audioVizStyle == AudioVizStyle::Wave) ? "Wave" : "Bars",
        clean.liveWeather ? 1 : 0,
        cityUtf8,
        fpsStr);

    if (written <= 0 || static_cast<size_t>(written) >= sizeof(out)) {
        return false;
    }

    if (!EnsureConfigDirectory()) {
        return false;
    }

    // Cancel any older debounced write so stale slider state can never overwrite an immediate save.
    stagedSettings_ = clean;
    savePending_ = false;

    // Atomic write via temporary sibling file so crashes or power loss never corrupt rime.ini.
    wchar_t tmpPath[MAX_PATH]{};
    const int tmpLen = swprintf_s(tmpPath, L"%s.tmp", iniPath_);
    const bool useAtomicTmp = (tmpLen > 0 && tmpLen < MAX_PATH);
    const wchar_t* writeTarget = useAtomicTmp ? tmpPath : iniPath_;

    {
        UniqueHandle file(CreateFileW(
            writeTarget,
            GENERIC_WRITE,
            FILE_SHARE_READ,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!file) {
            return false;
        }

        DWORD bytesWritten = 0;
        const BOOL ok = WriteFile(
            file.Get(),
            out,
            static_cast<DWORD>(written),
            &bytesWritten,
            nullptr);
        if (ok == FALSE || bytesWritten != static_cast<DWORD>(written)) {
            file.Reset();
            if (useAtomicTmp) {
                DeleteFileW(tmpPath);
            }
            return false;
        }
    }

    if (useAtomicTmp) {
        if (!MoveFileExW(tmpPath, iniPath_, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmpPath);
            return false;
        }
    }
    return true;
}

bool ConfigManager::IsStartWithWindowsEnabled() noexcept {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegistrySubKey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    wchar_t valueBuf[MAX_PATH + 16]{};
    DWORD valueBytes = sizeof(valueBuf);
    const LSTATUS status = RegQueryValueExW(
        hKey,
        kRunRegistryValueName,
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(valueBuf),
        &valueBytes);
    RegCloseKey(hKey);

    return (status == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && valueBuf[0] != L'\0');
}

bool ConfigManager::SetStartWithWindows(bool enabled) noexcept {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            kRunRegistrySubKey,
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE,
            nullptr,
            &hKey,
            nullptr) != ERROR_SUCCESS) {
        return false;
    }

    LSTATUS status = ERROR_SUCCESS;
    if (!enabled) {
        status = RegDeleteValueW(hKey, kRunRegistryValueName);
        if (status == ERROR_FILE_NOT_FOUND) {
            status = ERROR_SUCCESS;
        }
    } else {
        wchar_t exePath[MAX_PATH]{};
        const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            RegCloseKey(hKey);
            return false;
        }

        wchar_t quotedPath[MAX_PATH + 8]{};
        swprintf_s(quotedPath, L"\"%s\"", exePath);
        const DWORD byteSize = static_cast<DWORD>((std::wcslen(quotedPath) + 1) * sizeof(wchar_t));
        status = RegSetValueExW(
            hKey,
            kRunRegistryValueName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(quotedPath),
            byteSize);
    }

    RegCloseKey(hKey);
    return status == ERROR_SUCCESS;
}

}  // namespace rime
