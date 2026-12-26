#include "scene_codec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwchar>

namespace rime {

namespace {

constexpr uint8_t kPayloadVersion = 1u;
constexpr size_t kPayloadBytes = 28u;  // 26 bytes payload + 2 bytes CRC16-CCITT

constexpr char kB64UrlAlphabet[65] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int DecodeB64UrlChar(wchar_t c) noexcept {
    if (c >= L'A' && c <= L'Z') return static_cast<int>(c - L'A');
    if (c >= L'a' && c <= L'z') return static_cast<int>(c - L'a') + 26;
    if (c >= L'0' && c <= L'9') return static_cast<int>(c - L'0') + 52;
    if (c == L'-' || c == L'+') return 62;
    if (c == L'_' || c == L'/') return 63;
    return -1;
}

uint16_t ComputeCrc16Ccitt(const uint8_t* data, size_t len) noexcept {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8u;
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x8000u) {
                crc = static_cast<uint16_t>((crc << 1u) ^ 0x1021u);
            } else {
                crc = static_cast<uint16_t>(crc << 1u);
            }
        }
    }
    return crc;
}

uint8_t QuantizeU8(float v, float lo, float hi) noexcept {
    const float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    return static_cast<uint8_t>(std::lround(t * 255.0f));
}

float DequantizeU8(uint8_t q, float lo, float hi) noexcept {
    return lo + (static_cast<float>(q) / 255.0f) * (hi - lo);
}

constexpr MoodSceneInfo kMoodScenes[static_cast<size_t>(MoodSceneId::Count)] = {
    {MoodSceneId::TokyoRain,    L"Tokyo 2AM",     L"Tokyo 02:00",   0xE879F9u},
    {MoodSceneId::AlpineStudy,  L"Alpine Study",  L"Alp Çalışma",   0x67E8F9u},
    {MoodSceneId::KyotoSpring,  L"Kyoto Spring",  L"Kyoto Baharı",  0xF472B6u},
    {MoodSceneId::NordicAurora, L"Nordic Aurora", L"Kuzey Işığı",   0x34D399u},
    {MoodSceneId::MidnightCafe, L"Midnight Café", L"Gece Kahvesi",  0xFDBA74u},
    {MoodSceneId::CoastalStorm, L"Coastal Storm", L"Kıyı Fırtınası",0x38BDF8u},
};

}  // namespace

const MoodSceneInfo& GetMoodSceneInfo(MoodSceneId id) noexcept {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= static_cast<size_t>(MoodSceneId::Count)) {
        return kMoodScenes[0];
    }
    return kMoodScenes[idx];
}

