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
        case WeatherKind::Rain:      return "Rain";
        case WeatherKind::Leaves:    return "Leaves";
        case WeatherKind::Sakura:    return "Sakura";
        case WeatherKind::Embers:    return "Embers";
        case WeatherKind::Starfall:  return "Starfall";
        case WeatherKind::Aurora:    return "Aurora";
        case WeatherKind::Fireflies: return "Fireflies";
        case WeatherKind::Dandelion: return "Dandelion";
        case WeatherKind::Bokeh:     return "Bokeh";
        case WeatherKind::Snow:
        default:                     return "Snow";
    }
}

WeatherKind NameToWeatherKind(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Rain"))      return WeatherKind::Rain;
    if (EqualsIgnoreCaseAscii(val, "Leaves"))    return WeatherKind::Leaves;
    if (EqualsIgnoreCaseAscii(val, "Sakura"))    return WeatherKind::Sakura;
    if (EqualsIgnoreCaseAscii(val, "Embers"))    return WeatherKind::Embers;
    if (EqualsIgnoreCaseAscii(val, "Starfall"))  return WeatherKind::Starfall;
    if (EqualsIgnoreCaseAscii(val, "Aurora"))    return WeatherKind::Aurora;
    if (EqualsIgnoreCaseAscii(val, "Fireflies")) return WeatherKind::Fireflies;
    if (EqualsIgnoreCaseAscii(val, "Dandelion")) return WeatherKind::Dandelion;
    if (EqualsIgnoreCaseAscii(val, "Bokeh"))     return WeatherKind::Bokeh;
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
        case PresetId::Starfall:     return "Starfall";
        case PresetId::Aurora:       return "Aurora";
        case PresetId::Fireflies:    return "Fireflies";
        case PresetId::Dandelion:    return "Dandelion";
        case PresetId::LoFiBokeh:    return "LoFiBokeh";
        case PresetId::UserSlot1:    return "UserSlot1";
        case PresetId::UserSlot2:    return "UserSlot2";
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
    if (EqualsIgnoreCaseAscii(val, "Starfall"))     return PresetId::Starfall;
    if (EqualsIgnoreCaseAscii(val, "Aurora"))       return PresetId::Aurora;
    if (EqualsIgnoreCaseAscii(val, "Fireflies"))    return PresetId::Fireflies;
    if (EqualsIgnoreCaseAscii(val, "Dandelion"))    return PresetId::Dandelion;
    if (EqualsIgnoreCaseAscii(val, "LoFiBokeh"))    return PresetId::LoFiBokeh;
    if (EqualsIgnoreCaseAscii(val, "UserSlot1"))    return PresetId::UserSlot1;
    if (EqualsIgnoreCaseAscii(val, "UserSlot2"))    return PresetId::UserSlot2;
    return PresetId::Custom;
}

const char* ThemePaletteToName(ThemePalette t) noexcept {
    switch (t) {
        case ThemePalette::WindowsAccent:     return "WindowsAccent";
        case ThemePalette::Glacier:           return "Glacier";
        case ThemePalette::CyberNeon:         return "CyberNeon";
        case ThemePalette::BloodMoon:         return "BloodMoon";
        case ThemePalette::Gold:              return "Gold";
        case ThemePalette::WallpaperAdaptive: return "WallpaperAdaptive";
        case ThemePalette::Default:
        default:                              return "Default";
    }
}

ThemePalette NameToThemePalette(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "WindowsAccent"))     return ThemePalette::WindowsAccent;
    if (EqualsIgnoreCaseAscii(val, "Glacier"))           return ThemePalette::Glacier;
    if (EqualsIgnoreCaseAscii(val, "CyberNeon"))         return ThemePalette::CyberNeon;
    if (EqualsIgnoreCaseAscii(val, "BloodMoon"))         return ThemePalette::BloodMoon;
    if (EqualsIgnoreCaseAscii(val, "Gold"))              return ThemePalette::Gold;
    if (EqualsIgnoreCaseAscii(val, "WallpaperAdaptive")) return ThemePalette::WallpaperAdaptive;
    return ThemePalette::Default;
}

const char* AudioProfileToName(AudioProfile p) noexcept {
    switch (p) {
        case AudioProfile::BassFocus: return "BassFocus";
        case AudioProfile::Chill:     return "Chill";
        case AudioProfile::Balanced:
        default:                      return "Balanced";
    }
}

AudioProfile NameToAudioProfile(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "BassFocus")) return AudioProfile::BassFocus;
    if (EqualsIgnoreCaseAscii(val, "Chill"))     return AudioProfile::Chill;
    return AudioProfile::Balanced;
}

const char* AudioVizStyleToName(AudioVizStyle s) noexcept {
    switch (s) {
        case AudioVizStyle::Wave:     return "Wave";
        case AudioVizStyle::EdgeGlow: return "EdgeGlow";
        case AudioVizStyle::Bars:
        default:                      return "Bars";
    }
}

AudioVizStyle NameToAudioVizStyle(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Wave"))     return AudioVizStyle::Wave;
    if (EqualsIgnoreCaseAscii(val, "EdgeGlow")) return AudioVizStyle::EdgeGlow;
    return AudioVizStyle::Bars;
}

