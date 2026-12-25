#include "wallpaper_palette.h"
#include "types.h"

#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cwchar>

namespace rime {

namespace {

uint64_t Fnv1a64(const void* data, size_t len, uint64_t seed = 14695981039346656037ULL) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(bytes[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

void RgbToHsv(float r, float g, float b, float* outH, float* outS, float* outV) noexcept {
    const float maxC = std::max({r, g, b});
    const float minC = std::min({r, g, b});
    const float delta = maxC - minC;

    float h = 0.0f;
    if (delta > 1e-5f) {
        if (maxC == r) {
            h = std::fmod((g - b) / delta, 6.0f);
            if (h < 0.0f) h += 6.0f;
        } else if (maxC == g) {
            h = (b - r) / delta + 2.0f;
        } else {
            h = (r - g) / delta + 4.0f;
        }
        h *= 60.0f;
    }
    const float s = (maxC > 1e-5f) ? (delta / maxC) : 0.0f;
    *outH = h;
    *outS = s;
    *outV = maxC;
}

uint32_t HsvToRgbU32(float hDeg, float s, float v) noexcept {
    const float h = std::fmod(std::fmod(hDeg, 360.0f) + 360.0f, 360.0f);
    const float c = v * s;
    const float x = c * (1.0f - std::abs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    const float m = v - c;

    float rf = 0.0f, gf = 0.0f, bf = 0.0f;
    if (h < 60.0f)       { rf = c; gf = x; bf = 0.0f; }
    else if (h < 120.0f) { rf = x; gf = c; bf = 0.0f; }
    else if (h < 180.0f) { rf = 0.0f; gf = c; bf = x; }
    else if (h < 240.0f) { rf = 0.0f; gf = x; bf = c; }
    else if (h < 300.0f) { rf = x; gf = 0.0f; bf = c; }
    else                 { rf = c; gf = 0.0f; bf = x; }

    const uint32_t r8 = static_cast<uint32_t>(std::clamp(rf + m, 0.0f, 1.0f) * 255.0f + 0.5f);
    const uint32_t g8 = static_cast<uint32_t>(std::clamp(gf + m, 0.0f, 1.0f) * 255.0f + 0.5f);
    const uint32_t b8 = static_cast<uint32_t>(std::clamp(bf + m, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (r8 << 16) | (g8 << 8) | b8;
}

}  // namespace

bool QueryCurrentWallpaperPath(wchar_t* outPath, size_t outCap) noexcept {
    if (!outPath || outCap < 8) return false;
    outPath[0] = L'\0';
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, static_cast<UINT>(outCap), outPath, 0) && outPath[0] != L'\0') {
        const DWORD attrs = GetFileAttributesW(outPath);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            return true;
        }
    }
    // Fallback: TranscodedWallpaper cache used by Windows Spotlight & slideshow wallpapers.
    wchar_t appData[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (len > 0 && len < MAX_PATH - 48) {
        swprintf_s(outPath, outCap, L"%s\\Microsoft\\Windows\\Themes\\TranscodedWallpaper", appData);
        const DWORD attrs = GetFileAttributesW(outPath);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            return true;
        }
    }
    outPath[0] = L'\0';
    return false;
}

bool QueryWallpaperSignature(uint64_t* outSig) noexcept {
    if (!outSig) return false;
    wchar_t path[MAX_PATH]{};
    if (!QueryCurrentWallpaperPath(path, std::size(path))) {
        *outSig = 0;
        return false;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) {
        *outSig = Fnv1a64(path, std::wcslen(path) * sizeof(wchar_t));
        return true;
    }
    uint64_t sig = Fnv1a64(path, std::wcslen(path) * sizeof(wchar_t));
    sig = Fnv1a64(&fad.ftLastWriteTime, sizeof(fad.ftLastWriteTime), sig);
    sig = Fnv1a64(&fad.nFileSizeLow, sizeof(fad.nFileSizeLow), sig);
    sig = Fnv1a64(&fad.nFileSizeHigh, sizeof(fad.nFileSizeHigh), sig);
    *outSig = sig;
    return true;
}

uint32_t ExtractWallpaperAccentRgb(uint32_t fallbackRgb) noexcept {
    wchar_t path[MAX_PATH]{};
    if (!QueryCurrentWallpaperPath(path, std::size(path))) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            __uuidof(IWICImagingFactory),
            reinterpret_cast<void**>(wic.ReleaseAndGetAddressOf()))) || !wic) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(
            path,
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
            decoder.ReleaseAndGetAddressOf())) || !decoder) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.ReleaseAndGetAddressOf())) || !frame) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    constexpr UINT kSampleW = 64u;
    constexpr UINT kSampleH = 36u;

    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(wic->CreateBitmapScaler(scaler.ReleaseAndGetAddressOf())) || !scaler) {
        return fallbackRgb & 0x00FFFFFFu;
    }
    if (FAILED(scaler->Initialize(frame.Get(), kSampleW, kSampleH, WICBitmapInterpolationModeFant))) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(conv.ReleaseAndGetAddressOf())) || !conv) {
        return fallbackRgb & 0x00FFFFFFu;
    }
    if (FAILED(conv->Initialize(
            scaler.Get(),
            GUID_WICPixelFormat32bppBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    std::array<uint32_t, kSampleW * kSampleH> pixels{};
    if (FAILED(conv->CopyPixels(
            nullptr,
            kSampleW * sizeof(uint32_t),
            static_cast<UINT>(pixels.size() * sizeof(uint32_t)),
            reinterpret_cast<BYTE*>(pixels.data())))) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    // Perceptual 18-bucket HSV vibrancy scoring (20 deg per bucket) — picks the richest
    // harmonious accent color while avoiding crushed blacks and blown-out pure whites.
    constexpr size_t kHueBuckets = 18;
    struct Bucket {
        float weightSum = 0.0f;
        float cosSum = 0.0f;
        float sinSum = 0.0f;
        float satSum = 0.0f;
        float valSum = 0.0f;
    };
    std::array<Bucket, kHueBuckets> buckets{};
    float totalVibrantWeight = 0.0f;
    float avgR = 0.0f, avgG = 0.0f, avgB = 0.0f;

    for (UINT y = 0; y < kSampleH; ++y) {
        // Gentle center-weight so focal artwork matters slightly more than dark outer corners.
        const float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSampleH) - 0.5f;
        for (UINT x = 0; x < kSampleW; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSampleW) - 0.5f;
            const uint32_t bgra = pixels[static_cast<size_t>(y) * kSampleW + x];
            const float r = static_cast<float>((bgra >> 16) & 0xFFu) / 255.0f;
            const float g = static_cast<float>((bgra >> 8) & 0xFFu) / 255.0f;
            const float b = static_cast<float>(bgra & 0xFFu) / 255.0f;
            avgR += r;
            avgG += g;
            avgB += b;

            float h = 0.0f, s = 0.0f, v = 0.0f;
            RgbToHsv(r, g, b, &h, &s, &v);
            if (s < 0.14f || v < 0.14f || v > 0.985f) {
                continue;
            }

            // Prefer expressive mid-to-bright saturated tones.
            const float lumSweet = 1.0f - std::abs(v - 0.64f) * 1.15f;
            const float spatialW = 1.15f - 0.45f * std::min(1.0f, (nx * nx + ny * ny) * 2.0f);
            const float w = (s * s) * std::clamp(lumSweet, 0.20f, 1.0f) * spatialW;
            if (w <= 1e-4f) {
                continue;
            }

            const size_t bi = static_cast<size_t>(std::floor(h / (360.0f / static_cast<float>(kHueBuckets)))) % kHueBuckets;
            const float hRad = h * (3.14159265f / 180.0f);
            Bucket& bk = buckets[bi];
            bk.weightSum += w;
            bk.cosSum += std::cos(hRad) * w;
            bk.sinSum += std::sin(hRad) * w;
            bk.satSum += s * w;
            bk.valSum += v * w;
            totalVibrantWeight += w;
        }
    }

    if (totalVibrantWeight < 4.0f) {
        // Monochrome / minimal wallpaper: synthesize a refined luminous mist tint from average color.
        const float invN = 1.0f / static_cast<float>(kSampleW * kSampleH);
        float h = 205.0f, s = 0.0f, v = 0.0f;
        RgbToHsv(avgR * invN, avgG * invN, avgB * invN, &h, &s, &v);
        return HsvToRgbU32((s > 0.04f) ? h : 206.0f, std::clamp(s * 1.6f, 0.16f, 0.42f), 0.86f);
    }

    // Pick strongest smoothed hue cluster (sum bucket + 0.35x immediate neighbors for continuity).
    size_t bestIdx = 0;
    float bestScore = -1.0f;
    for (size_t i = 0; i < kHueBuckets; ++i) {
        const size_t prev = (i + kHueBuckets - 1u) % kHueBuckets;
        const size_t next = (i + 1u) % kHueBuckets;
        const float score = buckets[i].weightSum + 0.35f * (buckets[prev].weightSum + buckets[next].weightSum);
        if (score > bestScore) {
            bestScore = score;
            bestIdx = i;
        }
    }

    const Bucket& win = buckets[bestIdx];
    if (win.weightSum <= 1e-4f) {
        return fallbackRgb & 0x00FFFFFFu;
    }

    float winHue = std::atan2(win.sinSum, win.cosSum) * (180.0f / 3.14159265f);
    if (winHue < 0.0f) winHue += 360.0f;
    const float rawSat = win.satSum / win.weightSum;
    const float rawVal = win.valSum / win.weightSum;

    // Lift darkness & tame extreme neon clipping so the adaptive accent reads cleanly everywhere.
    const float finalSat = std::clamp(rawSat * 1.05f, 0.42f, 0.86f);
    const float finalVal = std::clamp(0.56f + rawVal * 0.42f, 0.72f, 0.96f);
    return HsvToRgbU32(winHue, finalSat, finalVal);
}

}  // namespace rime