void ApplyMoodScene(MoodSceneId id, AppSettings& s) noexcept {
    switch (id) {
        case MoodSceneId::TokyoRain:
            ApplyPresetToSettings(PresetId::LightRain, s);
            s.particleCount = 620;
            s.fallSpeed = 1.24f;
            s.windDirection = 0.22f;
            s.gustiness = 0.28f;
            s.particleOpacity = 0.78f;
            s.stormLightning = false;
            s.windowDroplets = true;
            s.rimeFrost = true;
            s.dayNightTint = false;
            s.themePalette = ThemePalette::CyberNeon;
            s.dioramaScene = DioramaScene::RamenStall;
            s.ambientSoundMode = AmbientSoundMode::Mixer;
            s.ambientMixRain = 0.78f;
            s.ambientMixFire = 0.14f;
            s.ambientMixWind = 0.24f;
            s.ambientMixCrickets = 0.08f;
            s.ambientMixOcean = 0.00f;
            s.ambientMixFocus = 0.00f;
            break;

        case MoodSceneId::AlpineStudy:
            ApplyPresetToSettings(PresetId::HeavySnow, s);
            s.particleCount = 820;
            s.fallSpeed = 0.92f;
            s.windDirection = 0.14f;
            s.gustiness = 0.26f;
            s.rimeFrost = true;
            s.icicles = true;
            s.bottomEdgeSnow = true;
            s.dayNightTint = false;
            s.themePalette = ThemePalette::Glacier;
            s.dioramaScene = DioramaScene::WinterCabin;
            s.ambientSoundMode = AmbientSoundMode::Mixer;
            s.ambientMixRain = 0.00f;
            s.ambientMixFire = 0.72f;
            s.ambientMixWind = 0.36f;
            s.ambientMixCrickets = 0.00f;
            s.ambientMixOcean = 0.00f;
            s.ambientMixFocus = 0.28f;
            break;

        case MoodSceneId::KyotoSpring:
            ApplyPresetToSettings(PresetId::Sakura, s);
            s.particleCount = 190;
            s.fallSpeed = 0.68f;
            s.windDirection = 0.28f;
            s.gustiness = 0.42f;
            s.dayNightTint = true;
            s.themePalette = ThemePalette::BloodMoon;
            s.dioramaScene = DioramaScene::SakuraShrine;
            s.ambientSoundMode = AmbientSoundMode::Mixer;
            s.ambientMixRain = 0.00f;
            s.ambientMixFire = 0.08f;
            s.ambientMixWind = 0.44f;
            s.ambientMixCrickets = 0.38f;
            s.ambientMixOcean = 0.00f;
            s.ambientMixFocus = 0.00f;
            break;

        case MoodSceneId::NordicAurora:
            ApplyPresetToSettings(PresetId::Aurora, s);
            s.particleCount = 160;
            s.fallSpeed = 0.60f;
            s.windDirection = 0.10f;
            s.gustiness = 0.22f;
            s.dayNightTint = false;
            s.themePalette = ThemePalette::WallpaperAdaptive;
            s.dioramaScene = DioramaScene::Stargazer;
            s.ambientSoundMode = AmbientSoundMode::Mixer;
            s.ambientMixRain = 0.00f;
            s.ambientMixFire = 0.20f;
            s.ambientMixWind = 0.56f;
            s.ambientMixCrickets = 0.28f;
            s.ambientMixOcean = 0.00f;
            s.ambientMixFocus = 0.00f;
            break;

        case MoodSceneId::MidnightCafe:
            ApplyPresetToSettings(PresetId::LoFiBokeh, s);
            s.particleCount = 90;
            s.fallSpeed = 0.54f;
            s.windDirection = 0.06f;
            s.gustiness = 0.18f;
            s.particleOpacity = 0.72f;
            s.dayNightTint = false;
            s.themePalette = ThemePalette::Gold;
            s.dioramaScene = DioramaScene::CoffeeWindow;
            s.ambientSoundMode = AmbientSoundMode::Mixer;
            s.ambientMixRain = 0.52f;
            s.ambientMixFire = 0.54f;
            s.ambientMixWind = 0.10f;
            s.ambientMixCrickets = 0.00f;
            s.ambientMixOcean = 0.00f;
            s.ambientMixFocus = 0.22f;
            break;

        case MoodSceneId::CoastalStorm:
        default:
            ApplyPresetToSettings(PresetId::HeavyStorm, s);
            s.particleCount = 1280;
            s.fallSpeed = 1.88f;
            s.windDirection = 0.62f;
            s.gustiness = 0.86f;
            s.stormLightning = true;
            s.windowDroplets = true;
            s.rimeFrost = true;
            s.dayNightTint = false;
            s.themePalette = ThemePalette::Glacier;
            s.dioramaScene = DioramaScene::Lighthouse;
            s.ambientSoundMode = AmbientSoundMode::Mixer;
            s.ambientMixRain = 0.92f;
            s.ambientMixFire = 0.00f;
            s.ambientMixWind = 0.78f;
            s.ambientMixCrickets = 0.00f;
            s.ambientMixOcean = 0.68f;
            s.ambientMixFocus = 0.00f;
            break;
    }
    s.preset = PresetId::Custom;
    s.ClampRanges();
}

MoodSceneId MatchActiveMoodScene(const AppSettings& s) noexcept {
    // Match by characteristic signature (weather + diorama + theme palette) so minor slider tweaks keep context.
    if (s.kind == WeatherKind::Rain && !s.stormLightning &&
        s.dioramaScene == DioramaScene::RamenStall && s.themePalette == ThemePalette::CyberNeon) {
        return MoodSceneId::TokyoRain;
    }
    if (s.kind == WeatherKind::Snow &&
        s.dioramaScene == DioramaScene::WinterCabin && s.themePalette == ThemePalette::Glacier) {
        return MoodSceneId::AlpineStudy;
    }
    if (s.kind == WeatherKind::Sakura &&
        s.dioramaScene == DioramaScene::SakuraShrine && s.themePalette == ThemePalette::BloodMoon) {
        return MoodSceneId::KyotoSpring;
    }
    if (s.kind == WeatherKind::Aurora &&
        s.dioramaScene == DioramaScene::Stargazer && s.themePalette == ThemePalette::WallpaperAdaptive) {
        return MoodSceneId::NordicAurora;
    }
    if (s.kind == WeatherKind::Bokeh &&
        s.dioramaScene == DioramaScene::CoffeeWindow && s.themePalette == ThemePalette::Gold) {
        return MoodSceneId::MidnightCafe;
    }
    if (s.kind == WeatherKind::Rain && s.stormLightning &&
        s.dioramaScene == DioramaScene::Lighthouse && s.themePalette == ThemePalette::Glacier) {
        return MoodSceneId::CoastalStorm;
    }
    return MoodSceneId::Count;
}