void FormatUserPreset(const UserPresetSlot& up, char* outBuf, size_t outSize) noexcept {
    if (!up.valid) {
        outBuf[0] = '\0';
        return;
    }
    if (up.hasFullScene) {
        std::snprintf(
            outBuf,
            outSize,
            "%s|%u|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%d|%d|%d|%d|%d|%u|%u|%u|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f",
            WeatherKindToName(up.kind),
            up.particleCount,
            static_cast<double>(up.fallSpeed),
            static_cast<double>(up.windDirection),
            static_cast<double>(up.gustiness),
            static_cast<double>(up.particleSize),
            static_cast<double>(up.particleOpacity),
            static_cast<double>(up.accumSpeed),
            static_cast<double>(up.maxPileScale),
            up.stormLightning ? 1 : 0,
            up.rimeFrost ? 1 : 0,
            up.icicles ? 1 : 0,
            up.windowDroplets ? 1 : 0,
            up.dayNightTint ? 1 : 0,
            static_cast<unsigned>(up.themePalette),
            static_cast<unsigned>(up.dioramaScene),
            static_cast<unsigned>(up.ambientMode),
            static_cast<double>(up.mixRain),
            static_cast<double>(up.mixFire),
            static_cast<double>(up.mixWind),
            static_cast<double>(up.mixCrickets),
            static_cast<double>(up.mixOcean),
            static_cast<double>(up.mixFocus));
        return;
    }
    std::snprintf(
        outBuf,
        outSize,
        "%s|%u|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%.3f|%d|%d|%d|%d",
        WeatherKindToName(up.kind),
        up.particleCount,
        static_cast<double>(up.fallSpeed),
        static_cast<double>(up.windDirection),
        static_cast<double>(up.gustiness),
        static_cast<double>(up.particleSize),
        static_cast<double>(up.particleOpacity),
        static_cast<double>(up.accumSpeed),
        static_cast<double>(up.maxPileScale),
        up.stormLightning ? 1 : 0,
        up.rimeFrost ? 1 : 0,
        up.icicles ? 1 : 0,
        up.windowDroplets ? 1 : 0);
}

void ParseUserPreset(const char* val, UserPresetSlot& dst) noexcept {
    if (!val || val[0] == '\0') {
        dst.valid = false;
        return;
    }
    char kindName[32]{};
    unsigned count = 850u;
    float fall = 1.0f, wind = 0.16f, gust = 0.30f, size = 1.0f, opa = 0.90f, acc = 1.0f, pile = 1.0f;
    int lt = 0, fr = 1, ic = 1, dr = 1, dn = 0;
    unsigned tp = 0u, ds = 1u, am = 0u;
    float mr = 0.70f, mf = 0.40f, mw = 0.25f, mc = 0.00f, mo = 0.00f, mfn = 0.00f;
    const int parsed = std::sscanf(
        val,
        "%31[^|]|%u|%f|%f|%f|%f|%f|%f|%f|%d|%d|%d|%d|%d|%u|%u|%u|%f|%f|%f|%f|%f|%f",
        kindName,
        &count,
        &fall,
        &wind,
        &gust,
        &size,
        &opa,
        &acc,
        &pile,
        &lt,
        &fr,
        &ic,
        &dr,
        &dn,
        &tp,
        &ds,
        &am,
        &mr,
        &mf,
        &mw,
        &mc,
        &mo,
        &mfn);
    if (parsed >= 9) {
        dst.valid = true;
        dst.kind = NameToWeatherKind(kindName);
        dst.particleCount = count;
        dst.fallSpeed = fall;
        dst.windDirection = wind;
        dst.gustiness = gust;
        dst.particleSize = size;
        dst.particleOpacity = opa;
        dst.accumSpeed = acc;
        dst.maxPileScale = pile;
        dst.stormLightning = (lt != 0);
        dst.rimeFrost = (fr != 0);
        dst.icicles = (ic != 0);
        dst.windowDroplets = (dr != 0);
        if (parsed >= 21) {
            dst.hasFullScene = true;
            dst.dayNightTint = (dn != 0);
            dst.themePalette = static_cast<ThemePalette>(tp);
            dst.dioramaScene = static_cast<DioramaScene>(ds);
            dst.ambientMode = static_cast<AmbientSoundMode>(am);
            dst.mixRain = mr;
            dst.mixFire = mf;
            dst.mixWind = mw;
            dst.mixCrickets = mc;
            dst.mixOcean = (parsed >= 23) ? mo : 0.00f;
            dst.mixFocus = (parsed >= 23) ? mfn : 0.00f;
        } else {
            dst.hasFullScene = false;
        }
    }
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

const char* AmbientDuckToName(AmbientDuckMode m) noexcept {
    switch (m) {
        case AmbientDuckMode::Keep:  return "Keep";
        case AmbientDuckMode::Mute:  return "Mute";
        case AmbientDuckMode::Lower:
        default:                     return "Lower";
    }
}

AmbientDuckMode NameToAmbientDuck(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Keep")) return AmbientDuckMode::Keep;
    if (EqualsIgnoreCaseAscii(val, "Mute")) return AmbientDuckMode::Mute;
    return AmbientDuckMode::Lower;
}

const char* DioramaSceneToName(DioramaScene s) noexcept {
    switch (s) {
        case DioramaScene::Off:          return "Off";
        case DioramaScene::Campfire:     return "Campfire";
        case DioramaScene::WinterCabin:  return "WinterCabin";
        case DioramaScene::RainyLamp:    return "RainyLamp";
        case DioramaScene::SakuraShrine: return "SakuraShrine";
        case DioramaScene::Stargazer:    return "Stargazer";
        case DioramaScene::RamenStall:   return "RamenStall";
        case DioramaScene::CoffeeWindow: return "CoffeeWindow";
        case DioramaScene::Lighthouse:   return "Lighthouse";
        case DioramaScene::Auto:
        default:                         return "Auto";
    }
}

DioramaScene NameToDioramaScene(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Off"))          return DioramaScene::Off;
    if (EqualsIgnoreCaseAscii(val, "Campfire"))     return DioramaScene::Campfire;
    if (EqualsIgnoreCaseAscii(val, "WinterCabin"))  return DioramaScene::WinterCabin;
    if (EqualsIgnoreCaseAscii(val, "RainyLamp"))    return DioramaScene::RainyLamp;
    if (EqualsIgnoreCaseAscii(val, "SakuraShrine")) return DioramaScene::SakuraShrine;
    if (EqualsIgnoreCaseAscii(val, "Stargazer"))    return DioramaScene::Stargazer;
    if (EqualsIgnoreCaseAscii(val, "RamenStall"))   return DioramaScene::RamenStall;
    if (EqualsIgnoreCaseAscii(val, "CoffeeWindow")) return DioramaScene::CoffeeWindow;
    if (EqualsIgnoreCaseAscii(val, "Lighthouse"))   return DioramaScene::Lighthouse;
    return DioramaScene::Auto;
}

const char* DioramaPosToName(DioramaPosition p) noexcept {
    switch (p) {
        case DioramaPosition::BottomCenter: return "BottomCenter";
        case DioramaPosition::BottomRight:  return "BottomRight";
        case DioramaPosition::BottomLeft:
        default:                            return "BottomLeft";
    }
}

DioramaPosition NameToDioramaPos(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "BottomCenter")) return DioramaPosition::BottomCenter;
    if (EqualsIgnoreCaseAscii(val, "BottomRight"))  return DioramaPosition::BottomRight;
    return DioramaPosition::BottomLeft;
}

