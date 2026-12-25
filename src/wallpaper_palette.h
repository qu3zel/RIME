#pragma once

#include <cstddef>
#include <cstdint>

namespace rime {

// Resolves the user's current Windows desktop wallpaper file path via SystemParametersInfoW
// with graceful fallback to Windows Spotlight / slideshow TranscodedWallpaper cache.
bool QueryCurrentWallpaperPath(wchar_t* outPath, size_t outCap) noexcept;

// Computes a lightweight signature (path hash + file LastWriteTime + size) for the current
// wallpaper so callers can detect wallpaper changes without decoding the image.
bool QueryWallpaperSignature(uint64_t* outSig) noexcept;

// On-demand WIC wallpaper color extractor: downscales the current desktop wallpaper to 64x36
// into a tiny stack buffer, selects the richest aesthetic accent color (0xRRGGBB) via
// perceptual HSV hue bucketing, and immediately releases all WIC resources (0 retained RAM).
uint32_t ExtractWallpaperAccentRgb(uint32_t fallbackRgb = 0x7DD3FCu) noexcept;

}  // namespace rime