bool EncodeSceneCode(const AppSettings& s, wchar_t* outBuf, size_t outCap) noexcept {
    if (!outBuf || outCap < 52u) {
        return false;
    }

    std::array<uint8_t, kPayloadBytes> buf{};
    buf[0] = kPayloadVersion;
    buf[1] = static_cast<uint8_t>(s.kind);
    buf[2] = static_cast<uint8_t>(s.themePalette);
    buf[3] = static_cast<uint8_t>(s.dioramaScene);
    buf[4] = static_cast<uint8_t>(
        (static_cast<uint8_t>(s.dioramaPos) & 0x03u) |
        ((static_cast<uint8_t>(std::clamp<uint32_t>(s.dioramaScale, 2u, 4u)) & 0x07u) << 2u) |
        ((static_cast<uint8_t>(s.ambientSoundMode) & 0x07u) << 5u));

    const uint16_t pCount = static_cast<uint16_t>(std::clamp<uint32_t>(s.particleCount, 50u, 1500u));
    buf[5] = static_cast<uint8_t>(pCount & 0xFFu);
    buf[6] = static_cast<uint8_t>((pCount >> 8u) & 0xFFu);

    buf[7]  = QuantizeU8(s.fallSpeed, 0.30f, 2.50f);
    buf[8]  = QuantizeU8(s.windDirection, -1.00f, 1.00f);
    buf[9]  = QuantizeU8(s.gustiness, 0.00f, 1.00f);
    buf[10] = QuantizeU8(s.particleSize, 0.50f, 1.80f);
    buf[11] = QuantizeU8(s.particleOpacity, 0.25f, 1.00f);
    buf[12] = QuantizeU8(s.accumSpeed, 0.20f, 2.50f);
    buf[13] = QuantizeU8(s.maxPileScale, 0.40f, 1.80f);

    uint16_t flags = 0u;
    if (s.bottomEdgeSnow)   flags |= (1u << 0u);
    if (s.rimeFrost)        flags |= (1u << 1u);
    if (s.icicles)          flags |= (1u << 2u);
    if (s.windowDroplets)   flags |= (1u << 3u);
    if (s.dayNightTint)     flags |= (1u << 4u);
    if (s.stormLightning)   flags |= (1u << 5u);
    if (s.cursorWind)       flags |= (1u << 6u);
    if (s.clickRipple)      flags |= (1u << 7u);
    if (s.ambientSound)     flags |= (1u << 8u);
    if (s.interactiveSfx)   flags |= (1u << 9u);
    if (s.audioReactive)    flags |= (1u << 10u);
    if (s.desktopWidget)    flags |= (1u << 11u);
    buf[14] = static_cast<uint8_t>(flags & 0xFFu);
    buf[15] = static_cast<uint8_t>((flags >> 8u) & 0xFFu);

    buf[16] = QuantizeU8(s.ambientSoundVolume, 0.05f, 1.00f);
    buf[17] = QuantizeU8(s.ambientMixRain, 0.00f, 1.00f);
    buf[18] = QuantizeU8(s.ambientMixFire, 0.00f, 1.00f);
    buf[19] = QuantizeU8(s.ambientMixWind, 0.00f, 1.00f);
    buf[20] = QuantizeU8(s.ambientMixCrickets, 0.00f, 1.00f);
    buf[21] = QuantizeU8(s.dioramaOffsetX, -1.00f, 1.00f);
    buf[22] = static_cast<uint8_t>(
        (static_cast<uint8_t>(s.audioVizPos) & 0x07u) |
        ((static_cast<uint8_t>(s.audioVizStyle) & 0x03u) << 3u) |
        ((static_cast<uint8_t>(s.widgetPos) & 0x03u) << 5u));
    buf[23] = static_cast<uint8_t>(s.audioProfile);
    buf[24] = QuantizeU8(s.audioSensitivity, 0.25f, 2.50f);
    // Pack Ocean (high nibble 0..15) & FocusNoise (low nibble 0..15) cleanly into reserved byte 25 (100% RIME1-compatible!)
    const uint8_t qOcean = static_cast<uint8_t>(std::lround(std::clamp(s.ambientMixOcean, 0.0f, 1.0f) * 15.0f)) & 0x0Fu;
    const uint8_t qFocus = static_cast<uint8_t>(std::lround(std::clamp(s.ambientMixFocus, 0.0f, 1.0f) * 15.0f)) & 0x0Fu;
    buf[25] = static_cast<uint8_t>((qOcean << 4u) | qFocus);

    const uint16_t crc = ComputeCrc16Ccitt(buf.data(), kPayloadBytes - 2u);
    buf[26] = static_cast<uint8_t>(crc & 0xFFu);
    buf[27] = static_cast<uint8_t>((crc >> 8u) & 0xFFu);

    // Format "RIME1:" + URL-safe Base64 (no '=' padding needed because length is fixed).
    size_t pos = 0;
    const wchar_t prefix[] = L"RIME1:";
    for (size_t i = 0; i < 6u; ++i) {
        outBuf[pos++] = prefix[i];
    }

    for (size_t i = 0; i < kPayloadBytes; i += 3u) {
        const uint32_t b0 = buf[i];
        const bool has1 = (i + 1u < kPayloadBytes);
        const bool has2 = (i + 2u < kPayloadBytes);
        const uint32_t b1 = has1 ? buf[i + 1u] : 0u;
        const uint32_t b2 = has2 ? buf[i + 2u] : 0u;
        const uint32_t triple = (b0 << 16u) | (b1 << 8u) | b2;

        if (pos + 4u >= outCap) {
            outBuf[0] = L'\0';
            return false;
        }
        outBuf[pos++] = static_cast<wchar_t>(kB64UrlAlphabet[(triple >> 18u) & 0x3Fu]);
        outBuf[pos++] = static_cast<wchar_t>(kB64UrlAlphabet[(triple >> 12u) & 0x3Fu]);
        if (has1) {
            outBuf[pos++] = static_cast<wchar_t>(kB64UrlAlphabet[(triple >> 6u) & 0x3Fu]);
        }
        if (has2) {
            outBuf[pos++] = static_cast<wchar_t>(kB64UrlAlphabet[triple & 0x3Fu]);
        }
    }
    outBuf[pos] = L'\0';
    return true;
}