const char* AmbientModeToName(AmbientSoundMode m) noexcept {
    switch (m) {
        case AmbientSoundMode::Rain:       return "Rain";
        case AmbientSoundMode::Fireplace:  return "Fireplace";
        case AmbientSoundMode::Wind:       return "Wind";
        case AmbientSoundMode::Crickets:   return "Crickets";
        case AmbientSoundMode::Mixer:      return "Mixer";
        case AmbientSoundMode::Ocean:      return "Ocean";
        case AmbientSoundMode::FocusNoise: return "FocusNoise";
        case AmbientSoundMode::Auto:
        default:                           return "Auto";
    }
}

AmbientSoundMode NameToAmbientMode(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Rain"))       return AmbientSoundMode::Rain;
    if (EqualsIgnoreCaseAscii(val, "Fireplace"))  return AmbientSoundMode::Fireplace;
    if (EqualsIgnoreCaseAscii(val, "Wind"))       return AmbientSoundMode::Wind;
    if (EqualsIgnoreCaseAscii(val, "Crickets"))   return AmbientSoundMode::Crickets;
    if (EqualsIgnoreCaseAscii(val, "Mixer"))      return AmbientSoundMode::Mixer;
    if (EqualsIgnoreCaseAscii(val, "Ocean"))      return AmbientSoundMode::Ocean;
    if (EqualsIgnoreCaseAscii(val, "FocusNoise")) return AmbientSoundMode::FocusNoise;
    return AmbientSoundMode::Auto;
}

const char* WidgetStyleToName(DesktopWidgetStyle st) noexcept {
    switch (st) {
        case DesktopWidgetStyle::Compact:   return "Compact";
        case DesktopWidgetStyle::Minimal:   return "Minimal";
        case DesktopWidgetStyle::Editorial:
        default:                            return "Editorial";
    }
}

DesktopWidgetStyle NameToWidgetStyle(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Compact")) return DesktopWidgetStyle::Compact;
    if (EqualsIgnoreCaseAscii(val, "Minimal")) return DesktopWidgetStyle::Minimal;
    return DesktopWidgetStyle::Editorial;
}

const char* WidgetPosToName(DesktopWidgetPos p) noexcept {
    switch (p) {
        case DesktopWidgetPos::TopCenter:  return "TopCenter";
        case DesktopWidgetPos::TopRight:   return "TopRight";
        case DesktopWidgetPos::BottomLeft: return "BottomLeft";
        case DesktopWidgetPos::TopLeft:
        default:                           return "TopLeft";
    }
}

DesktopWidgetPos NameToWidgetPos(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "TopCenter"))  return DesktopWidgetPos::TopCenter;
    if (EqualsIgnoreCaseAscii(val, "TopRight"))   return DesktopWidgetPos::TopRight;
    if (EqualsIgnoreCaseAscii(val, "BottomLeft")) return DesktopWidgetPos::BottomLeft;
    return DesktopWidgetPos::TopLeft;
}

const char* PomodoroPresetToName(PomodoroPreset p) noexcept {
    switch (p) {
        case PomodoroPreset::Deep50_10:  return "50_10";
        case PomodoroPreset::Sprint15_3: return "15_3";
        case PomodoroPreset::Custom:     return "Custom";
        case PomodoroPreset::Classic25_5:
        default:                         return "25_5";
    }
}

