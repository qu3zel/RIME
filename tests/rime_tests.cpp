#include "ambient_sound.h"
#include "config.h"
#include "scene_codec.h"
#include "types.h"
#include "update_checker.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <vector>

namespace {

int gChecks = 0;
int gFailures = 0;

void Check(bool cond, const char* msg) noexcept {
    ++gChecks;
    if (!cond) {
        std::printf("[FAIL] %s\n", msg);
        ++gFailures;
    }
}

void TestMoodScenesAndCodec() {
    using namespace rime;

    for (int i = 0; i < static_cast<int>(MoodSceneId::Count); ++i) {
        const auto sid = static_cast<MoodSceneId>(i);
        AppSettings s{};
        ApplyMoodScene(sid, s);
        Check(MatchActiveMoodScene(s) == sid, "ApplyMoodScene matches MatchActiveMoodScene");

        wchar_t code[96]{};
        Check(EncodeSceneCode(s, code, std::size(code)), "EncodeSceneCode succeeds");
        Check(std::wcsncmp(code, L"RIME1:", 6) == 0, "Encoded code starts with RIME1:");

        AppSettings dec{};
        dec.monitorIndex = 3;
        dec.autoPauseFullscreen = false;
        dec.hideInCapture = true;
        Check(DecodeSceneCode(code, dec), "DecodeSceneCode succeeds");
        Check(dec.monitorIndex == 3, "Decode preserves monitorIndex");
        Check(dec.autoPauseFullscreen == false && dec.hideInCapture == true, "Decode preserves system preferences");
        Check(dec.kind == s.kind, "Decode restores WeatherKind");
        Check(dec.themePalette == s.themePalette, "Decode restores ThemePalette");
        Check(dec.dioramaScene == s.dioramaScene, "Decode restores DioramaScene");
        Check(dec.ambientSoundMode == s.ambientSoundMode, "Decode restores AmbientSoundMode");
        Check(dec.particleCount == s.particleCount, "Decode restores particleCount");
        Check(std::abs(dec.ambientMixRain - s.ambientMixRain) < 0.01f, "Decode restores mixRain");
        Check(std::abs(dec.ambientMixFire - s.ambientMixFire) < 0.01f, "Decode restores mixFire");
        Check(std::abs(dec.ambientMixWind - s.ambientMixWind) < 0.01f, "Decode restores mixWind");
        Check(std::abs(dec.ambientMixCrickets - s.ambientMixCrickets) < 0.01f, "Decode restores mixCrickets");
        Check(std::abs(dec.ambientMixOcean - s.ambientMixOcean) < 0.08f, "Decode restores 4-bit nibble mixOcean");
        Check(std::abs(dec.ambientMixFocus - s.ambientMixFocus) < 0.08f, "Decode restores 4-bit nibble mixFocus");
        Check(MatchActiveMoodScene(dec) == sid, "Decoded settings still match MoodSceneId");

        // Markdown backtick & whitespace resilience
        wchar_t wrapped[128]{};
        swprintf_s(wrapped, L"  `%s` \r\n", code);
        AppSettings wrappedDec{};
        Check(DecodeSceneCode(wrapped, wrappedDec), "Decode handles markdown backticks & whitespace");

        // CRC16 corruption rejection
        wchar_t corrupted[96]{};
        wcsncpy_s(corrupted, code, _TRUNCATE);
        corrupted[12] = (corrupted[12] == L'A') ? L'B' : L'A';
        AppSettings bad{};
        Check(!DecodeSceneCode(corrupted, bad), "Decode rejects CRC16 mismatch");
    }

    // Malformed inputs rejected safely
    AppSettings tmp{};
    Check(!DecodeSceneCode(nullptr, tmp), "Reject nullptr");
    Check(!DecodeSceneCode(L"", tmp), "Reject empty string");
    Check(!DecodeSceneCode(L"RIME2:AAAAAAAAAAAA", tmp), "Reject unknown version prefix");
    Check(!DecodeSceneCode(L"RIME1:short", tmp), "Reject truncated payload");
    Check(!DecodeSceneCode(L"RIME1:!!!@@@###$$$", tmp), "Reject illegal characters");

    // Canonical Base64 strictness: reject mid-string padding, trailing garbage, and non-zero pad bits
    {
        AppSettings ref{};
        ApplyMoodScene(MoodSceneId::TokyoRain, ref);
        wchar_t validCode[96]{};
        Check(EncodeSceneCode(ref, validCode, std::size(validCode)), "Encode TokyoRain for canonical checks");

        wchar_t withMidPad[104]{};
        wcsncpy_s(withMidPad, validCode, _TRUNCATE);
        withMidPad[10] = L'=';
        Check(!DecodeSceneCode(withMidPad, tmp), "Reject mid-string '=' padding");

        wchar_t withExtra[104]{};
        swprintf_s(withExtra, L"%sA", validCode);
        Check(!DecodeSceneCode(withExtra, tmp), "Reject trailing extra Base64 char");

        // Mutate last Base64 char to set a trailing pad bit (low 4 bits non-zero)
        wchar_t badPadBits[104]{};
        wcsncpy_s(badPadBits, validCode, _TRUNCATE);
        const size_t n = std::wcslen(badPadBits);
        badPadBits[n - 1] = (badPadBits[n - 1] == L'A') ? L'B' : L'A';
        Check(!DecodeSceneCode(badPadBits, tmp), "Reject non-zero trailing Base64 pad bits");
    }
}

void TestClampAndThemeAndPresets() {
    using namespace rime;

    AppSettings s{};
    s.particleCount = 999999u;
    s.fallSpeed = std::numeric_limits<float>::quiet_NaN();
    s.windDirection = std::numeric_limits<float>::infinity();
    s.gustiness = -5.0f;
    s.ambientMixOcean = 4.2f;
    s.ambientMixFocus = -1.5f;
    s.pomoCustomFocusMin = 500;
    s.pomoCustomBreakMin = 0;
    s.themePalette = static_cast<ThemePalette>(250);
    s.ambientSoundMode = static_cast<AmbientSoundMode>(99);
    s.widgetStyle = static_cast<DesktopWidgetStyle>(77);
    s.ClampRanges();

    Check(s.particleCount == 1500u, "Clamp particleCount upper bound");
    Check(std::isfinite(s.fallSpeed) && s.fallSpeed >= 0.30f && s.fallSpeed <= 2.50f, "Clamp NaN fallSpeed");
    Check(std::isfinite(s.windDirection) && s.windDirection >= -1.0f && s.windDirection <= 1.0f, "Clamp Inf windDirection");
    Check(s.gustiness == 0.0f, "Clamp negative gustiness");
    Check(s.ambientMixOcean == 1.0f && s.ambientMixFocus == 0.0f, "Clamp Ocean/Focus mix");
    Check(s.pomoCustomFocusMin == 120 && s.pomoCustomBreakMin == 1, "Clamp custom Pomodoro mins");
    Check(s.themePalette == ThemePalette::Default, "Clamp invalid ThemePalette");
    Check(s.ambientSoundMode == AmbientSoundMode::Auto, "Clamp invalid AmbientSoundMode");
    Check(s.widgetStyle == DesktopWidgetStyle::Editorial, "Clamp invalid DesktopWidgetStyle");

    // WallpaperAdaptive accent resolution
    Check(ResolveThemeAccentRgb(ThemePalette::WallpaperAdaptive, 0x112233u, 0x44AABB) == 0x44AABBu,
          "WallpaperAdaptive resolves wallpaper accent RGB");
    Check(ResolveThemeAccentRgb(ThemePalette::WindowsAccent, 0x112233u, 0x44AABB) == 0x112233u,
          "WindowsAccent resolves Windows accent RGB");

    // Custom Pomodoro durations
    const PomodoroDurations cd = GetPomodoroDurations(PomodoroPreset::Custom, 45, 10);
    Check(cd.focusSec == 2700 && cd.shortBreakSec == 600 && cd.longBreakSec == 1200, "Custom Pomodoro durations exact");

    // Full-scene UserPresetSlot v1.4 round-trip (including Ocean & Focus channels!)
    AppSettings u{};
    ApplyMoodScene(MoodSceneId::CoastalStorm, u);
    u.ambientMixOcean = 0.77f;
    u.ambientMixFocus = 0.33f;
    SaveCurrentToUserPreset(u, 1);
    Check(u.userPresets[1].valid && u.userPresets[1].hasFullScene, "UserPresetSlot 2 stores full scene");
    ApplyMoodScene(MoodSceneId::KyotoSpring, u);
    ApplyPresetToSettings(PresetId::UserSlot2, u);
    Check(u.kind == WeatherKind::Rain && u.dioramaScene == DioramaScene::Lighthouse && u.themePalette == ThemePalette::Glacier,
          "UserPresetSlot 2 restores full scene");
    Check(std::abs(u.ambientMixOcean - 0.77f) < 0.005f && std::abs(u.ambientMixFocus - 0.33f) < 0.005f,
          "UserPresetSlot 2 restores Ocean and Focus mixer channels");

    // Granular interactive SFX defaults & master/sub-toggle helper
    AppSettings sfxDef{};
    Check(sfxDef.interactiveSfx && !sfxDef.sfxFrostWipe && !sfxDef.sfxIcicleSnap && !sfxDef.sfxClickRipple &&
          sfxDef.sfxDiorama && sfxDef.sfxUiFeedback,
          "Passive cursor SFX default OFF while intentional diorama/UI SFX default ON");
    Check(sfxDef.AnyInteractiveSfxEnabled(), "AnyInteractiveSfxEnabled true by default");
    sfxDef.interactiveSfx = false;
    Check(!sfxDef.AnyInteractiveSfxEnabled(), "AnyInteractiveSfxEnabled false when master disabled");
    sfxDef.interactiveSfx = true;
    sfxDef.sfxDiorama = false;
    sfxDef.sfxUiFeedback = false;
    Check(!sfxDef.AnyInteractiveSfxEnabled(), "AnyInteractiveSfxEnabled false when all categories disabled");
    sfxDef.sfxFrostWipe = true;
    Check(sfxDef.AnyInteractiveSfxEnabled(), "AnyInteractiveSfxEnabled true when sfxFrostWipe enabled");

    // Empty user preset slot must NOT overwrite active s.preset
    AppSettings emptySlot{};
    ApplyPresetToSettings(PresetId::Sakura, emptySlot);
    emptySlot.userPresets[0].valid = false;
    ApplyPresetToSettings(PresetId::UserSlot1, emptySlot);
    Check(emptySlot.preset == PresetId::Sakura && emptySlot.kind == WeatherKind::Sakura,
          "Empty UserSlot1 leaves active preset untouched");

    // SemVer parser hardening & constant consistency with kCurrentVersion
    int maj = 0, min = 0, pat = 0;
    Check(UpdateChecker::ParseSemVer("v1.4.2", &maj, &min, &pat) && maj == 1 && min == 4 && pat == 2, "ParseSemVer valid v1.4.2");
    Check(!UpdateChecker::ParseSemVer("-1.2.3", &maj, &min, &pat), "ParseSemVer rejects negative major");
    char curVerAscii[32]{};
    WideCharToMultiByte(CP_UTF8, 0, UpdateChecker::kCurrentVersion, -1, curVerAscii, static_cast<int>(sizeof(curVerAscii)), nullptr, nullptr);
    Check(UpdateChecker::ParseSemVer(curVerAscii, &maj, &min, &pat) &&
          maj == UpdateChecker::kCurMajor && min == UpdateChecker::kCurMinor && pat == UpdateChecker::kCurPatch,
          "UpdateChecker kCurrentVersion matches kCurMajor/kCurMinor/kCurPatch");

    // Self-updater cmd.exe /c command line must use single %i (never batch %%i)
    wchar_t cmdLine[1024]{};
    Check(UpdateChecker::BuildSelfUpdateCmdLine(
              L"C:\\Windows\\System32\\cmd.exe",
              L"C:\\My App\\Rime.exe.new.exe",
              L"C:\\My App\\Rime.exe",
              cmdLine,
              std::size(cmdLine)),
          "BuildSelfUpdateCmdLine succeeds");
    Check(std::wcsstr(cmdLine, L"for /L %i in") != nullptr && std::wcsstr(cmdLine, L"%%i") == nullptr,
          "Self-update cmdLine uses single %i for cmd.exe /c");

    // PE validator sanity checks
    std::vector<uint8_t> badPe(64, 0);
    Check(!UpdateChecker::ValidatePeExecutable(badPe.data(), badPe.size()), "ValidatePeExecutable rejects tiny buffer");
    std::vector<uint8_t> goodPe(128u * 1024u, 0);
    goodPe[0] = 'M';
    goodPe[1] = 'Z';
    const uint32_t peOff = 0x80u;
    std::memcpy(goodPe.data() + 0x3C, &peOff, sizeof(peOff));
    goodPe[peOff] = 'P';
    goodPe[peOff + 1] = 'E';
    Check(UpdateChecker::ValidatePeExecutable(goodPe.data(), goodPe.size()), "ValidatePeExecutable accepts minimal MZ+PE");
    goodPe[peOff + 1] = 'X';
    Check(!UpdateChecker::ValidatePeExecutable(goodPe.data(), goodPe.size()), "ValidatePeExecutable rejects corrupted PE signature");
}

void TestFocusStreaksAndDateRollover() {
    using namespace rime;

    // Civil date serial day continuity across leap-year & year boundary + invalid calendar date rejection
    Check(CivilDaysFromYmd(20240229u) - CivilDaysFromYmd(20240228u) == 1LL, "Leap day Feb 28 -> Feb 29");
    Check(CivilDaysFromYmd(20240301u) - CivilDaysFromYmd(20240229u) == 1LL, "Leap day Feb 29 -> Mar 1");
    Check(CivilDaysFromYmd(20270101u) - CivilDaysFromYmd(20261231u) == 1LL, "Year boundary Dec 31 -> Jan 1");
    Check(CivilDaysFromYmd(20260229u) == -1LL && CivilDaysFromYmd(20260230u) == -1LL && CivilDaysFromYmd(20260431u) == -1LL,
          "CivilDaysFromYmd rejects impossible calendar dates");

    AppSettings s{};
    RecordCompletedFocusSession(s, 25u, 20261231u);
    Check(s.focusTodayMinutes == 25u && s.focusTotalMinutes == 25u && s.focusStreakDays == 1u && s.focusSessionsToday == 1u,
          "First session initializes streak=1");

    // Second session same day
    RecordCompletedFocusSession(s, 50u, 20261231u);
    Check(s.focusTodayMinutes == 75u && s.focusTotalMinutes == 75u && s.focusStreakDays == 1u && s.focusSessionsToday == 2u,
          "Same-day session accumulates without double-incrementing streak");

    // Next day (year rollover!) -> refresh keeps streak alive, resets today count
    RefreshFocusStatsForDate(s, 20270101u);
    Check(s.focusTodayMinutes == 0u && s.focusStreakDays == 1u, "Next-day refresh clears today minutes but preserves streak");

    RecordCompletedFocusSession(s, 45u, 20270101u);
    Check(s.focusTodayMinutes == 45u && s.focusTotalMinutes == 120u && s.focusStreakDays == 2u,
          "Consecutive day across year boundary increments streak=2");

    // Gap of 3 days -> streak resets
    RefreshFocusStatsForDate(s, 20270104u);
    Check(s.focusStreakDays == 0u && s.focusTodayMinutes == 0u, "Multi-day gap resets streak on refresh");
    RecordCompletedFocusSession(s, 15u, 20270104u);
    Check(s.focusStreakDays == 1u && s.focusTotalMinutes == 135u, "Session after gap restarts streak=1");
}

void TestConfigPersistenceRoundTrip() {
    using namespace rime;

    wchar_t tempDir[MAX_PATH]{};
    const DWORD len = GetTempPathW(MAX_PATH, tempDir);
    Check(len > 0 && len < MAX_PATH - 40, "GetTempPathW succeeds");

    wchar_t testIni[MAX_PATH]{};
    swprintf_s(testIni, L"%srime_unit_test_%lu.ini", tempDir, static_cast<unsigned long>(GetCurrentProcessId()));

    AppSettings out{};
    ApplyMoodScene(MoodSceneId::CoastalStorm, out);
    out.themePalette = ThemePalette::WallpaperAdaptive;
    out.ambientSound = true;
    out.ambientSoundMode = AmbientSoundMode::Ocean;
    out.ambientMixOcean = 0.65f;
    out.ambientMixFocus = 0.35f;
    out.interactiveSfx = true;
    out.sfxFrostWipe = true;
    out.sfxIcicleSnap = true;
    out.sfxClickRipple = true;
    out.sfxDiorama = false;
    out.sfxUiFeedback = false;
    out.widgetStyle = DesktopWidgetStyle::Compact;
    out.pomodoroPreset = PomodoroPreset::Custom;
    out.pomoCustomFocusMin = 40;
    out.pomoCustomBreakMin = 8;
    out.pomoBreakAtmosphere = false;
    out.zenBreathingPacer = false;
    out.focusTotalMinutes = 420u;
    out.focusTodayMinutes = 80u;
    out.focusSessionsToday = 2u;
    out.focusStreakDays = 7u;
    out.focusLastDayYmd = 20261226u;
    SaveCurrentToUserPreset(out, 0);

    ConfigManager cfg;
    Check(cfg.SaveToFile(testIni, out), "ConfigManager::SaveToFile writes cleanly");

    AppSettings loaded{};
    Check(cfg.LoadFromFile(testIni, loaded), "ConfigManager::LoadFromFile reads cleanly");
    Check(loaded.themePalette == ThemePalette::WallpaperAdaptive, "Config restores WallpaperAdaptive");
    Check(loaded.ambientSoundMode == AmbientSoundMode::Ocean, "Config restores Ocean ambient mode");
    Check(std::abs(loaded.ambientMixOcean - 0.65f) < 0.005f, "Config restores ambientMixOcean");
    Check(std::abs(loaded.ambientMixFocus - 0.35f) < 0.005f, "Config restores ambientMixFocus");
    Check(loaded.interactiveSfx && loaded.sfxFrostWipe && loaded.sfxIcicleSnap &&
          loaded.sfxClickRipple && !loaded.sfxDiorama && !loaded.sfxUiFeedback,
          "Config restores all granular interactive SFX toggles");
    Check(loaded.widgetStyle == DesktopWidgetStyle::Compact, "Config restores widgetStyle Compact");
    Check(loaded.pomodoroPreset == PomodoroPreset::Custom, "Config restores Custom Pomodoro");
    Check(loaded.pomoCustomFocusMin == 40 && loaded.pomoCustomBreakMin == 8, "Config restores custom Pomodoro durations");
    Check(!loaded.pomoBreakAtmosphere && !loaded.zenBreathingPacer, "Config restores Focus 2.0 toggles");
    Check(loaded.focusTotalMinutes == 420u && loaded.focusTodayMinutes == 80u &&
          loaded.focusSessionsToday == 2u && loaded.focusStreakDays == 7u &&
          loaded.focusLastDayYmd == 20261226u, "Config restores local Focus telemetry");
    Check(loaded.userPresets[0].valid && loaded.userPresets[0].hasFullScene &&
          loaded.userPresets[0].dioramaScene == DioramaScene::Lighthouse &&
          std::abs(loaded.userPresets[0].mixOcean - 0.65f) < 0.005f &&
          std::abs(loaded.userPresets[0].mixFocus - 0.35f) < 0.005f,
          "Config restores full-scene UserPresetSlot including Ocean & Focus");

    // Legacy v1.3 config backwards compatibility check
    {
        const char* legacy =
            "[Rime]\r\n"
            "weather=Snow\r\n"
            "theme_palette=Glacier\r\n"
            "ambient_sound_mode=Rain\r\n"
            "user_preset_1=Sakura|210|0.720|0.250|0.400|1.050|0.880|1.000|1.000|0|1|1|1\r\n";
        UniqueHandle f(CreateFileW(testIni, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        DWORD wr = 0;
        if (f) WriteFile(f.Get(), legacy, static_cast<DWORD>(std::strlen(legacy)), &wr, nullptr);
    }
    AppSettings legacyLoaded{};
    Check(cfg.LoadFromFile(testIni, legacyLoaded), "Config loads legacy v1.3 ini cleanly");
    Check(legacyLoaded.userPresets[0].valid && !legacyLoaded.userPresets[0].hasFullScene &&
          legacyLoaded.userPresets[0].kind == WeatherKind::Sakura &&
          legacyLoaded.userPresets[0].particleCount == 210u,
          "Legacy v1.3 user_preset_1 parses without error");
    Check(legacyLoaded.interactiveSfx && !legacyLoaded.sfxFrostWipe && !legacyLoaded.sfxIcicleSnap &&
          !legacyLoaded.sfxClickRipple && legacyLoaded.sfxDiorama && legacyLoaded.sfxUiFeedback,
          "Legacy ini defaults passive cursor SFX to OFF and diorama/UI SFX to ON");

    DeleteFileW(testIni);
}

void TestAmbientDspSafety() {
    using namespace rime;

    AmbientSoundEngine dsp;
    constexpr uint32_t kFrames = 2048u;
    std::vector<float> buf(kFrames * 2u, 0.0f);

    static constexpr uint32_t kRates[3] = {44100u, 48000u, 96000u};
    for (uint32_t sr : kRates) {
        for (int m = 0; m <= static_cast<int>(AmbientSoundMode::FocusNoise); ++m) {
            const auto mode = static_cast<AmbientSoundMode>(m);
            dsp.SetParams(mode, WeatherKind::Rain, 0.85f, 0.35f, 0.55f, 900u, false);
            dsp.SetMixerLevels(0.6f, 0.5f, 0.4f, 0.3f, 0.7f, 0.6f);
            dsp.SetDuckMode(AmbientDuckMode::Keep);
            if (mode == AmbientSoundMode::Rain) {
                dsp.TriggerThunder();
            }
            if (mode == AmbientSoundMode::FocusNoise) {
                dsp.TriggerChime(0.6f);
            }

            // Warm up 2 blocks so exponential gain ramp settles above silence
            dsp.SynthesizeInterleaved(buf.data(), kFrames, 2u, sr);
            dsp.SynthesizeInterleaved(buf.data(), kFrames, 2u, sr);

            bool allFinite = true;
            bool inRange = true;
            double energySum = 0.0;
            for (float sample : buf) {
                if (!std::isfinite(sample)) allFinite = false;
                if (sample < -1.001f || sample > 1.001f) inRange = false;
                energySum += static_cast<double>(sample) * static_cast<double>(sample);
            }
            Check(allFinite, "DSP output contains zero NaN/Inf");
            Check(inRange, "DSP output bounded within [-1, +1] by tanh limiter");
            Check(energySum > 1e-4, "DSP active mode produces real audible RMS energy");
        }
    }

    // Exercise all 16 procedural SFX voices (including FrostBrush) through SynthesizeInterleaved
    dsp.SetParams(AmbientSoundMode::Mixer, WeatherKind::Snow, 0.0f, 0.0f, 0.0f, 100u, false);
    dsp.SetMixerLevels(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    for (int ev = 1; ev <= static_cast<int>(SfxEvent::FrostBrush); ++ev) {
        dsp.PlaySfx(static_cast<SfxEvent>(ev), 0.55f);
        dsp.SynthesizeInterleaved(buf.data(), 1024u, 2u, 48000u);
        bool ok = true;
        for (size_t i = 0; i < 1024u * 2u; ++i) {
            if (!std::isfinite(buf[i]) || std::abs(buf[i]) > 1.001f) {
                ok = false;
                break;
            }
        }
        Check(ok, "Procedural SFX voice output finite & bounded");
    }
}

void TestSpanListAndMultiMonitorGeometry() {
    using namespace rime;

    // Negative secondary monitor coordinates [-1920, 0)
    SpanList sl{};
    sl.ResetSingle(-1920, 0);
    Check(sl.count == 1u && sl.Contains(-960) && !sl.Contains(0), "SpanList supports negative monitor coordinates");

    // Punch a hole [-1200, -600) -> splits into 2 spans
    sl.Subtract(-1200, -600);
    Check(sl.count == 2u, "SpanList splits cleanly around occluder");
    Check(sl.Contains(-1500) && !sl.Contains(-900) && sl.Contains(-300), "SpanList hole containment exact");

    // Subtract overlapping full cover -> empty
    sl.Subtract(-2000, 100);
    Check(sl.count == 0u, "SpanList fully occluded empties cleanly");

    VirtualScreenBounds vb{-1920, -1080, 3840, 2160};
    Check(vb.Right() == 1920 && vb.Bottom() == 1080, "VirtualScreenBounds Right/Bottom accurate with negative origin");
}

}  // namespace

int main() {
    TestMoodScenesAndCodec();
    TestClampAndThemeAndPresets();
    TestFocusStreaksAndDateRollover();
    TestConfigPersistenceRoundTrip();
    TestAmbientDspSafety();
    TestSpanListAndMultiMonitorGeometry();

    if (gFailures == 0) {
        std::printf("[PASS] Rime v1.4.2 test suite: %d/%d checks passed!\n", gChecks, gChecks);
        return 0;
    }
    std::printf("[FAIL] %d of %d checks failed.\n", gFailures, gChecks);
    return 1;
}