bool DecodeSceneCode(const wchar_t* codeText, AppSettings& inOutSettings) noexcept {
    if (!codeText) {
        return false;
    }

    // Skip leading whitespace / quotes so pasting from Discord/Reddit/Markdown just works!
    while (*codeText == L' ' || *codeText == L'\t' || *codeText == L'\r' || *codeText == L'\n' ||
           *codeText == L'`' || *codeText == L'"' || *codeText == L'\'') {
        ++codeText;
    }

    // Match "RIME1:" case-insensitively.
    const wchar_t* p = codeText;
    if ((p[0] != L'R' && p[0] != L'r') ||
        (p[1] != L'I' && p[1] != L'i') ||
        (p[2] != L'M' && p[2] != L'm') ||
        (p[3] != L'E' && p[3] != L'e') ||
        p[4] != L'1' ||
        p[5] != L':') {
        return false;
    }
    p += 6;

    // Decode URL-safe Base64 into exact kPayloadBytes buffer.
    std::array<uint8_t, kPayloadBytes> buf{};
    size_t outLen = 0u;
    uint32_t accum = 0u;
    int bits = 0;
    bool seenPad = false;

    while (*p != L'\0') {
        const wchar_t ch = *p++;
        if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' ||
            ch == L'`' || ch == L'"' || ch == L'\'') {
            continue;
        }
        if (ch == L'=') {
            seenPad = true;
            continue;
        }
        if (seenPad) {
            return false;  // Data characters after '=' padding are malformed
        }
        const int val = DecodeB64UrlChar(ch);
        if (val < 0) {
            return false;
        }
        accum = (accum << 6u) | static_cast<uint32_t>(val);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (outLen >= kPayloadBytes) {
                return false;  // Excess bytes -> malformed code
            }
            buf[outLen++] = static_cast<uint8_t>((accum >> static_cast<uint32_t>(bits)) & 0xFFu);
        }
    }

    if (outLen != kPayloadBytes) {
        return false;
    }
    // 28 bytes = 224 bits -> exactly 38 Base64 chars (4 trailing zero pad bits).
    if (bits != 4 || (accum & 0x0Fu) != 0u) {
        return false;
    }
    if (buf[0] != kPayloadVersion) {
        return false;
    }

    const uint16_t expectedCrc = ComputeCrc16Ccitt(buf.data(), kPayloadBytes - 2u);
    const uint16_t actualCrc = static_cast<uint16_t>(buf[26]) | (static_cast<uint16_t>(buf[27]) << 8u);
    if (expectedCrc != actualCrc) {
        return false;
    }

    // Validated! Apply scene fields while keeping system/hotkey/monitor/window preferences untouched.
    AppSettings next = inOutSettings;
    next.preset = PresetId::Custom;
    next.kind = static_cast<WeatherKind>(buf[1]);
    next.themePalette = static_cast<ThemePalette>(buf[2]);
    next.dioramaScene = static_cast<DioramaScene>(buf[3]);
    next.dioramaPos = static_cast<DioramaPosition>(buf[4] & 0x03u);
    next.dioramaScale = static_cast<uint32_t>((buf[4] >> 2u) & 0x07u);
    next.ambientSoundMode = static_cast<AmbientSoundMode>((buf[4] >> 5u) & 0x07u);

    next.particleCount = static_cast<uint32_t>(buf[5]) | (static_cast<uint32_t>(buf[6]) << 8u);
    next.fallSpeed = DequantizeU8(buf[7], 0.30f, 2.50f);
    next.windDirection = DequantizeU8(buf[8], -1.00f, 1.00f);
    next.gustiness = DequantizeU8(buf[9], 0.00f, 1.00f);
    next.particleSize = DequantizeU8(buf[10], 0.50f, 1.80f);
    next.particleOpacity = DequantizeU8(buf[11], 0.25f, 1.00f);
    next.accumSpeed = DequantizeU8(buf[12], 0.20f, 2.50f);
    next.maxPileScale = DequantizeU8(buf[13], 0.40f, 1.80f);

    const uint16_t flags = static_cast<uint16_t>(buf[14]) | (static_cast<uint16_t>(buf[15]) << 8u);
    next.bottomEdgeSnow = (flags & (1u << 0u)) != 0u;
    next.rimeFrost      = (flags & (1u << 1u)) != 0u;
    next.icicles        = (flags & (1u << 2u)) != 0u;
    next.windowDroplets = (flags & (1u << 3u)) != 0u;
    next.dayNightTint   = (flags & (1u << 4u)) != 0u;
    next.stormLightning = (flags & (1u << 5u)) != 0u;
    next.cursorWind     = (flags & (1u << 6u)) != 0u;
    next.clickRipple    = (flags & (1u << 7u)) != 0u;
    next.ambientSound   = (flags & (1u << 8u)) != 0u;
    next.interactiveSfx = (flags & (1u << 9u)) != 0u;
    next.audioReactive  = (flags & (1u << 10u)) != 0u;
    next.desktopWidget  = (flags & (1u << 11u)) != 0u;

    next.ambientSoundVolume = DequantizeU8(buf[16], 0.05f, 1.00f);
    next.ambientMixRain     = DequantizeU8(buf[17], 0.00f, 1.00f);
    next.ambientMixFire     = DequantizeU8(buf[18], 0.00f, 1.00f);
    next.ambientMixWind     = DequantizeU8(buf[19], 0.00f, 1.00f);
    next.ambientMixCrickets = DequantizeU8(buf[20], 0.00f, 1.00f);
    next.dioramaOffsetX     = DequantizeU8(buf[21], -1.00f, 1.00f);

    next.audioVizPos   = static_cast<AudioVizPosition>(buf[22] & 0x07u);
    next.audioVizStyle = static_cast<AudioVizStyle>((buf[22] >> 3u) & 0x03u);
    next.widgetPos     = static_cast<DesktopWidgetPos>((buf[22] >> 5u) & 0x03u);
    next.audioProfile  = static_cast<AudioProfile>(buf[23]);
    next.audioSensitivity = DequantizeU8(buf[24], 0.25f, 2.50f);
    next.ambientMixOcean = static_cast<float>((buf[25] >> 4u) & 0x0Fu) / 15.0f;
    next.ambientMixFocus = static_cast<float>(buf[25] & 0x0Fu) / 15.0f;

    next.ClampRanges();
    inOutSettings = next;
    return true;
}

}  // namespace rime