PomodoroPreset NameToPomodoroPreset(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "50_10"))  return PomodoroPreset::Deep50_10;
    if (EqualsIgnoreCaseAscii(val, "15_3"))   return PomodoroPreset::Sprint15_3;
    if (EqualsIgnoreCaseAscii(val, "Custom")) return PomodoroPreset::Custom;
    return PomodoroPreset::Classic25_5;
}

const char* UiLanguageToName(UiLanguage l) noexcept {
    switch (l) {
        case UiLanguage::English: return "EN";
        case UiLanguage::Turkish: return "TR";
        case UiLanguage::Auto:
        default:                  return "Auto";
    }
}

UiLanguage NameToUiLanguage(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "EN") || EqualsIgnoreCaseAscii(val, "English")) return UiLanguage::English;
    if (EqualsIgnoreCaseAscii(val, "TR") || EqualsIgnoreCaseAscii(val, "Turkish")) return UiLanguage::Turkish;
    return UiLanguage::Auto;
}

const char* UiThemeToName(UiThemeMode t) noexcept {
    switch (t) {
        case UiThemeMode::Dark:  return "Dark";
        case UiThemeMode::Light: return "Light";
        case UiThemeMode::Auto:
        default:                 return "Auto";
    }
}

UiThemeMode NameToUiTheme(const char* val) noexcept {
    if (EqualsIgnoreCaseAscii(val, "Dark"))  return UiThemeMode::Dark;
    if (EqualsIgnoreCaseAscii(val, "Light")) return UiThemeMode::Light;
    return UiThemeMode::Auto;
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
        _snwprintf_s(iniDir_, std::size(iniDir_), _TRUNCATE, L"%s\\Rime", baseDir);
        _snwprintf_s(iniPath_, std::size(iniPath_), _TRUNCATE, L"%s\\rime.ini", iniDir_);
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
            _snwprintf_s(legacyIniPath_, std::size(legacyIniPath_), _TRUNCATE, L"%srime.ini", exePath);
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

    char buffer[16384]{};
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
            char lineCopy[1024]{};
            strncpy_s(lineCopy, trimmed, _TRUNCATE);
            char* eq = std::strchr(lineCopy, '=');
            if (eq) {
                *eq = '\0';
                char* key = lineCopy;
                TrimRight(key);
                const char* valStart = TrimLeft(eq + 1);
                char val[1024]{};
                strncpy_s(val, valStart, _TRUNCATE);
                TrimRight(val);

                if (EqualsIgnoreCaseAscii(key, "weather")) {
                    inOutSettings.kind = NameToWeatherKind(val);
                } else if (EqualsIgnoreCaseAscii(key, "preset")) {
                    inOutSettings.preset = NameToPreset(val);
                } else if (EqualsIgnoreCaseAscii(key, "mode")) {
                    if (EqualsIgnoreCaseAscii(val, "TargetWindow")) {
                        inOutSettings.targetMode = TargetMode::SingleWindow;
                    } else if (EqualsIgnoreCaseAscii(val, "DesktopOnly")) {
                        inOutSettings.targetMode = TargetMode::DesktopOnly;
                    } else {
                        inOutSettings.targetMode = TargetMode::DesktopWide;
                    }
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
                } else if (EqualsIgnoreCaseAscii(key, "icicles")) {
                    inOutSettings.icicles = ParseBoolValue(val, inOutSettings.icicles);
                } else if (EqualsIgnoreCaseAscii(key, "window_droplets")) {
                    inOutSettings.windowDroplets = ParseBoolValue(val, inOutSettings.windowDroplets);
                } else if (EqualsIgnoreCaseAscii(key, "day_night_tint")) {
                    inOutSettings.dayNightTint = ParseBoolValue(val, inOutSettings.dayNightTint);
                } else if (EqualsIgnoreCaseAscii(key, "click_ripple")) {
                    inOutSettings.clickRipple = ParseBoolValue(val, inOutSettings.clickRipple);
                } else if (EqualsIgnoreCaseAscii(key, "typing_breeze")) {
                    inOutSettings.typingBreeze = ParseBoolValue(val, inOutSettings.typingBreeze);
                } else if (EqualsIgnoreCaseAscii(key, "storm_lightning")) {
                    inOutSettings.stormLightning = ParseBoolValue(val, inOutSettings.stormLightning);
                } else if (EqualsIgnoreCaseAscii(key, "battery_saver")) {
                    inOutSettings.batterySaver = ParseBoolValue(val, inOutSettings.batterySaver);
                } else if (EqualsIgnoreCaseAscii(key, "global_hotkeys")) {
                    inOutSettings.globalHotkeys = ParseBoolValue(val, inOutSettings.globalHotkeys);
                } else if (EqualsIgnoreCaseAscii(key, "auto_cycle_presets")) {
                    inOutSettings.autoCyclePresets = ParseBoolValue(val, inOutSettings.autoCyclePresets);
                } else if (EqualsIgnoreCaseAscii(key, "per_app_rules")) {
                    inOutSettings.perAppRules = ParseBoolValue(val, inOutSettings.perAppRules);
                } else if (EqualsIgnoreCaseAscii(key, "theme_palette")) {
                    inOutSettings.themePalette = NameToThemePalette(val);
                } else if (EqualsIgnoreCaseAscii(key, "monitor_index")) {
                    inOutSettings.monitorIndex = static_cast<int32_t>(std::strtol(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "audio_reactive")) {
                    inOutSettings.audioReactive = ParseBoolValue(val, inOutSettings.audioReactive);
                } else if (EqualsIgnoreCaseAscii(key, "audio_profile")) {
                    inOutSettings.audioProfile = NameToAudioProfile(val);
                } else if (EqualsIgnoreCaseAscii(key, "audio_sensitivity")) {
                    inOutSettings.audioSensitivity = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "audio_viz_pos")) {
                    inOutSettings.audioVizPos = NameToAudioVizPos(val);
                } else if (EqualsIgnoreCaseAscii(key, "audio_viz_style")) {
                    inOutSettings.audioVizStyle = NameToAudioVizStyle(val);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_sound")) {
                    inOutSettings.ambientSound = ParseBoolValue(val, inOutSettings.ambientSound);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_sound_mode")) {
                    inOutSettings.ambientSoundMode = NameToAmbientMode(val);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_sound_volume")) {
                    inOutSettings.ambientSoundVolume = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "diorama_scene")) {
                    inOutSettings.dioramaScene = NameToDioramaScene(val);
                } else if (EqualsIgnoreCaseAscii(key, "diorama_pos")) {
                    inOutSettings.dioramaPos = NameToDioramaPos(val);
                } else if (EqualsIgnoreCaseAscii(key, "diorama_scale")) {
                    inOutSettings.dioramaScale = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "diorama_offset_x")) {
                    inOutSettings.dioramaOffsetX = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "live_weather")) {
                    inOutSettings.liveWeather = ParseBoolValue(val, inOutSettings.liveWeather);
                } else if (EqualsIgnoreCaseAscii(key, "weather_city")) {
                    MultiByteToWideChar(CP_UTF8, 0, val, -1, inOutSettings.weatherCity, static_cast<int>(std::size(inOutSettings.weatherCity)));
                    inOutSettings.weatherCity[std::size(inOutSettings.weatherCity) - 1] = L'\0';
                } else if (EqualsIgnoreCaseAscii(key, "target_window_exe")) {
                    MultiByteToWideChar(CP_UTF8, 0, val, -1, inOutSettings.targetWindowExe, static_cast<int>(std::size(inOutSettings.targetWindowExe)));
                    inOutSettings.targetWindowExe[std::size(inOutSettings.targetWindowExe) - 1] = L'\0';
                } else if (EqualsIgnoreCaseAscii(key, "app_pause_exes")) {
                    MultiByteToWideChar(CP_UTF8, 0, val, -1, inOutSettings.appPauseExes, static_cast<int>(std::size(inOutSettings.appPauseExes)));
                    inOutSettings.appPauseExes[std::size(inOutSettings.appPauseExes) - 1] = L'\0';
                } else if (EqualsIgnoreCaseAscii(key, "app_gentle_exes")) {
                    MultiByteToWideChar(CP_UTF8, 0, val, -1, inOutSettings.appGentleExes, static_cast<int>(std::size(inOutSettings.appGentleExes)));
                    inOutSettings.appGentleExes[std::size(inOutSettings.appGentleExes) - 1] = L'\0';
                } else if (EqualsIgnoreCaseAscii(key, "user_preset_1")) {
                    ParseUserPreset(val, inOutSettings.userPresets[0]);
                } else if (EqualsIgnoreCaseAscii(key, "user_preset_2")) {
                    ParseUserPreset(val, inOutSettings.userPresets[1]);
                } else if (EqualsIgnoreCaseAscii(key, "ui_language")) {
                    inOutSettings.uiLanguage = NameToUiLanguage(val);
                } else if (EqualsIgnoreCaseAscii(key, "ui_theme")) {
                    inOutSettings.uiTheme = NameToUiTheme(val);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_mix_rain")) {
                    inOutSettings.ambientMixRain = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_mix_fire")) {
                    inOutSettings.ambientMixFire = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_mix_wind")) {
                    inOutSettings.ambientMixWind = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_mix_crickets")) {
                    inOutSettings.ambientMixCrickets = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_mix_ocean")) {
                    inOutSettings.ambientMixOcean = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_mix_focus")) {
                    inOutSettings.ambientMixFocus = std::strtof(val, nullptr);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_chime")) {
                    inOutSettings.ambientChime = ParseBoolValue(val, inOutSettings.ambientChime);
                } else if (EqualsIgnoreCaseAscii(key, "interactive_sfx")) {
                    inOutSettings.interactiveSfx = ParseBoolValue(val, inOutSettings.interactiveSfx);
                } else if (EqualsIgnoreCaseAscii(key, "sfx_frost_wipe")) {
                    inOutSettings.sfxFrostWipe = ParseBoolValue(val, inOutSettings.sfxFrostWipe);
                } else if (EqualsIgnoreCaseAscii(key, "sfx_icicle_snap")) {
                    inOutSettings.sfxIcicleSnap = ParseBoolValue(val, inOutSettings.sfxIcicleSnap);
                } else if (EqualsIgnoreCaseAscii(key, "sfx_click_ripple")) {
                    inOutSettings.sfxClickRipple = ParseBoolValue(val, inOutSettings.sfxClickRipple);
                } else if (EqualsIgnoreCaseAscii(key, "sfx_diorama")) {
                    inOutSettings.sfxDiorama = ParseBoolValue(val, inOutSettings.sfxDiorama);
                } else if (EqualsIgnoreCaseAscii(key, "sfx_ui_feedback")) {
                    inOutSettings.sfxUiFeedback = ParseBoolValue(val, inOutSettings.sfxUiFeedback);
                } else if (EqualsIgnoreCaseAscii(key, "ambient_duck_mode")) {
                    inOutSettings.ambientDuckMode = NameToAmbientDuck(val);
                } else if (EqualsIgnoreCaseAscii(key, "desktop_widget")) {
                    inOutSettings.desktopWidget = ParseBoolValue(val, inOutSettings.desktopWidget);
                } else if (EqualsIgnoreCaseAscii(key, "widget_clock")) {
                    inOutSettings.widgetShowClock = ParseBoolValue(val, inOutSettings.widgetShowClock);
                } else if (EqualsIgnoreCaseAscii(key, "widget_media")) {
                    inOutSettings.widgetShowMedia = ParseBoolValue(val, inOutSettings.widgetShowMedia);
                } else if (EqualsIgnoreCaseAscii(key, "widget_pos")) {
                    inOutSettings.widgetPos = NameToWidgetPos(val);
                } else if (EqualsIgnoreCaseAscii(key, "widget_style")) {
                    inOutSettings.widgetStyle = NameToWidgetStyle(val);
                } else if (EqualsIgnoreCaseAscii(key, "schedule_enabled")) {
                    inOutSettings.scheduleEnabled = ParseBoolValue(val, inOutSettings.scheduleEnabled);
                } else if (EqualsIgnoreCaseAscii(key, "schedule_day_hour")) {
                    inOutSettings.scheduleDayHour = static_cast<int32_t>(std::strtol(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "schedule_night_hour")) {
                    inOutSettings.scheduleNightHour = static_cast<int32_t>(std::strtol(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "schedule_day_preset")) {
                    inOutSettings.scheduleDayPreset = NameToPreset(val);
                } else if (EqualsIgnoreCaseAscii(key, "schedule_night_preset")) {
                    inOutSettings.scheduleNightPreset = NameToPreset(val);
                } else if (EqualsIgnoreCaseAscii(key, "pomodoro_preset")) {
                    inOutSettings.pomodoroPreset = NameToPomodoroPreset(val);
                } else if (EqualsIgnoreCaseAscii(key, "pomo_custom_focus")) {
                    inOutSettings.pomoCustomFocusMin = static_cast<int32_t>(std::strtol(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "pomo_custom_break")) {
                    inOutSettings.pomoCustomBreakMin = static_cast<int32_t>(std::strtol(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "pomo_break_atmosphere")) {
                    inOutSettings.pomoBreakAtmosphere = ParseBoolValue(val, inOutSettings.pomoBreakAtmosphere);
                } else if (EqualsIgnoreCaseAscii(key, "zen_dim_wallpaper")) {
                    inOutSettings.zenDimWallpaper = ParseBoolValue(val, inOutSettings.zenDimWallpaper);
                } else if (EqualsIgnoreCaseAscii(key, "zen_auto_ambient")) {
                    inOutSettings.zenAutoAmbient = ParseBoolValue(val, inOutSettings.zenAutoAmbient);
                } else if (EqualsIgnoreCaseAscii(key, "zen_show_diorama")) {
                    inOutSettings.zenShowDiorama = ParseBoolValue(val, inOutSettings.zenShowDiorama);
                } else if (EqualsIgnoreCaseAscii(key, "zen_breathing_pacer")) {
                    inOutSettings.zenBreathingPacer = ParseBoolValue(val, inOutSettings.zenBreathingPacer);
                } else if (EqualsIgnoreCaseAscii(key, "focus_total_min")) {
                    inOutSettings.focusTotalMinutes = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "focus_today_min")) {
                    inOutSettings.focusTodayMinutes = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "focus_sessions_today")) {
                    inOutSettings.focusSessionsToday = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "focus_streak_days")) {
                    inOutSettings.focusStreakDays = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
                } else if (EqualsIgnoreCaseAscii(key, "focus_last_day")) {
                    inOutSettings.focusLastDayYmd = static_cast<uint32_t>(std::strtoul(val, nullptr, 10));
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

    // 500 ms debounce during slider dragging; retry cleanly on transient file sharing locks.
    const int64_t debounceTicks = qpcFreq / 2;
    if ((nowQpc - lastDirtyQpc_) >= debounceTicks) {
        if (SaveImmediate(stagedSettings_)) {
            savePending_ = false;
        } else {
            lastDirtyQpc_ = nowQpc;
        }
    }
}

void ConfigManager::FlushImmediate() noexcept {
    if (savePending_) {
        if (SaveImmediate(stagedSettings_)) {
            savePending_ = false;
        }
    }
}

bool ConfigManager::SaveImmediate(const AppSettings& settings) noexcept {
    ResolvePaths();
    if (!EnsureConfigDirectory()) {
        return false;
    }
    if (!SaveToFile(iniPath_, settings)) {
        return false;
    }
    AppSettings clean = settings;
    clean.ClampRanges();
    stagedSettings_ = clean;
    savePending_ = false;
    return true;
}

bool ConfigManager::SaveToFile(const wchar_t* filePath, const AppSettings& settings) noexcept {
    if (!filePath || filePath[0] == L'\0') {
        return false;
    }

    AppSettings clean = settings;
    clean.ClampRanges();

    const char* fpsStr = (clean.fpsCap == FramePacingMode::Native) ? "Native" :
                         (clean.fpsCap == FramePacingMode::Fps30)  ? "30" : "60";

    char cityUtf8[192]{};
    if (clean.weatherCity[0] != L'\0') {
        WideCharToMultiByte(CP_UTF8, 0, clean.weatherCity, -1, cityUtf8, static_cast<int>(sizeof(cityUtf8)), nullptr, nullptr);
        cityUtf8[sizeof(cityUtf8) - 1] = '\0';
    }
    char targetExeUtf8[192]{};
    if (clean.targetWindowExe[0] != L'\0') {
        WideCharToMultiByte(CP_UTF8, 0, clean.targetWindowExe, -1, targetExeUtf8, static_cast<int>(sizeof(targetExeUtf8)), nullptr, nullptr);
        targetExeUtf8[sizeof(targetExeUtf8) - 1] = '\0';
    }
    char pauseExesUtf8[1024]{};
    if (clean.appPauseExes[0] != L'\0') {
        WideCharToMultiByte(CP_UTF8, 0, clean.appPauseExes, -1, pauseExesUtf8, static_cast<int>(sizeof(pauseExesUtf8)), nullptr, nullptr);
        pauseExesUtf8[sizeof(pauseExesUtf8) - 1] = '\0';
    }
    char gentleExesUtf8[1024]{};
    if (clean.appGentleExes[0] != L'\0') {
        WideCharToMultiByte(CP_UTF8, 0, clean.appGentleExes, -1, gentleExesUtf8, static_cast<int>(sizeof(gentleExesUtf8)), nullptr, nullptr);
        gentleExesUtf8[sizeof(gentleExesUtf8) - 1] = '\0';
    }
    char userPreset1Str[192]{};
    char userPreset2Str[192]{};
    FormatUserPreset(clean.userPresets[0], userPreset1Str, sizeof(userPreset1Str));
    FormatUserPreset(clean.userPresets[1], userPreset2Str, sizeof(userPreset2Str));

    char out[16384]{};
    const int written = std::snprintf(
        out,
        sizeof(out),
        "; Rime Desktop Weather Configuration\r\n"
        "[Rime]\r\n"
        "weather=%s\r\n"
        "preset=%s\r\n"
        "mode=%s\r\n"
        "monitor_index=%d\r\n"
        "theme_palette=%s\r\n"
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
        "icicles=%d\r\n"
        "window_droplets=%d\r\n"
        "day_night_tint=%d\r\n"
        "click_ripple=%d\r\n"
        "typing_breeze=%d\r\n"
        "storm_lightning=%d\r\n"
        "battery_saver=%d\r\n"
        "global_hotkeys=%d\r\n"
        "auto_cycle_presets=%d\r\n"
        "per_app_rules=%d\r\n"
        "audio_reactive=%d\r\n"
        "audio_profile=%s\r\n"
        "audio_sensitivity=%.3f\r\n"
        "audio_viz_pos=%s\r\n"
        "audio_viz_style=%s\r\n"
        "ambient_sound=%d\r\n"
        "ambient_sound_mode=%s\r\n"
        "ambient_sound_volume=%.3f\r\n"
        "ambient_mix_rain=%.3f\r\n"
        "ambient_mix_fire=%.3f\r\n"
        "ambient_mix_wind=%.3f\r\n"
        "ambient_mix_crickets=%.3f\r\n"
        "ambient_mix_ocean=%.3f\r\n"
        "ambient_mix_focus=%.3f\r\n"
        "ambient_chime=%d\r\n"
        "interactive_sfx=%d\r\n"
        "sfx_frost_wipe=%d\r\n"
        "sfx_icicle_snap=%d\r\n"
        "sfx_click_ripple=%d\r\n"
        "sfx_diorama=%d\r\n"
        "sfx_ui_feedback=%d\r\n"
        "ambient_duck_mode=%s\r\n"
        "desktop_widget=%d\r\n"
        "widget_clock=%d\r\n"
        "widget_media=%d\r\n"
        "widget_pos=%s\r\n"
        "widget_style=%s\r\n"
        "schedule_enabled=%d\r\n"
        "schedule_day_hour=%d\r\n"
        "schedule_night_hour=%d\r\n"
        "schedule_day_preset=%s\r\n"
        "schedule_night_preset=%s\r\n"
        "pomodoro_preset=%s\r\n"
        "pomo_custom_focus=%d\r\n"
        "pomo_custom_break=%d\r\n"
        "pomo_break_atmosphere=%d\r\n"
        "zen_dim_wallpaper=%d\r\n"
        "zen_auto_ambient=%d\r\n"
        "zen_show_diorama=%d\r\n"
        "zen_breathing_pacer=%d\r\n"
        "focus_total_min=%u\r\n"
        "focus_today_min=%u\r\n"
        "focus_sessions_today=%u\r\n"
        "focus_streak_days=%u\r\n"
        "focus_last_day=%u\r\n"
        "diorama_scene=%s\r\n"
        "diorama_pos=%s\r\n"
        "diorama_scale=%u\r\n"
        "diorama_offset_x=%.3f\r\n"
        "live_weather=%d\r\n"
        "weather_city=%s\r\n"
        "target_window_exe=%s\r\n"
        "app_pause_exes=%s\r\n"
        "app_gentle_exes=%s\r\n"
        "user_preset_1=%s\r\n"
        "user_preset_2=%s\r\n"
        "ui_language=%s\r\n"
        "ui_theme=%s\r\n"
        "fps_cap=%s\r\n",
        WeatherKindToName(clean.kind),
        PresetToName(clean.preset),
        (clean.targetMode == TargetMode::SingleWindow) ? "TargetWindow" :
        (clean.targetMode == TargetMode::DesktopOnly)  ? "DesktopOnly"  : "DesktopWide",
        static_cast<int>(clean.monitorIndex),
        ThemePaletteToName(clean.themePalette),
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
        clean.icicles ? 1 : 0,
        clean.windowDroplets ? 1 : 0,
        clean.dayNightTint ? 1 : 0,
        clean.clickRipple ? 1 : 0,
        clean.typingBreeze ? 1 : 0,
        clean.stormLightning ? 1 : 0,
        clean.batterySaver ? 1 : 0,
        clean.globalHotkeys ? 1 : 0,
        clean.autoCyclePresets ? 1 : 0,
        clean.perAppRules ? 1 : 0,
        clean.audioReactive ? 1 : 0,
        AudioProfileToName(clean.audioProfile),
        static_cast<double>(clean.audioSensitivity),
        AudioVizPosToName(clean.audioVizPos),
        AudioVizStyleToName(clean.audioVizStyle),
        clean.ambientSound ? 1 : 0,
        AmbientModeToName(clean.ambientSoundMode),
        static_cast<double>(clean.ambientSoundVolume),
        static_cast<double>(clean.ambientMixRain),
        static_cast<double>(clean.ambientMixFire),
        static_cast<double>(clean.ambientMixWind),
        static_cast<double>(clean.ambientMixCrickets),
        static_cast<double>(clean.ambientMixOcean),
        static_cast<double>(clean.ambientMixFocus),
        clean.ambientChime ? 1 : 0,
        clean.interactiveSfx ? 1 : 0,
        clean.sfxFrostWipe ? 1 : 0,
        clean.sfxIcicleSnap ? 1 : 0,
        clean.sfxClickRipple ? 1 : 0,
        clean.sfxDiorama ? 1 : 0,
        clean.sfxUiFeedback ? 1 : 0,
        AmbientDuckToName(clean.ambientDuckMode),
        clean.desktopWidget ? 1 : 0,
        clean.widgetShowClock ? 1 : 0,
        clean.widgetShowMedia ? 1 : 0,
        WidgetPosToName(clean.widgetPos),
        WidgetStyleToName(clean.widgetStyle),
        clean.scheduleEnabled ? 1 : 0,
        static_cast<int>(clean.scheduleDayHour),
        static_cast<int>(clean.scheduleNightHour),
        PresetToName(clean.scheduleDayPreset),
        PresetToName(clean.scheduleNightPreset),
        PomodoroPresetToName(clean.pomodoroPreset),
        static_cast<int>(clean.pomoCustomFocusMin),
        static_cast<int>(clean.pomoCustomBreakMin),
        clean.pomoBreakAtmosphere ? 1 : 0,
        clean.zenDimWallpaper ? 1 : 0,
        clean.zenAutoAmbient ? 1 : 0,
        clean.zenShowDiorama ? 1 : 0,
        clean.zenBreathingPacer ? 1 : 0,
        clean.focusTotalMinutes,
        clean.focusTodayMinutes,
        clean.focusSessionsToday,
        clean.focusStreakDays,
        clean.focusLastDayYmd,
        DioramaSceneToName(clean.dioramaScene),
        DioramaPosToName(clean.dioramaPos),
        clean.dioramaScale,
        static_cast<double>(clean.dioramaOffsetX),
        clean.liveWeather ? 1 : 0,
        cityUtf8,
        targetExeUtf8,
        pauseExesUtf8,
        gentleExesUtf8,
        userPreset1Str,
        userPreset2Str,
        UiLanguageToName(clean.uiLanguage),
        UiThemeToName(clean.uiTheme),
        fpsStr);

    if (written <= 0 || static_cast<size_t>(written) >= sizeof(out)) {
        return false;
    }

    // Atomic write via temporary sibling file so crashes or power loss never corrupt rime.ini.
    wchar_t tmpPath[MAX_PATH + 8]{};
    const int tmpLen = _snwprintf_s(tmpPath, std::size(tmpPath), _TRUNCATE, L"%s.tmp", filePath);
    const bool useAtomicTmp = (tmpLen > 0 && static_cast<size_t>(tmpLen) < MAX_PATH);
    const wchar_t* writeTarget = useAtomicTmp ? tmpPath : filePath;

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
        if (!MoveFileExW(tmpPath, filePath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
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
    DWORD valueBytes = sizeof(valueBuf) - sizeof(wchar_t);
    const LSTATUS status = RegQueryValueExW(
        hKey,
        kRunRegistryValueName,
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(valueBuf),
        &valueBytes);
    RegCloseKey(hKey);

    if (status != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || valueBuf[0] == L'\0') {
        return false;
    }
    // Verify the registered executable still exists on disk (catches moved portable Rime.exe).
    wchar_t exePath[MAX_PATH]{};
    const wchar_t* p = valueBuf;
    while (*p == L' ' || *p == L'\t') ++p;
    if (*p == L'"') {
        ++p;
        const wchar_t* endQ = std::wcschr(p, L'"');
        const size_t len = endQ ? static_cast<size_t>(endQ - p) : std::wcslen(p);
        const size_t copyLen = std::min<size_t>(len, std::size(exePath) - 1u);
        std::wmemcpy(exePath, p, copyLen);
        exePath[copyLen] = L'\0';
    } else {
        wcsncpy_s(exePath, p, _TRUNCATE);
    }
    const DWORD attrs = GetFileAttributesW(exePath);
    return (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0);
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
