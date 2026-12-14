#include "desktop_diorama.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rime {

namespace {
constexpr float kPi = 3.14159265f;

inline uint32_t PackPremulBgra(uint32_t rgb, uint8_t alpha) noexcept {
    if (alpha == 0u) {
        return 0u;
    }
    const uint32_t r = ((rgb >> 16) & 0xFFu);
    const uint32_t g = ((rgb >> 8) & 0xFFu);
    const uint32_t b = (rgb & 0xFFu);
    const uint32_t a = alpha;
    return (a << 24) | (((r * a + 127u) / 255u) << 16) | (((g * a + 127u) / 255u) << 8) | ((b * a + 127u) / 255u);
}

inline uint32_t BlendPremulOver(uint32_t dst, uint32_t src) noexcept {
    const uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0u) return dst;
    if (sa == 255u) return src;
    const uint32_t invA = 255u - sa;
    const uint32_t da = (dst >> 24) & 0xFFu;
    const uint32_t dr = (dst >> 16) & 0xFFu;
    const uint32_t dg = (dst >> 8) & 0xFFu;
    const uint32_t db = dst & 0xFFu;
    const uint32_t oa = std::min<uint32_t>(255u, sa + (da * invA + 127u) / 255u);
    const uint32_t orr = std::min<uint32_t>(255u, ((src >> 16) & 0xFFu) + (dr * invA + 127u) / 255u);
    const uint32_t og = std::min<uint32_t>(255u, ((src >> 8) & 0xFFu) + (dg * invA + 127u) / 255u);
    const uint32_t ob = std::min<uint32_t>(255u, (src & 0xFFu) + (db * invA + 127u) / 255u);
    return (oa << 24) | (orr << 16) | (og << 8) | ob;
}

inline uint32_t Shade(uint32_t rgb, float f) noexcept {
    const float r = std::clamp(static_cast<float>((rgb >> 16) & 0xFFu) * f, 0.0f, 255.0f);
    const float g = std::clamp(static_cast<float>((rgb >> 8) & 0xFFu) * f, 0.0f, 255.0f);
    const float b = std::clamp(static_cast<float>(rgb & 0xFFu) * f, 0.0f, 255.0f);
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

inline uint32_t Mix(uint32_t a, uint32_t b, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    auto ch = [&](int sh) {
        const float x = static_cast<float>((a >> sh) & 0xFFu);
        const float y = static_cast<float>((b >> sh) & 0xFFu);
        return static_cast<uint32_t>(x + (y - x) * t);
    };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

inline uint32_t Hash2(int x, int y) noexcept {
    uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

inline uint8_t A8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f));
}

// Reaction timer slots (per scene meaning)
enum : int { kR0 = 0, kR1 = 1, kR2 = 2, kR3 = 3, kR4 = 4 };
}  // namespace

DioramaScene DesktopDiorama::ResolveEffectiveScene(DioramaScene requested, WeatherKind weather) noexcept {
    if (requested != DioramaScene::Auto) {
        return requested;
    }
    switch (weather) {
        case WeatherKind::Snow:      return DioramaScene::WinterCabin;
        case WeatherKind::Rain:      return DioramaScene::RainyLamp;
        case WeatherKind::Sakura:
        case WeatherKind::Dandelion: return DioramaScene::SakuraShrine;
        case WeatherKind::Starfall:
        case WeatherKind::Aurora:    return DioramaScene::Stargazer;
        case WeatherKind::Bokeh:     return DioramaScene::CoffeeWindow;
        case WeatherKind::Fireflies:
        case WeatherKind::Leaves:
        case WeatherKind::Embers:
        default:                     return DioramaScene::Campfire;
    }
}

uint32_t DesktopDiorama::NextRng() noexcept {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
}

float DesktopDiorama::NextRng01() noexcept {
    return static_cast<float>(NextRng() & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

void DesktopDiorama::ReleaseGpuResources() noexcept {
    canvasBitmap_.Reset();
    warmHaloBrush_.Reset();
    cachedDeviceGeneration_ = 0;
    bitmapDirty_ = true;
}

bool DesktopDiorama::EnsureGpuResources(ID2D1DeviceContext* ctx, uint32_t deviceGeneration) noexcept {
    if (!ctx) {
        return false;
    }
    if (cachedDeviceGeneration_ == deviceGeneration && canvasBitmap_ && warmHaloBrush_) {
        return true;
    }

    ReleaseGpuResources();
    cachedDeviceGeneration_ = deviceGeneration;

    D2D1_BITMAP_PROPERTIES bmpProps{};
    bmpProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    bmpProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    bmpProps.dpiX = 96.0f;
    bmpProps.dpiY = 96.0f;

    if (FAILED(ctx->CreateBitmap(
            D2D1::SizeU(kCanvasW, kCanvasH),
            pixels_.data(),
            kCanvasW * sizeof(uint32_t),
            &bmpProps,
            canvasBitmap_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    static constexpr D2D1_GRADIENT_STOP kHaloStops[3] = {
        {0.00f, {1.00f, 0.72f, 0.34f, 0.42f}},
        {0.48f, {1.00f, 0.56f, 0.20f, 0.16f}},
        {1.00f, {1.00f, 0.44f, 0.12f, 0.00f}}
    };
    ComPtr<ID2D1GradientStopCollection> stops;
    if (FAILED(ctx->CreateGradientStopCollection(
            kHaloStops,
            static_cast<UINT32>(std::size(kHaloStops)),
            D2D1_GAMMA_2_2,
            D2D1_EXTEND_MODE_CLAMP,
            stops.ReleaseAndGetAddressOf())) ||
        FAILED(ctx->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 0.0f), 80.0f, 55.0f),
            stops.Get(),
            warmHaloBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    bitmapDirty_ = true;
    return true;
}

// =============================================================================
// Canvas primitives
// =============================================================================
void DesktopDiorama::ClearCanvas() noexcept {
    pixels_.fill(0u);
}

void DesktopDiorama::Plot(int x, int y, uint32_t rgb, uint8_t alpha) noexcept {
    if (x < 0 || x >= static_cast<int>(kCanvasW) || y < 0 || y >= static_cast<int>(kCanvasH)) {
        return;
    }
    const size_t idx = static_cast<size_t>(y) * kCanvasW + static_cast<size_t>(x);
    const uint32_t src = PackPremulBgra(rgb, alpha);
    pixels_[idx] = (alpha == 255u) ? src : BlendPremulOver(pixels_[idx], src);
}

void DesktopDiorama::FillRectPx(int x0, int y0, int w, int h, uint32_t rgb, uint8_t alpha) noexcept {
    if (w <= 0 || h <= 0) return;
    const int x1 = std::min<int>(static_cast<int>(kCanvasW), x0 + w);
    const int y1 = std::min<int>(static_cast<int>(kCanvasH), y0 + h);
    const int sx = std::max(0, x0);
    const int sy = std::max(0, y0);
    const uint32_t packed = PackPremulBgra(rgb, alpha);
    for (int y = sy; y < y1; ++y) {
        uint32_t* row = pixels_.data() + static_cast<size_t>(y) * kCanvasW;
        for (int x = sx; x < x1; ++x) {
            row[x] = (alpha == 255u) ? packed : BlendPremulOver(row[x], packed);
        }
    }
}

void DesktopDiorama::DrawHLine(int x0, int x1, int y, uint32_t rgb, uint8_t alpha) noexcept {
    if (x1 < x0) std::swap(x0, x1);
    FillRectPx(x0, y, x1 - x0 + 1, 1, rgb, alpha);
}

void DesktopDiorama::DrawVLine(int x, int y0, int y1, uint32_t rgb, uint8_t alpha) noexcept {
    if (y1 < y0) std::swap(y0, y1);
    FillRectPx(x, y0, 1, y1 - y0 + 1, rgb, alpha);
}

void DesktopDiorama::DrawLinePx(int x0, int y0, int x1, int y1, uint32_t rgb, uint8_t alpha) noexcept {
    const int dx = std::abs(x1 - x0);
    const int dy = -std::abs(y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 256; ++guard) {
        Plot(x0, y0, rgb, alpha);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void DesktopDiorama::FillCirclePx(int cx, int cy, int r, uint32_t rgb, uint8_t alpha) noexcept {
    if (r <= 0) {
        Plot(cx, cy, rgb, alpha);
        return;
    }
    const int r2 = r * r + r / 2;
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r2) {
                Plot(cx + dx, cy + dy, rgb, alpha);
            }
        }
    }
}

void DesktopDiorama::AddSoftPixelGlow(int cx, int cy, int radius, uint32_t rgb, float peakAlpha) noexcept {
    if (radius <= 0 || peakAlpha <= 0.01f) return;
    const float invR = 1.0f / static_cast<float>(radius);
    const int x0 = std::max(0, cx - radius);
    const int x1 = std::min<int>(static_cast<int>(kCanvasW) - 1, cx + radius);
    const int y0 = std::max(0, cy - radius);
    const int y1 = std::min<int>(static_cast<int>(kCanvasH) - 1, cy + radius);
    for (int y = y0; y <= y1; ++y) {
        const float dy = static_cast<float>(y - cy) * invR;
        const float dy2 = dy * dy;
        for (int x = x0; x <= x1; ++x) {
            const float dx = static_cast<float>(x - cx) * invR;
            const float d2 = dx * dx + dy2;
            if (d2 < 1.0f) {
                const float d = std::sqrt(d2);
                const float fall = (1.0f - d) * (1.0f - d);
                const uint8_t a = A8(fall * peakAlpha * 255.0f);
                if (a > 2u) {
                    Plot(x, y, rgb, a);
                }
            }
        }
    }
}

void DesktopDiorama::DrawHeartIcon(int cx, int cy, uint32_t rgb, uint8_t alpha) noexcept {
    Plot(cx - 1, cy - 1, rgb, alpha); Plot(cx + 1, cy - 1, rgb, alpha);
    DrawHLine(cx - 2, cx + 2, cy, rgb, alpha);
    DrawHLine(cx - 1, cx + 1, cy + 1, rgb, alpha);
    Plot(cx, cy + 2, rgb, alpha);
    Plot(cx - 1, cy, 0xFFFFFFu, static_cast<uint8_t>(alpha / 2u));  // tiny highlight
}

void DesktopDiorama::DrawPineTree(int baseX, int baseY, int height, uint32_t darkCol, uint32_t midCol, bool snowy, int shake) noexcept {
    FillRectPx(baseX - 1, baseY - 3, 3, 4, 0x4A2E1Du);
    const int crownH = std::max(9, height - 3);
    for (int t = 0; t < 3; ++t) {
        const int tierTop = baseY - height + t * (crownH / 4);
        const int tierH = (crownH / 2) + t;
        const int maxHalfW = 3 + t * 2;
        const int sh = (t == 0) ? shake : (t == 1 ? shake / 2 : 0);
        for (int row = 0; row < tierH; ++row) {
            const int hw = (row * maxHalfW) / std::max(1, tierH - 1);
            const int py = tierTop + row;
            DrawHLine(baseX - hw + sh, baseX + hw + sh, py, darkCol);
            if (hw >= 1) {
                DrawHLine(baseX - hw + 1 + sh, baseX + sh, py, midCol);
            }
            if (snowy && (row <= 1 || row == tierH - 1)) {
                DrawHLine(baseX - hw + sh, baseX + hw + sh, py, (row == 0) ? 0xF8FAFCu : 0xDBEAFEu);
            }
        }
    }
}

void DesktopDiorama::DrawGround(int top, int depth, uint32_t hi, uint32_t mid, uint32_t deep, uint32_t tuft) noexcept {
    const float cx = 47.5f;
    const float rx = 45.0f;
    const float ry = static_cast<float>(depth) * 1.20f;
    for (int d = 0; d < depth; ++d) {
        const int y = top + d;
        const float t = static_cast<float>(d) / ry;
        const float hw = rx * std::sqrt(std::max(0.0f, 1.0f - t * t));
        const int x0 = static_cast<int>(std::ceil(cx - hw));
        const int x1 = static_cast<int>(std::floor(cx + hw));
        const uint32_t base = (d == 0) ? hi : (d <= 2 ? mid : deep);
        const uint8_t a = (d == depth - 1) ? 190u : 255u;
        DrawHLine(x0, x1, y, base, a);
        Plot(x0 - 1, y, base, 120u);
        Plot(x1 + 1, y, base, 120u);
        for (int x = x0 + 1; x < x1; ++x) {
            const uint32_t h = Hash2(x, y) % 17u;
            if (h == 0u && d > 0) Plot(x, y, Shade(base, 1.22f), a);
            else if (h == 1u && d > 0) Plot(x, y, Shade(base, 0.82f), a);
        }
    }
    for (int x = static_cast<int>(cx - rx) + 5; x < static_cast<int>(cx + rx) - 5; ++x) {
        const uint32_t h = Hash2(x, 91) % 9u;
        if (h == 0u) {
            Plot(x, top - 1, tuft);
        } else if (h == 1u && (Hash2(x, 7) & 1u)) {
            Plot(x, top - 1, Shade(tuft, 0.8f));
            Plot(x + 1, top - 2, tuft);
        }
    }
}

void DesktopDiorama::DrawChibiHead(int x, int y, const Chibi& c, int lookX, int lookY, bool blink, int mouth, int lit) noexcept {
    // Beanie / hood
    FillRectPx(x + 1, y, 5, 1, c.hat);
    FillRectPx(x, y + 1, 7, 1, c.trim);
    Plot(x + 1, y, Shade(c.hat, 1.18f));
    if (c.pom != 0u) {
        Plot(x + 3, y - 1, c.pom);
        Plot(x + 2, y - 1, Shade(c.pom, 0.85f));
        Plot(x + 4, y - 1, Shade(c.pom, 0.85f));
    }
    // Face
    FillRectPx(x, y + 2, 7, 4, c.skin);
    FillRectPx(x + 1, y + 6, 5, 1, c.skinShade);
    Plot(x, y + 2, c.hair);
    Plot(x + 6, y + 2, c.hair);
    if (lit < 0) DrawVLine(x, y + 3, y + 5, c.skinLit);
    else if (lit > 0) DrawVLine(x + 6, y + 3, y + 5, c.skinLit);
    // Blush
    Plot(x + 1, y + 5, 0xF28B8Bu, 225u);
    Plot(x + 5, y + 5, 0xF28B8Bu, 225u);
    // Eyes (1x2, they follow the cursor)
    const int ey = y + 3 + ((lookY > 0) ? 1 : 0);
    const int e1 = x + 2 + lookX;
    const int e2 = x + 4 + lookX;
    if (blink) {
        Plot(e1, ey + 1, 0x7A4A3Au);
        Plot(e2, ey + 1, 0x7A4A3Au);
    } else {
        Plot(e1, ey, 0x3B3552u);
        Plot(e1, ey + 1, 0x1B1726u);
        Plot(e2, ey, 0x3B3552u);
        Plot(e2, ey + 1, 0x1B1726u);
    }
    // Mouth
    if (mouth == 0) {
        Plot(x + 3, y + 5, 0xA23E48u);
    } else if (mouth == 1) {
        Plot(x + 3, y + 5, 0x7A1F2Bu);
        Plot(x + 3, y + 6, 0xC4525Eu);
    }
}

void DesktopDiorama::ApplyOutline(int groundTop) noexcept {
    const std::array<uint32_t, kCanvasW * kCanvasH> snap = pixels_;
    const int W = static_cast<int>(kCanvasW);
    const int H = static_cast<int>(kCanvasH);
    auto solid = [&](int sx, int sy) -> uint32_t {
        if (sx < 0 || sy < 0 || sx >= W || sy >= H) return 0u;
        const uint32_t p = snap[static_cast<size_t>(sy) * kCanvasW + static_cast<size_t>(sx)];
        return ((p >> 24) == 255u) ? p : 0u;
    };
    const int maxY = std::min(groundTop, H);
    for (int y = 0; y < maxY; ++y) {
        for (int x = 0; x < W; ++x) {
            if ((snap[static_cast<size_t>(y) * kCanvasW + static_cast<size_t>(x)] >> 24) == 255u) continue;
            uint32_t nb = solid(x, y - 1);
            if (!nb) nb = solid(x - 1, y);
            if (!nb) nb = solid(x + 1, y);
            if (!nb && y + 1 < groundTop) nb = solid(x, y + 1);
            if (!nb) continue;
            const float r = static_cast<float>((nb >> 16) & 0xFFu) * 0.36f;
            const float g = static_cast<float>((nb >> 8) & 0xFFu) * 0.32f;
            const float b = static_cast<float>(nb & 0xFFu) * 0.44f;
            Plot(x, y, (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b), 215u);
        }
    }
}

// =============================================================================
// Mouse helpers
// =============================================================================
bool DesktopDiorama::CursorIn(int x0, int y0, int x1, int y1) const noexcept {
    return cursorActive_ && cursorX_ >= static_cast<float>(x0) && cursorX_ <= static_cast<float>(x1 + 1) &&
           cursorY_ >= static_cast<float>(y0) && cursorY_ <= static_cast<float>(y1 + 1);
}

void DesktopDiorama::LookToward(int headX, int headY, int defX, int* outX, int* outY) const noexcept {
    if (cursorActive_) {
        const float dx = cursorX_ - static_cast<float>(headX + 3);
        const float dy = cursorY_ - static_cast<float>(headY + 4);
        *outX = (dx > 5.0f) ? 1 : (dx < -5.0f ? -1 : 0);
        *outY = (dy > 8.0f) ? 1 : 0;
        return;
    }
    const float g = std::sin(animTime_ * 0.55f + static_cast<float>(headX) * 0.7f);
    *outX = (g > 0.93f) ? -defX : defX;
    *outY = 0;
}

// =============================================================================
// FX pool
// =============================================================================
void DesktopDiorama::SpawnFx(FxKind kind, float x, float y, float vx, float vy, float ay, float life, uint32_t rgb) noexcept {
    for (auto& f : fx_) {
        if (!f.active) {
            f.active = true;
            f.kind = kind;
            f.x = x;
            f.y = y;
            f.vx = vx;
            f.vy = vy;
            f.ay = ay;
            f.age = 0.0f;
            f.life = life;
            f.rgb = rgb;
            return;
        }
    }
}

void DesktopDiorama::SpawnHearts(float x, float y, int count) noexcept {
    for (int i = 0; i < count; ++i) {
        SpawnFx(FxKind::Heart, x + RngRange(-5.0f, 5.0f), y + RngRange(-2.0f, 2.0f), RngRange(-3.0f, 3.0f),
                -RngRange(9.0f, 15.0f), 0.0f, RngRange(1.1f, 1.7f), (i & 1) ? 0xFB7185u : 0xF472B6u);
    }
}

void DesktopDiorama::SpawnBurst(float x, float y, int count, float speed, float ay, uint32_t rgbA, uint32_t rgbB, float life) noexcept {
    for (int i = 0; i < count; ++i) {
        const float ang = RngRange(-kPi, kPi);
        const float sp = speed * RngRange(0.35f, 1.0f);
        SpawnFx(FxKind::Dot, x, y, std::cos(ang) * sp, std::sin(ang) * sp, ay, life * RngRange(0.6f, 1.0f),
                (i & 1) ? rgbA : rgbB);
    }
}

void DesktopDiorama::StepFx(float dt) noexcept {
    for (auto& f : fx_) {
        if (!f.active) continue;
        f.age += dt;
        if (f.age >= f.life) {
            f.active = false;
            continue;
        }
        f.vy += f.ay * dt;
        f.x += f.vx * dt;
        f.y += f.vy * dt;
        if (f.kind == FxKind::Heart || f.kind == FxKind::Zzz) {
            f.x += std::sin(animTime_ * 5.0f + f.y * 0.4f) * 3.0f * dt;
        }
    }
}

void DesktopDiorama::DrawFx() noexcept {
    for (const auto& f : fx_) {
        if (!f.active) continue;
        const float u = f.age / f.life;
        const float fade = (u < 0.65f) ? 1.0f : (1.0f - u) / 0.35f;
        const uint8_t a = A8(fade * 255.0f);
        const int ix = static_cast<int>(std::lround(f.x));
        const int iy = static_cast<int>(std::lround(f.y));
        switch (f.kind) {
            case FxKind::Dot:
                Plot(ix, iy, f.rgb, a);
                break;
            case FxKind::Heart:
                DrawHeartIcon(ix, iy, f.rgb, a);
                break;
            case FxKind::Sparkle: {
                const bool big = ((static_cast<int>(f.age * 14.0f)) & 1) == 0;
                Plot(ix, iy, 0xFFFFFFu, a);
                Plot(ix - 1, iy, f.rgb, static_cast<uint8_t>(a * (big ? 220 : 120) / 255));
                Plot(ix + 1, iy, f.rgb, static_cast<uint8_t>(a * (big ? 220 : 120) / 255));
                Plot(ix, iy - 1, f.rgb, static_cast<uint8_t>(a * (big ? 220 : 120) / 255));
                Plot(ix, iy + 1, f.rgb, static_cast<uint8_t>(a * (big ? 220 : 120) / 255));
                if (big) {
                    Plot(ix - 2, iy, f.rgb, static_cast<uint8_t>(a / 3));
                    Plot(ix + 2, iy, f.rgb, static_cast<uint8_t>(a / 3));
                }
                break;
            }
            case FxKind::Ripple: {
                const float r = 1.5f + u * 7.0f;
                const int pts = std::max(14, static_cast<int>(r * 4.5f));
                for (int k = 0; k < pts; ++k) {
                    const float ang = static_cast<float>(k) * (2.0f * kPi / static_cast<float>(pts));
                    Plot(ix + static_cast<int>(std::lround(std::cos(ang) * r)),
                         iy + static_cast<int>(std::lround(std::sin(ang) * r * 0.34f)), f.rgb, static_cast<uint8_t>(a * 0.8f));
                }
                break;
            }
            case FxKind::Zzz:
                DrawHLine(ix, ix + 2, iy, f.rgb, a);
                Plot(ix + 1, iy + 1, f.rgb, a);
                DrawHLine(ix, ix + 2, iy + 2, f.rgb, a);
                break;
            case FxKind::Bang:
                DrawVLine(ix, iy, iy + 2, f.rgb, a);
                Plot(ix, iy + 4, f.rgb, a);
                break;
            case FxKind::Streak: {
                for (int k = 0; k < 9; ++k) {
                    const float tk = static_cast<float>(k) * 0.012f;
                    const uint8_t ta = A8(static_cast<float>(a) * (1.0f - static_cast<float>(k) / 9.0f) * 0.9f);
                    Plot(static_cast<int>(std::lround(f.x - f.vx * tk)), static_cast<int>(std::lround(f.y - f.vy * tk)),
                         (k < 2) ? 0xFFFFFFu : f.rgb, ta);
                }
                break;
            }
            case FxKind::Puff:
                FillCirclePx(ix, iy, (u > 0.5f) ? 2 : 1, f.rgb, A8(static_cast<float>(a) * 0.85f));
                break;
        }
    }
}

// =============================================================================
// Click interactions (hot-spots are in canvas pixels, shared with the scene drawing)
// =============================================================================
void DesktopDiorama::HandleClick(DioramaScene eff) noexcept {
    const float cx = cursorX_;
    const float cy = cursorY_;
    switch (eff) {
        case DioramaScene::Campfire:
            if (CursorIn(38, 30, 58, 56)) {
                react_[kR0] = 0.9f;
                pendingSfx_ = SfxEvent::CampfirePoke;
                SpawnBurst(48.0f, 40.0f, 16, 30.0f, 22.0f, 0xFACC15u, 0xFB923Cu, 1.1f);
                for (int i = 0; i < 3; ++i) SpawnFx(FxKind::Sparkle, 48.0f + RngRange(-6, 6), 34.0f + RngRange(-4, 3), 0, -6.0f, 0, 0.7f, 0xFDE68Au);
            } else if (CursorIn(17, 34, 37, 56)) {
                react_[kR1] = 1.5f;
                pendingSfx_ = SfxEvent::FrostChime;
                SpawnHearts(26.0f, 34.0f, 2);
            } else if (CursorIn(74, 42, 94, 57)) {
                // Test sleeping puppy BEFORE right camper so clicking the pup's head (x=75..81) wakes the pup!
                react_[kR3] = 2.4f;
                pendingSfx_ = SfxEvent::PuppyYip;
                SpawnFx(FxKind::Bang, 84.0f, 38.0f, 0, -4.0f, 0, 1.0f, 0xFACC15u);
                SpawnHearts(84.0f, 42.0f, 2);
            } else if (CursorIn(59, 34, 74, 56)) {
                react_[kR2] = 1.5f;
                pendingSfx_ = SfxEvent::FrostChime;
                SpawnFx(FxKind::Sparkle, 59.0f, 40.0f, 0, 0, 0, 0.6f, 0xFFFFFFu);
                SpawnHearts(69.0f, 34.0f, 2);
            } else {
                pendingSfx_ = SfxEvent::CampfirePoke;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, -4.0f, 0, 0.6f, 0xFDE68Au);
            }
            break;
        case DioramaScene::WinterCabin:
            if (CursorIn(67, 33, 86, 58)) {
                react_[kR0] = 0.7f;
                pendingSfx_ = SfxEvent::SnowCrunch;
                SpawnBurst(76.0f, 48.0f, 10, 18.0f, 30.0f, 0xFFFFFFu, 0xDBEAFEu, 0.8f);
                SpawnHearts(76.0f, 34.0f, 1);
            } else if (CursorIn(36, 12, 47, 24) && birdClock_ < 0.0f) {
                birdClock_ = 0.0f;
                pendingSfx_ = SfxEvent::FrostChime;
            } else if (CursorIn(48, 4, 62, 31)) {
                react_[kR2] = 1.2f;
                pendingSfx_ = SfxEvent::SteamHiss;
                for (int i = 0; i < 5; ++i) SpawnFx(FxKind::Puff, 54.0f + RngRange(-1, 2), 18.0f, RngRange(1.5f, 6.0f), -RngRange(5.0f, 11.0f), 0, RngRange(1.6f, 2.4f), 0xE2E8F0u);
            } else if (CursorIn(3, 22, 25, 58)) {
                react_[kR3] = 1.0f;
                pendingSfx_ = SfxEvent::SnowCrunch;
                for (int i = 0; i < 9; ++i) SpawnFx(FxKind::Puff, 7.0f + RngRange(0, 14), 28.0f + RngRange(0, 12), RngRange(-3, 3), RngRange(3, 8), 26.0f, 1.3f, 0xF8FAFCu);
            } else if (CursorIn(30, 42, 40, 57)) {
                react_[kR4] = 2.6f;
                pendingSfx_ = SfxEvent::LightSwitch;
            } else if (CursorIn(24, 36, 64, 56)) {
                lightOn_ = !lightOn_;
                pendingSfx_ = SfxEvent::LightSwitch;
                SpawnFx(FxKind::Sparkle, 50.0f, 44.0f, 0, 0, 0, 0.5f, 0xFDE68Au);
            } else if (CursorIn(30, 10, 66, 35) && birdClock_ < 0.0f) {
                birdClock_ = 0.0f;
                pendingSfx_ = SfxEvent::FrostChime;
            } else {
                pendingSfx_ = SfxEvent::SnowCrunch;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, 4.0f, 0, 0.6f, 0xBFDBFEu);
            }
            break;
        case DioramaScene::RainyLamp:
            if (CursorIn(16, 6, 34, 58)) {
                react_[kR0] = 1.1f;
                pendingSfx_ = SfxEvent::LightSwitch;
            } else if (CursorIn(38, 22, 66, 58)) {
                react_[kR1] = 1.3f;
                pendingSfx_ = SfxEvent::WaterPlink;
                SpawnBurst(52.0f, 31.0f, 12, 24.0f, 40.0f, 0xBAE6FDu, 0xFFFFFFu, 0.9f);
                SpawnHearts(52.0f, 22.0f, 1);
            } else if (CursorIn(64, 42, 80, 58)) {
                react_[kR2] = 2.2f;
                pendingSfx_ = SfxEvent::CatPurr;
                SpawnHearts(70.0f, 42.0f, 3);
            } else {
                pendingSfx_ = SfxEvent::WaterPlink;
                SpawnFx(FxKind::Ripple, cx, 57.0f, 0, 0, 0, 0.8f, 0xBAE6FDu);
                SpawnBurst(cx, 56.0f, 6, 14.0f, 60.0f, 0xBAE6FDu, 0xFFFFFFu, 0.6f);
            }
            break;
        case DioramaScene::SakuraShrine:
            if (CursorIn(33, 22, 47, 29)) {
                react_[kR3] = 2.0f;
                pendingSfx_ = SfxEvent::WindBell;
            } else if (CursorIn(2, 2, 56, 28)) {
                react_[kR0] = 1.6f;
                pendingSfx_ = SfxEvent::WindBell;
                for (int i = 0; i < 16; ++i) {
                    SpawnFx(FxKind::Dot, 8.0f + RngRange(0, 42), 12.0f + RngRange(0, 10), RngRange(-4, 8), RngRange(4, 12), 6.0f, RngRange(1.8f, 3.0f), (i & 1) ? 0xF9A8D4u : 0xFCE7F3u);
                }
            } else if (CursorIn(28, 30, 52, 48)) {
                react_[kR1] = 2.8f;
                pendingSfx_ = SfxEvent::CatPurr;
                SpawnHearts(40.0f, 30.0f, 2);
            } else if (CursorIn(62, 28, 82, 58)) {
                react_[kR2] = 1.5f;
                pendingSfx_ = SfxEvent::CampfirePoke;
                SpawnBurst(71.0f, 38.0f, 10, 16.0f, -4.0f, 0xFDE047u, 0xFB923Cu, 1.3f);
            } else {
                pendingSfx_ = SfxEvent::WindBell;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, 4.0f, 0, 0.6f, 0xF9A8D4u);
            }
            break;
        case DioramaScene::Stargazer:
            if (CursorIn(54, 34, 68, 57)) {
                react_[kR0] = 1.6f;
                pendingSfx_ = SfxEvent::FrostChime;
                SpawnHearts(61.0f, 33.0f, 1);
            } else if (CursorIn(12, 30, 45, 57)) {
                lightOn_ = !lightOn_;
                react_[kR1] = 1.0f;
                pendingSfx_ = SfxEvent::LightSwitch;
                for (int i = 0; i < 4; ++i) SpawnFx(FxKind::Dot, 28.0f + RngRange(-3, 3), 46.0f, RngRange(-8, 8), -RngRange(6, 14), 0, RngRange(0.8f, 1.6f), 0xBEF264u);
            } else if (CursorIn(66, 28, 84, 56)) {
                react_[kR2] = 1.2f;
                pendingSfx_ = SfxEvent::StarSparkle;
                SpawnFx(FxKind::Sparkle, 72.0f + std::cos(aimAngle_) * 14.0f, 43.0f - std::sin(aimAngle_) * 14.0f, 0, 0, 0, 0.9f, 0xBAE6FDu);
            } else {
                // Sky click: launch a shooting star from the cursor
                react_[kR3] = 0.8f;
                pendingSfx_ = SfxEvent::StarSparkle;
                SpawnFx(FxKind::Streak, cx, cy, RngRange(52.0f, 70.0f), RngRange(20.0f, 32.0f), 0, 0.9f, 0x7DD3FCu);
                SpawnFx(FxKind::Sparkle, cx, cy, 0, 0, 0, 0.5f, 0xFEF9C3u);
            }
            break;
        case DioramaScene::RamenStall:
            if (CursorIn(8, 22, 22, 42)) {
                react_[kR0] = 1.6f;
                pendingSfx_ = SfxEvent::WindBell;
                SpawnBurst(15.0f, 32.0f, 10, 18.0f, -6.0f, 0xFDE047u, 0xFB7185u, 1.0f);
            } else if (CursorIn(24, 26, 52, 46)) {
                react_[kR1] = 1.6f;
                pendingSfx_ = SfxEvent::SteamHiss;
                for (int i = 0; i < 6; ++i) {
                    SpawnFx(FxKind::Puff, 31.0f + RngRange(-4.0f, 4.0f), 39.0f, RngRange(-3.0f, 4.0f), -RngRange(7.0f, 13.0f), 0.0f, RngRange(1.3f, 2.1f), 0xF8FAFCu);
                }
                SpawnHearts(43.0f, 30.0f, 2);
            } else if (CursorIn(54, 34, 71, 56)) {
                react_[kR2] = 1.6f;
                pendingSfx_ = SfxEvent::MugClink;
                SpawnHearts(62.0f, 34.0f, 2);
            } else if (CursorIn(73, 42, 88, 57)) {
                react_[kR3] = 1.8f;
                pendingSfx_ = SfxEvent::CatPurr;
                SpawnHearts(80.0f, 41.0f, 3);
            } else {
                pendingSfx_ = SfxEvent::SteamHiss;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, -4.0f, 0, 0.6f, 0xFDE68Au);
            }
            break;
        case DioramaScene::CoffeeWindow:
            if (CursorIn(39, 39, 53, 52)) {
                // Click coffee mug -> fresh steam puff + hearts
                react_[kR0] = 1.6f;
                pendingSfx_ = SfxEvent::MugClink;
                for (int i = 0; i < 6; ++i) {
                    SpawnFx(FxKind::Puff, 45.0f + RngRange(-3.0f, 3.0f), 40.0f, RngRange(-2.5f, 3.0f), -RngRange(6.0f, 12.0f), 0.0f, RngRange(1.4f, 2.2f), 0xFEF3C7u);
                }
                SpawnHearts(45.0f, 36.0f, 2);
            } else if (CursorIn(58, 34, 82, 53)) {
                // Pet the ginger window cat -> joyful purr hop & hearts!
                react_[kR1] = 2.0f;
                pendingSfx_ = SfxEvent::CatPurr;
                SpawnHearts(69.0f, 34.0f, 3);
            } else if (CursorIn(30, 38, 39, 52)) {
                // Click candle -> toggle warm candle glow
                lightOn_ = !lightOn_;
                pendingSfx_ = SfxEvent::CampfirePoke;
                SpawnBurst(35.0f, 41.0f, 8, 16.0f, -8.0f, 0xFDE047u, 0xFB923Cu, 0.9f);
            } else if (CursorIn(18, 38, 31, 52)) {
                // Click potted plant -> leafy rustle + sparkles
                react_[kR2] = 1.4f;
                pendingSfx_ = SfxEvent::FrostChime;
                SpawnBurst(24.0f, 41.0f, 8, 15.0f, 12.0f, 0x86EFACu, 0x4ADE80u, 0.9f);
            } else {
                pendingSfx_ = SfxEvent::MugClink;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, -4.0f, 0, 0.65f, 0xFDE68Au);
            }
            break;
        case DioramaScene::Lighthouse:
            if (CursorIn(40, 8, 56, 26)) {
                // Click lighthouse lantern -> intense beacon flare + distant foghorn!
                react_[kR0] = 1.8f;
                pendingSfx_ = SfxEvent::Foghorn;
                SpawnBurst(48.0f, 15.0f, 12, 22.0f, 0.0f, 0xFEF08Au, 0xFDE047u, 1.0f);
            } else if (CursorIn(24, 36, 41, 49)) {
                // Click keeper's cottage -> toggle cozy window light
                lightOn_ = !lightOn_;
                pendingSfx_ = SfxEvent::LightSwitch;
                SpawnBurst(32.0f, 42.0f, 6, 14.0f, -4.0f, 0xFDE68Au, 0xFB923Cu, 0.8f);
            } else if (CursorIn(60, 12, 88, 32)) {
                // Click seagull -> playful dive & sparkle
                react_[kR1] = 1.6f;
                pendingSfx_ = SfxEvent::FrostChime;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, -5.0f, 0, 0.7f, 0xE0F2FEu);
            } else if (cy >= 52.0f) {
                // Click ocean waves -> seafoam splash!
                pendingSfx_ = SfxEvent::WaterPlink;
                SpawnBurst(cx, 54.0f, 10, 20.0f, 65.0f, 0xE0F2FEu, 0x7DD3FCu, 0.8f);
            } else {
                pendingSfx_ = SfxEvent::Foghorn;
                SpawnFx(FxKind::Sparkle, cx, cy, 0, -4.0f, 0, 0.6f, 0xFEF08Au);
            }
            break;
        case DioramaScene::Off:
        case DioramaScene::Auto:
        default:
            break;
    }
}

// =============================================================================
// Ambient particles (smoke, embers, rain, petals, fireflies) + cursor forces
// =============================================================================
void DesktopDiorama::StepParticles(float dt, DioramaScene eff, float wind) noexcept {
    const float spawnRate = (eff == DioramaScene::Campfire)     ? 6.0f :
                            (eff == DioramaScene::WinterCabin)  ? 3.2f :
                            (eff == DioramaScene::RainyLamp)    ? 11.0f :
                            (eff == DioramaScene::SakuraShrine) ? 3.8f :
                            (eff == DioramaScene::RamenStall)   ? 4.4f :
                            (eff == DioramaScene::CoffeeWindow) ? 3.6f :
                            (eff == DioramaScene::Lighthouse)   ? 5.0f : 4.0f;

    particleSpawnAccum_ += dt * spawnRate;
    while (particleSpawnAccum_ >= 1.0f) {
        particleSpawnAccum_ -= 1.0f;
        for (auto& pt : particles_) {
            if (!pt.active) {
                pt.active = true;
                pt.age = 0.0f;
                if (eff == DioramaScene::Campfire) {
                    pt.x = 46.0f + NextRng01() * 5.0f;
                    pt.y = 44.0f + NextRng01() * 3.0f;
                    pt.vx = wind * 9.0f + (NextRng01() - 0.5f) * 6.0f;
                    pt.vy = -(7.0f + NextRng01() * 9.0f);
                    pt.maxLife = 1.4f + NextRng01() * 1.4f;
                    pt.kind = (NextRng01() < 0.55f) ? 0u : 1u;
                } else if (eff == DioramaScene::WinterCabin) {
                    pt.x = 54.5f + (NextRng01() - 0.5f) * 2.0f;
                    pt.y = 17.0f;
                    pt.vx = wind * 8.0f + 1.8f;
                    pt.vy = -(4.5f + NextRng01() * 3.5f);
                    pt.maxLife = 2.4f + NextRng01() * 1.2f;
                    pt.kind = 0u;
                } else if (eff == DioramaScene::RainyLamp) {
                    pt.x = 8.0f + NextRng01() * 80.0f;
                    pt.y = 2.0f + NextRng01() * 10.0f;
                    pt.vx = wind * 14.0f - 4.0f;
                    pt.vy = 34.0f + NextRng01() * 18.0f;
                    pt.maxLife = 1.5f;
                    pt.kind = (NextRng01() < 0.35f) ? 1u : 0u;
                } else if (eff == DioramaScene::SakuraShrine) {
                    pt.x = 8.0f + NextRng01() * 44.0f;
                    pt.y = 14.0f + NextRng01() * 10.0f;
                    pt.vx = wind * 9.0f + 3.0f + (NextRng01() - 0.5f) * 3.0f;
                    pt.vy = 4.5f + NextRng01() * 4.5f;
                    pt.maxLife = 3.4f + NextRng01() * 1.6f;
                    pt.kind = (NextRng01() < 0.5f) ? 0u : 1u;
                } else if (eff == DioramaScene::RamenStall) {
                    const bool fromBowl = (NextRng01() < 0.38f);
                    pt.x = fromBowl ? (54.0f + NextRng01() * 4.0f) : (28.0f + NextRng01() * 7.0f);
                    pt.y = fromBowl ? 40.0f : 39.0f;
                    pt.vx = wind * 5.0f + (NextRng01() - 0.5f) * 2.5f;
                    pt.vy = -(4.8f + NextRng01() * 3.8f);
                    pt.maxLife = 1.6f + NextRng01() * 1.0f;
                    pt.kind = fromBowl ? 1u : 0u;
                } else if (eff == DioramaScene::CoffeeWindow) {
                    // Warm curling coffee steam wisps rising from the ceramic mug
                    pt.x = 43.0f + NextRng01() * 5.0f;
                    pt.y = 41.0f;
                    pt.vx = wind * 3.5f + (NextRng01() - 0.5f) * 2.2f;
                    pt.vy = -(4.5f + NextRng01() * 3.5f);
                    pt.maxLife = 1.8f + NextRng01() * 1.1f;
                    pt.kind = (NextRng01() < 0.5f) ? 0u : 1u;
                } else if (eff == DioramaScene::Lighthouse) {
                    // Sea spray mist flecks lifting off rocky surf
                    pt.x = 12.0f + NextRng01() * 72.0f;
                    pt.y = 54.0f + NextRng01() * 3.0f;
                    pt.vx = wind * 12.0f + (NextRng01() - 0.5f) * 8.0f;
                    pt.vy = -(5.5f + NextRng01() * 8.0f);
                    pt.maxLife = 0.8f + NextRng01() * 0.7f;
                    pt.kind = 0u;
                } else {
                    pt.x = 8.0f + NextRng01() * 80.0f;
                    pt.y = 26.0f + NextRng01() * 26.0f;
                    pt.vx = (NextRng01() - 0.5f) * 5.0f;
                    pt.vy = (NextRng01() - 0.5f) * 4.0f;
                    pt.maxLife = 3.0f + NextRng01() * 2.4f;
                    pt.kind = (NextRng01() < 0.6f) ? 0u : 1u;
                }
                break;
            }
        }
    }

    for (auto& pt : particles_) {
        if (!pt.active) continue;
        pt.age += dt;
        if (pt.age >= pt.maxLife) {
            pt.active = false;
            continue;
        }
        if (eff == DioramaScene::Campfire || eff == DioramaScene::WinterCabin ||
            eff == DioramaScene::RamenStall || eff == DioramaScene::CoffeeWindow) {
            pt.vx += (wind * 9.0f - pt.vx) * std::min(1.0f, dt * 1.6f);
        } else if (eff == DioramaScene::Lighthouse) {
            pt.vy += 18.0f * dt;  // Sea spray arcs gently back down to the waves
        } else if (eff == DioramaScene::SakuraShrine) {
            pt.vx += std::sin(animTime_ * 3.2f + pt.y * 0.25f) * 4.0f * dt;
        } else if (eff == DioramaScene::Stargazer) {
            pt.vx += std::sin(animTime_ * 2.1f + pt.y * 0.4f) * 3.0f * dt;
            pt.vy += std::cos(animTime_ * 1.8f + pt.x * 0.4f) * 2.5f * dt;
        }

        // Cursor forces: fireflies are curious and swarm around it, everything else gets gently blown away.
        if (cursorActive_) {
            const float dx = pt.x - cursorX_;
            const float dy = pt.y - cursorY_;
            const float d2 = dx * dx + dy * dy;
            if (eff == DioramaScene::Stargazer) {
                if (d2 < 900.0f && d2 > 4.0f) {
                    const float d = std::sqrt(d2);
                    const float pull = (d > 9.0f) ? 26.0f : -14.0f;
                    pt.vx -= dx / d * pull * dt;
                    pt.vy -= dy / d * pull * dt;
                    pt.vx *= (1.0f - 1.2f * dt);
                    pt.vy *= (1.0f - 1.2f * dt);
                }
            } else if (eff != DioramaScene::RainyLamp && d2 < 324.0f && d2 > 0.5f) {
                const float d = std::sqrt(d2);
                const float push = (1.0f - d / 18.0f) * 120.0f;
                pt.vx += dx / d * push * dt;
                pt.vy += dy / d * push * dt;
            }
        }

        pt.x += pt.vx * dt;
        pt.y += pt.vy * dt;
        if (pt.x < 1.0f || pt.x >= static_cast<float>(kCanvasW - 1u) ||
            pt.y < 0.0f || pt.y >= static_cast<float>(kCanvasH - 2u)) {
            pt.active = false;
        }
    }
}

// =============================================================================
// Update
// =============================================================================
void DesktopDiorama::ResetForOff() noexcept {
    if (lastEffectiveScene_ == DioramaScene::Off && !canvasBitmap_ && !warmHaloBrush_) {
        return;
    }
    lastEffectiveScene_ = DioramaScene::Off;
    cursorActive_ = false;
    pendingSfx_ = SfxEvent::None;
    for (auto& pt : particles_) pt.active = false;
    for (auto& f : fx_) f.active = false;
    react_.fill(0.0f);
    ReleaseGpuResources();
}

void DesktopDiorama::Update(const DioramaUpdateInput& in) noexcept {
    const DioramaScene eff = ResolveEffectiveScene(in.scene, in.activeWeather);
    if (eff == DioramaScene::Off) {
        ResetForOff();
        return;
    }

    if (eff != lastEffectiveScene_) {
        lastEffectiveScene_ = eff;
        for (auto& pt : particles_) pt.active = false;
        for (auto& f : fx_) f.active = false;
        react_.fill(0.0f);
        lightOn_ = true;
        lightLevel_ = 1.0f;
        birdClock_ = -1.0f;
        aimAngle_ = 0.8f;
        rasterAccum_ = 1.0f;
        bitmapDirty_ = true;
    }

    // When hidden (occluded behind a maximized window OR disabled in Fullscreen Zen),
    // ignore clicks/hover and skip particle/FX simulation completely (0% hidden CPU & zero phantom SFX!).
    if (!in.visible) {
        cursorActive_ = false;
        return;
    }

    animTime_ = in.simTime;
    cursorActive_ = in.cursorActive;
    cursorX_ = in.cursorX;
    cursorY_ = in.cursorY;
    windSmooth_ += (in.windDirection - windSmooth_) * std::min(1.0f, in.dt * 4.0f);

    const float targetPulse = in.audioReactive ? std::clamp(in.audioPulse, 0.0f, 1.0f) : 0.0f;
    audioPulseSmooth_ += (targetPulse - audioPulseSmooth_) * std::min(1.0f, in.dt * 16.0f);

    for (float& r : react_) {
        r = std::max(0.0f, r - in.dt);
    }

    if (in.clicked && cursorActive_) {
        HandleClick(eff);
        rasterAccum_ = 1.0f;
    }

    // Smooth light level (window / lamp / tent): off -> dim, lamp flicker on click
    float lightTarget = lightOn_ ? 1.0f : 0.10f;
    if (eff == DioramaScene::RainyLamp && react_[kR0] > 0.0f) {
        const float t = 1.1f - react_[kR0];
        lightTarget = (std::sin(t * 38.0f) > 0.2f && t < 0.8f) ? 1.0f : 0.12f;
        lightLevel_ = lightTarget;
    } else {
        lightLevel_ += (lightTarget - lightLevel_) * std::min(1.0f, in.dt * 9.0f);
    }

    // Telescope smoothly aims at the cursor (stargazer)
    if (eff == DioramaScene::Stargazer) {
        float target = 0.80f + 0.25f * std::sin(animTime_ * 0.35f);
        if (cursorActive_) {
            const float dx = std::max(8.0f, cursorX_ - 72.0f);
            const float dy = 43.0f - cursorY_;
            target = std::clamp(std::atan2(dy, dx), 0.22f, 1.38f);
        }
        aimAngle_ += (target - aimAngle_) * std::min(1.0f, in.dt * 6.0f);

        // sparkle trail while the cursor roams the night sky
        ambientFxAccum_ += in.dt;
        if (cursorActive_ && cursorY_ < 32.0f && ambientFxAccum_ > 0.16f) {
            ambientFxAccum_ = 0.0f;
            SpawnFx(FxKind::Sparkle, cursorX_ + RngRange(-3, 3), cursorY_ + RngRange(-2, 4), 0, 2.0f, 0, 0.5f, 0xBAE6FDu);
        }
    }

    // Deterministic dt-based ambient FX (never double-spawns across frame rate changes!)
    if (eff == DioramaScene::Campfire) {
        ambientFxAccum_ += in.dt;
        if (react_[kR3] <= 0.0f && !CursorIn(75, 42, 94, 57) && ambientFxAccum_ > 2.6f) {
            ambientFxAccum_ = 0.0f;
            SpawnFx(FxKind::Zzz, 77.0f, 48.0f, 2.0f, -5.0f, 0.0f, 1.6f, 0xE0E7FFu);
        }
    } else if (eff == DioramaScene::RainyLamp) {
        ambientFxAccum_ += in.dt;
        if (ambientFxAccum_ > 0.48f) {
            ambientFxAccum_ = 0.0f;
            SpawnFx(FxKind::Ripple, RngRange(10.0f, 88.0f), RngRange(56.0f, 61.0f), 0, 0, 0, 0.9f, 0x8FD3FFu);
        }
        if (react_[kR1] > 0.0f) {
            twirlFxAccum_ += in.dt;
            if (twirlFxAccum_ >= 0.14f) {
                twirlFxAccum_ = 0.0f;
                SpawnFx(FxKind::Dot, 52.0f + RngRange(-11.0f, 11.0f), 31.0f, RngRange(-18.0f, 18.0f), RngRange(2.0f, 10.0f), 70.0f, 0.7f, 0xBAE6FDu);
            }
        } else {
            twirlFxAccum_ = 0.0f;
        }
    } else if (eff == DioramaScene::SakuraShrine) {
        ambientFxAccum_ += in.dt;
        if (react_[kR1] <= 0.0f && ambientFxAccum_ > 1.9f) {
            ambientFxAccum_ = 0.0f;
            SpawnFx(FxKind::Zzz, 34.0f, 36.0f, 2.5f, -6.0f, 0, 2.2f, 0xE0E7FFu);
        }
    } else if (eff == DioramaScene::WinterCabin) {
        if (birdClock_ >= 0.0f) {
            birdClock_ += in.dt;
            if (birdClock_ > 6.0f) birdClock_ = -1.0f;
        }
        ambientFxAccum_ += in.dt;
        if (CursorIn(67, 33, 86, 58) && ambientFxAccum_ > 1.15f) {
            ambientFxAccum_ = 0.0f;
            SpawnFx(FxKind::Heart, 80.0f, 34.0f, 0, -9.0f, 0, 1.2f, 0xFB7185u);
        }
    }

    StepParticles(in.dt, eff, windSmooth_);
    StepFx(in.dt);

    const float prevFlash = lightningFlash_;
    lightningFlash_ = std::clamp(in.lightningFlash, 0.0f, 1.0f);
    weatherRaining_ = in.isRaining;

    // Cozy pixel-art cadence; faster while interacting or during a lightning strike.
    rasterAccum_ += in.dt;
    const bool flashSpike = (lightningFlash_ > 0.06f && std::abs(lightningFlash_ - prevFlash) > 0.04f);
    const float interval = (cursorActive_ || lightningFlash_ > 0.05f) ? 0.050f : 0.090f;
    if (in.visible && (rasterAccum_ >= interval || flashSpike)) {
        rasterAccum_ = flashSpike ? 0.0f : std::fmod(rasterAccum_, interval);
        RasterizeCurrentScene();
        bitmapDirty_ = true;
    } else if (!in.visible) {
        rasterAccum_ = std::min(rasterAccum_, interval);
    }
}

void DesktopDiorama::RasterizeCurrentScene() noexcept {
    ClearCanvas();
    switch (lastEffectiveScene_) {
        case DioramaScene::Campfire:     DrawCampfireScene(); break;
        case DioramaScene::WinterCabin:  DrawWinterCabinScene(); break;
        case DioramaScene::RainyLamp:    DrawRainyLampScene(); break;
        case DioramaScene::SakuraShrine: DrawSakuraShrineScene(); break;
        case DioramaScene::Stargazer:    DrawStargazerScene(); break;
        case DioramaScene::RamenStall:   DrawRamenStallScene(); break;
        case DioramaScene::CoffeeWindow: DrawCoffeeWindowScene(); break;
        case DioramaScene::Lighthouse:   DrawLighthouseScene(); break;
        case DioramaScene::Off:
        case DioramaScene::Auto:
        default: break;
    }
    DrawFx();

    // Weather <-> Diorama Cross-Reactions (zero extra GPU cost!):
    // 1) Active Rain adds glistening micro-splash glints onto top edges of non-rainy dioramas
    if (weatherRaining_ && lastEffectiveScene_ != DioramaScene::RainyLamp) {
        const int tick = static_cast<int>(animTime_ * 14.0f);
        for (int s = 0; s < 5; ++s) {
            const uint32_t h = static_cast<uint32_t>((tick * 131 + s * 977) ^ 0x5A3C1u);
            const int rx = 10 + static_cast<int>(h % (kCanvasW - 20u));
            for (int ry = 10; ry < 56; ++ry) {
                const uint32_t px = pixels_[static_cast<size_t>(ry) * kCanvasW + static_cast<size_t>(rx)];
                if ((px >> 24) > 190u) {
                    Plot(rx, ry - 1, 0xBAE6FDu, 195u);
                    if ((h & 1u) != 0u && rx + 1 < static_cast<int>(kCanvasW)) {
                        Plot(rx + 1, ry - 2, 0xE0F2FEu, 130u);
                    }
                    break;
                }
            }
        }
    }

    // 2) Lightning flash casts a crisp cool-blue atmospheric flash & rim highlight onto solid scene pixels
    if (lightningFlash_ > 0.03f) {
        const float k = std::clamp(lightningFlash_ * 0.42f, 0.0f, 0.45f);
        for (size_t i = 0; i < pixels_.size(); ++i) {
            const uint32_t p = pixels_[i];
            const uint32_t a = (p >> 24) & 0xFFu;
            if (a < 40u) continue;
            const uint32_t r = (p >> 16) & 0xFFu;
            const uint32_t g = (p >> 8) & 0xFFu;
            const uint32_t b = p & 0xFFu;
            // Premultiplied cool ice-blue lightning boost (0xC8E6FF)
            const uint32_t addR = static_cast<uint32_t>((200u * a * k) / 255.0f);
            const uint32_t addG = static_cast<uint32_t>((230u * a * k) / 255.0f);
            const uint32_t addB = static_cast<uint32_t>((255u * a * k) / 255.0f);
            const uint32_t nr = std::min<uint32_t>(a, r + addR);
            const uint32_t ng = std::min<uint32_t>(a, g + addG);
            const uint32_t nb = std::min<uint32_t>(a, b + addB);
            pixels_[i] = (a << 24) | (nr << 16) | (ng << 8) | nb;
        }
    }
}

// =============================================================================
// Scene 1: Campfire (two campers, sleeping pup)
// =============================================================================
void DesktopDiorama::DrawCampfireScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 9.0f);
    const float flare = std::min(1.0f, react_[kR0] / 0.6f);
    const bool hoverFire = CursorIn(38, 30, 58, 56);
    const float flicker = 0.86f + 0.14f * std::sin(animTime_ * 13.0f) + 0.22f * audioPulseSmooth_ +
                          (hoverFire ? 0.18f : 0.0f) + 0.55f * flare;
    const float leanBias = hoverFire ? ((cursorX_ > 48.0f) ? 1.6f : -1.6f) : 0.0f;
    const int sway = static_cast<int>(std::lround(windSmooth_ * 2.2f + std::sin(animTime_ * 8.0f) * 0.8f + leanBias));
    const int audioBob = (audioPulseSmooth_ > 0.24f) ? 1 : 0;
    const bool blink = ((frame % 38) == 0);
    const bool waveL = react_[kR1] > 0.0f;
    const bool cheersR = react_[kR2] > 0.0f;
    const bool dogAwake = react_[kR3] > 0.0f;
    const bool hoverL = CursorIn(17, 34, 37, 56);
    const bool hoverR = CursorIn(59, 34, 79, 56);
    const bool hoverDog = CursorIn(75, 42, 94, 57);

    glowCenterNormX_ = 0.50f;
    glowCenterNormY_ = 0.74f;
    glowStrength_ = std::clamp(0.75f * flicker, 0.45f, 1.25f);

    DrawPineTree(10, 56, 25, 0x16382Cu, 0x215C42u, false, 0);
    DrawPineTree(86, 56, 22, 0x16382Cu, 0x215C42u, false, 0);

    AddSoftPixelGlow(48, 50, 30, 0xF97316u, 0.20f * flicker);
    AddSoftPixelGlow(48, 51, 16, 0xFACC15u, 0.22f * flicker);

    DrawGround(55, 8, 0x4F9B57u, 0x30703Fu, 0x1C402Fu, 0x6CBF62u);
    for (int x = 33; x <= 63; ++x) {
        const float k = 1.0f - std::fabs(static_cast<float>(x) - 48.0f) / 16.0f;
        if (k > 0.0f) Plot(x, 55, 0xF6B85Cu, A8(170.0f * k * std::min(1.0f, flicker)));
    }

    // Seating logs
    FillRectPx(17, 52, 17, 4, 0x6B4226u);
    DrawHLine(17, 33, 52, 0x94623Au);
    DrawHLine(17, 33, 55, 0x432716u);
    FillRectPx(17, 53, 2, 2, 0xA9743Fu);
    FillRectPx(62, 52, 17, 4, 0x6B4226u);
    DrawHLine(62, 78, 52, 0x94623Au);
    DrawHLine(62, 78, 55, 0x432716u);
    FillRectPx(77, 53, 2, 2, 0xA9743Fu);

    // Left camper (crimson beanie, teal parka, warms hands / waves hello)
    {
        Chibi c;
        c.hat = 0xD6453Du; c.trim = 0xF4E6D0u; c.pom = 0xFEF3C7u;
        int lx = 0, ly = 0;
        LookToward(23, 37 + audioBob, 1, &lx, &ly);
        DrawChibiHead(23, 37 + audioBob, c, lx, ly, blink, (hoverL || waveL) ? 1 : 0, 1);
        FillRectPx(22, 44 + audioBob, 9, 7 - audioBob, 0x2B6F8Eu);
        DrawVLine(30, 45 + audioBob, 50, 0x4FA3C7u);
        DrawHLine(22, 30, 44 + audioBob, 0xF2A93Bu);
        Plot(22, 45 + audioBob, 0xD97706u);
        FillRectPx(29, 49, 7, 3, 0x2A3550u);
        FillRectPx(34, 52, 4, 3, 0x4A2E1Du);
        DrawHLine(34, 37, 52, 0x6B4226u);
        if (waveL) {
            const int wob = ((frame / 2) & 1);
            DrawVLine(31, 41, 46, 0x23607Cu);
            DrawVLine(32, 41, 46, 0x2B6F8Eu);
            FillRectPx(31 + wob, 38, 2, 3, 0xFFD9B4u);
        } else {
            DrawHLine(30, 34, 46, 0x23607Cu);
            DrawHLine(30, 34, 47, 0x2B6F8Eu);
            FillRectPx(35, 45, 2, 3, 0xFFD9B4u);
        }
    }

    // Right camper (olive hat, burgundy poncho, steaming mug)
    {
        Chibi c;
        c.hat = 0x5E8C2Fu; c.trim = 0xA3C95Au; c.pom = 0;
        int lx = 0, ly = 0;
        LookToward(66, 37, -1, &lx, &ly);
        const int bob = (audioBob && (frame & 1)) ? 1 : 0;
        DrawChibiHead(66, 37 + bob, c, lx, ly, blink, (hoverR || cheersR) ? 1 : 0, -1);
        FillRectPx(65, 44 + bob, 9, 7 - bob, 0x8B1E3Fu);
        DrawVLine(65, 45 + bob, 50, 0xC2335Eu);
        DrawHLine(65, 73, 44 + bob, 0xE8EEF5u);
        FillRectPx(60, 49, 7, 3, 0x2A3550u);
        FillRectPx(57, 52, 4, 3, 0x4A2E1Du);
        DrawHLine(57, 60, 52, 0x6B4226u);
        if (cheersR) {
            const int up = 6;
            DrawLinePx(64, 46, 61, 46 - up + 2, 0x6F1733u);
            DrawLinePx(64, 47, 61, 47 - up + 2, 0x8B1E3Fu);
            FillRectPx(57, 46 - up - 1, 3, 4, 0xF8FAFCu);
            Plot(56, 46 - up, 0xE2E8F0u);
            Plot(58, 46 - up - 2, 0xCBD5E1u, 160u);
        } else {
            DrawHLine(61, 64, 46, 0x6F1733u);
            DrawHLine(61, 64, 47, 0x8B1E3Fu);
            FillRectPx(57, 45, 3, 4, 0xF8FAFCu);
            Plot(56, 46, 0xE2E8F0u);
            Plot(57, 44 - (frame % 2), 0xE2E8F0u, 150u);
            Plot(58, 42 - (frame % 2), 0xCBD5E1u, 100u);
        }
    }

    // Pup next to the right log: sleeping curl, or sitting up when poked
    {
        const bool pupLook = hoverDog && !dogAwake;
        const uint32_t fur = 0xE3A15Bu, shade = 0xBC7A3Au, belly = 0xF6D7A7u;
        if (dogAwake || pupLook) {
            // sitting pup, looks at the cursor, tail wags
            FillRectPx(82, 48, 6, 7, fur);
            FillRectPx(83, 50, 3, 5, belly);
            FillRectPx(81, 43, 7, 6, fur);
            FillRectPx(80, 44, 2, 4, shade);       // floppy ear
            FillRectPx(87, 44, 2, 4, shade);
            const int ex = (cursorActive_ && cursorX_ < 84.0f) ? 0 : 1;
            Plot(83 + ex, 46, 0x1B1726u);
            Plot(86 + ex - 1, 46, 0x1B1726u);
            Plot(84 + ex, 48, 0x2B1B14u);
            if (dogAwake) Plot(84 + ex, 49, 0xF472B6u);  // tongue
            const int wag = (frame % 2) ? 1 : -1;
            DrawVLine(89 + (dogAwake ? wag : 0), 51, 54, shade);
            FillRectPx(83, 54, 2, 1, shade);
            FillRectPx(86, 54, 2, 1, shade);
        } else {
            // Curled-up sleeping pup: arched back, head resting on its paws, fluffy tail wrapped around
            const int breathe = ((frame / 6) % 2);
            const int by = 51 + breathe;
            DrawHLine(83, 88, by, Shade(fur, 1.12f));
            FillRectPx(81, by + 1, 10, 54 - by - 0, fur);
            DrawHLine(81, 90, 54, shade);
            FillRectPx(84, by + 1, 3, 2, Shade(fur, 1.1f));
            FillRectPx(76, 51, 6, 4, fur);          // head
            FillRectPx(75, 53, 3, 2, belly);        // muzzle
            Plot(75, 53, 0x2B1B14u);                // nose
            FillRectPx(77, 49, 2, 3, shade);        // floppy ear
            DrawHLine(78, 79, 52, 0x6B3F1Fu);       // closed eye
            FillRectPx(89, 50, 3, 3, fur);          // tail
            Plot(91, 50, belly);
            Plot(92, 51, belly);
        }
    }

    // Crossed fire logs + stone ring
    FillRectPx(42, 53, 13, 2, 0x4A2A15u);
    DrawHLine(43, 53, 52, 0x7A4A22u);
    DrawHLine(41, 55, 54, 0x2E190Du);
    for (int sx : {41, 44, 48, 52, 55}) {
        FillRectPx(sx - 1, 55, 3, 2, 0x56637Au);
        Plot(sx, 55, 0xA7B4C8u);
    }

    ApplyOutline(55);

    // Animated multi-layer flame
    {
        const int extraH = static_cast<int>(std::lround(audioPulseSmooth_ * 3.0f + (hoverFire ? 2.0f : 0.0f) + flare * 6.0f));
        const int fH = 10 + (frame % 3) + extraH;
        for (int row = 0; row < fH; ++row) {
            const float u = static_cast<float>(row) / static_cast<float>(std::max(1, fH));
            const int halfW = std::max(0, static_cast<int>(std::lround((1.0f - u * u) * (4.4f + flare * 1.5f))));
            const int shift = static_cast<int>(std::lround(static_cast<float>(sway) * u));
            const int py = 53 - row;
            DrawHLine(48 - halfW + shift, 48 + halfW + shift, py, (u < 0.45f) ? 0xEA580Cu : 0xDC2626u);
            if (halfW >= 1 && u < 0.78f) DrawHLine(48 - (halfW - 1) + shift, 48 + (halfW - 1) + shift, py, 0xF97316u);
            if (halfW >= 2 && u < 0.56f) DrawHLine(48 - (halfW - 2) + shift / 2, 48 + (halfW - 2) + shift / 2, py, 0xFACC15u);
            if (row <= 3 && halfW >= 2) DrawHLine(47, 49, py, 0xFEF9C3u);
        }
    }

    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const float life = 1.0f - (pt.age / pt.maxLife);
        Plot(static_cast<int>(pt.x), static_cast<int>(pt.y), (pt.kind == 0u) ? 0xFACC15u : 0xFB923Cu, A8(life * 200.0f + 70.0f));
    }
}

// =============================================================================
// Scene 2: Snowy Winter Cabin (fairy lights, cardinal, snowman, tree)
// =============================================================================
void DesktopDiorama::DrawWinterCabinScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 8.0f);
    const float lamp = lightLevel_;
    const float warmGlow = (0.85f + 0.15f * std::sin(animTime_ * 6.5f) + 0.25f * audioPulseSmooth_) * lamp;
    const bool hoverSnowman = CursorIn(67, 33, 86, 58);
    const float jumpT = std::clamp(1.0f - react_[kR0] / 0.7f, 0.0f, 1.0f);
    const int jump = (react_[kR0] > 0.0f) ? static_cast<int>(std::lround(std::sin(jumpT * kPi) * 5.0f)) : 0;
    const bool doorOpen = react_[kR4] > 0.0f;
    const int treeShake = (react_[kR3] > 0.0f) ? (((frame & 1) ? 1 : -1)) : 0;

    glowCenterNormX_ = 0.51f;
    glowCenterNormY_ = 0.69f;
    glowStrength_ = std::clamp(0.62f * warmGlow, 0.05f, 0.95f);

    DrawPineTree(13, 56, 30, 0x163A32u, 0x1F5246u, true, treeShake);
    DrawPineTree(91, 56, 18, 0x163A32u, 0x1F5246u, true, 0);

    DrawGround(55, 8, 0xFAFCFFu, 0xDBE8FBu, 0x9DB8E2u, 0xFFFFFFu);
    // Little footprints in the snow from the door to the snowman
    for (int x = 43; x <= 70; x += 5) {
        Plot(x, 57, 0xB4C8EBu);
        Plot(x + 2, 58, 0xB4C8EBu);
    }

    // Chimney
    FillRectPx(52, 18, 6, 13, 0x56657Bu);
    DrawVLine(52, 18, 30, 0x7587A0u);
    DrawHLine(51, 58, 18, 0xF8FAFCu);
    Plot(54, 21, 0x3A465Au); Plot(56, 24, 0x3A465Au);

    // Timber walls
    FillRectPx(26, 36, 36, 19, 0x7E3A12u);
    for (int y = 37; y < 55; y += 3) {
        DrawHLine(26, 61, y, 0x5C280Cu);
        DrawHLine(26, 61, y + 1, 0x9A4A18u);
    }
    DrawVLine(26, 36, 54, 0x451A03u);
    DrawVLine(61, 36, 54, 0x451A03u);

    // Snowy A-frame roof
    for (int row = 0; row < 16; ++row) {
        const int lx = 44 - row - 4;
        const int rx = 44 + row + 4;
        const int py = 21 + row;
        DrawHLine(lx, rx, py, 0x3A475Du);
        DrawHLine(lx, rx, py - 1, (row % 2 == 0) ? 0xF8FAFCu : 0xE4EBF5u);
    }
    DrawHLine(22, 66, 36, 0xF8FAFCu);
    DrawHLine(23, 65, 37, 0xBFDBFEu);
    for (int ix : {25, 34, 49, 62}) DrawVLine(ix, 38, 40, 0x8FDCFFu);

    // Fairy lights along the eave (twinkle, pulse with the music)
    static constexpr uint32_t kBulbs[4] = {0xFB7185u, 0xFDE047u, 0x86EFACu, 0x7DD3FCu};
    for (int i = 0; i < 11; ++i) {
        const int bx = 25 + i * 4;
        const int by = 38 + ((i & 1) ? 1 : 0);
        const bool on = (((frame / 3) + i) % 3 != 0) || audioPulseSmooth_ > 0.3f;
        Plot(bx, by, on ? kBulbs[i & 3] : Shade(kBulbs[i & 3], 0.45f));
        if (on) Plot(bx, by + 1, kBulbs[i & 3], 90u);
    }

    // Door (opens on click: warm interior + wreath)
    if (doorOpen) {
        FillRectPx(31, 43, 8, 12, 0xFDE68Au);
        FillRectPx(32, 44, 6, 10, 0xFEF9C3u);
        FillRectPx(30, 43, 2, 12, 0x451A03u);
        Plot(35, 53, 0xF59E0Bu);
        // cat silhouette peeking
        FillRectPx(34, 50, 3, 4, 0x3B2A25u);
        Plot(34, 49, 0x3B2A25u); Plot(36, 49, 0x3B2A25u);
    } else {
        FillRectPx(31, 43, 8, 12, 0x451A03u);
        FillRectPx(32, 44, 6, 10, 0x5C280Cu);
        Plot(36, 49, 0xFACC15u);
        FillCirclePx(34, 46, 1, 0x2E8B57u);
        Plot(34, 44, 0xDC2626u);
    }

    // Window
    if (lamp > 0.2f) AddSoftPixelGlow(50, 45, 15, 0xF59E0Bu, 0.25f * warmGlow);
    FillRectPx(44, 40, 12, 10, 0x3B1D0Au);
    const uint32_t winCol = Mix(0x2C2F4Eu, 0xFDE047u, lamp);
    FillRectPx(45, 41, 10, 8, winCol);
    FillRectPx(46, 42, 8, 6, Mix(0x353963u, 0xFEF9C3u, lamp));
    DrawVLine(50, 41, 48, 0x451A03u);
    DrawHLine(45, 54, 45, 0x451A03u);
    DrawHLine(43, 57, 55, 0xFDE68Au, A8(165.0f * lamp));
    if (lamp > 0.5f) {
        // Silhouette of a tiny plant on the sill
        Plot(47, 48, 0x15803Du); Plot(48, 47, 0x22C55Eu);
    }

    // Snowman (hops when clicked, waves when hovered)
    {
        const int sx = 76;
        const int yo = -jump;
        FillCirclePx(sx, 51 + yo, 5, 0xE4EAF3u);
        FillCirclePx(sx - 1, 50 + yo, 4, 0xF8FAFCu);
        FillCirclePx(sx, 43 + yo, 3, 0xF8FAFCu);
        int lx = 0, ly = 0;
        LookToward(sx - 3, 40 + yo, 0, &lx, &ly);
        Plot(sx - 1 + lx, 42 + yo, 0x0F172Au);
        Plot(sx + 1 + lx, 42 + yo, 0x0F172Au);
        DrawHLine(sx + lx, sx + 2 + lx, 43 + yo, 0xF97316u);
        DrawHLine(sx - 3, sx + 3, 46 + yo, 0xDC2626u);
        const int tailDir = (windSmooth_ >= 0.0f) ? 1 : -1;
        Plot(sx + tailDir * 3, 47 + yo, 0xEF4444u);
        Plot(sx + tailDir * (4 + (frame % 2)), 48 + yo, 0xDC2626u);
        Plot(sx, 49 + yo, 0x1E293Bu);
        Plot(sx, 52 + yo, 0x1E293Bu);
        const int hatLift = (hoverSnowman && (frame % 6 < 3)) ? 1 : 0;
        DrawHLine(sx - 4, sx + 4, 39 + yo - hatLift, 0x1E293Bu);
        FillRectPx(sx - 2, 36 + yo - hatLift, 5, 3, 0x0F172Au);
        DrawHLine(sx - 2, sx + 2, 38 + yo - hatLift, 0xDC2626u);
        const int waveUp = (hoverSnowman || jump > 0) ? (3 + (frame % 2)) : 0;
        DrawHLine(sx - 7, sx - 4, 49 + yo - waveUp, 0x5C3A21u);
        DrawHLine(sx + 4, sx + 7, 49 + yo - waveUp, 0x5C3A21u);
    }

    // Cardinal on the roof ridge (flies away when poked, comes back later)
    {
        const float t = birdClock_;
        float bx = 43.0f, by = 17.0f;
        bool flying = false, visible = true;
        if (t >= 0.0f) {
            if (t < 1.6f) {
                flying = true;
                bx = 43.0f + t * 48.0f;
                by = 17.0f - t * 11.0f + 3.0f * std::sin(t * 9.0f);
            } else if (t < 4.2f) {
                visible = false;
            } else {
                const float u = std::clamp((t - 4.2f) / 1.8f, 0.0f, 1.0f);
                const float e = 1.0f - (1.0f - u) * (1.0f - u);
                bx = -6.0f + (43.0f + 6.0f) * e;
                by = 6.0f + 11.0f * e + ((u < 0.9f) ? 2.0f * std::sin(t * 8.0f) : 0.0f);
                flying = (u < 0.9f);
            }
        }
        if (visible) {
            const int ix = static_cast<int>(std::lround(bx));
            int iy = static_cast<int>(std::lround(by));
            const bool birdHover = CursorIn(36, 10, 54, 24);
            if (!flying && birdHover && (frame % 4 < 2)) iy -= 1;
            FillRectPx(ix, iy + 1, 4, 2, 0xD9363Eu);
            FillRectPx(ix + 2, iy, 2, 2, 0xE24A4Fu);
            Plot(ix + 3, iy, 0x15101Cu);
            Plot(ix + 4, iy + 1, 0xF59E0Bu);
            Plot(ix - 1, iy + 2, 0x9F1F27u);
            Plot(ix, iy + 2, 0x9F1F27u);
            if (flying) {
                const bool up = (frame & 1) != 0;
                Plot(ix + 1, up ? iy - 1 : iy + 3, 0x9F1F27u);
                Plot(ix + 1, up ? iy - 2 : iy + 4, 0xB92C35u);
                Plot(ix, up ? iy - 1 : iy + 3, 0x9F1F27u);
            } else {
                Plot(ix + 1, iy + 1, 0x9F1F27u);
                Plot(ix + 1, iy + 2, 0xB92C35u);
            }
        }
    }

    ApplyOutline(55);

    // Chimney smoke
    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const float u = pt.age / pt.maxLife;
        FillCirclePx(static_cast<int>(pt.x), static_cast<int>(pt.y), (u > 0.55f) ? 2 : 1, 0xE2E8F0u,
                     A8((1.0f - u) * 195.0f + 18.0f));
    }
}

// =============================================================================
// Scene 3: Rainy Streetlamp (umbrella traveler + cat)
// =============================================================================
void DesktopDiorama::DrawRainyLampScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 10.0f);
    const float lampPulse = (0.90f + 0.10f * std::sin(animTime_ * 4.5f) + 0.22f * audioPulseSmooth_) * lightLevel_;
    const bool blink = ((frame % 42) == 0);
    const bool hoverTrav = CursorIn(38, 22, 66, 58);
    const bool hoverCat = CursorIn(64, 42, 80, 58);
    const bool twirl = react_[kR1] > 0.0f;
    const bool purr = react_[kR2] > 0.0f || hoverCat;
    const int bob = (audioPulseSmooth_ > 0.26f) ? 1 : 0;

    glowCenterNormX_ = 0.30f;
    glowCenterNormY_ = 0.28f;
    glowStrength_ = std::clamp(0.70f * lampPulse, 0.05f, 1.05f);

    // Soft lamp light cone
    for (int y = 20; y <= 55; ++y) {
        const float u = static_cast<float>(y - 20) / 35.0f;
        const int halfW = 4 + static_cast<int>(u * 19.0f);
        for (int dx = -halfW; dx <= halfW; ++dx) {
            const float e = 1.0f - std::fabs(static_cast<float>(dx)) / static_cast<float>(halfW + 1);
            const float a = e * e * (1.0f - u * 0.55f) * 74.0f * lampPulse;
            if (a > 2.0f) Plot(29 + dx, y, 0xFDE047u, A8(a));
        }
    }
    AddSoftPixelGlow(29, 17, 16, 0xFACC15u, 0.28f * lampPulse);

    DrawGround(55, 8, 0x5A6E8Cu, 0x34445Eu, 0x1A2333u, 0x4B5F7Cu);
    for (int d = 0; d < 6; ++d) {
        const int hw = 9 - d;
        for (int dx = -hw; dx <= hw; ++dx) {
            const float k = (1.0f - static_cast<float>(std::abs(dx)) / static_cast<float>(hw + 1)) * (1.0f - static_cast<float>(d) / 6.0f);
            const bool shimmer = ((Hash2(dx, d + (frame / 3)) & 3u) != 0u);
            if (shimmer) Plot(29 + dx, 56 + d, 0xF5B341u, A8(130.0f * k * lampPulse));
        }
    }

    // Vintage iron streetlamp
    DrawVLine(22, 11, 54, 0x222C3Eu);
    DrawVLine(23, 11, 54, 0x3B4A63u);
    FillRectPx(20, 51, 6, 5, 0x222C3Eu);
    DrawHLine(21, 24, 51, 0x4E5F7Cu);
    DrawHLine(22, 30, 10, 0x3B4A63u);
    Plot(29, 11, 0x4E5F7Cu);
    DrawHLine(26, 32, 12, 0x222C3Eu);
    {
        const uint32_t glass = Mix(0x3A3328u, 0xF59E0Bu, lightLevel_);
        FillRectPx(26, 13, 7, 7, glass);
        FillRectPx(27, 14, 5, 5, Mix(0x4A4030u, 0xFEF08Au, lightLevel_));
        FillRectPx(28, 15, 3, 3, Mix(0x5A5040u, 0xFEFCE8u, lightLevel_));
        DrawHLine(27, 31, 20, 0x222C3Eu);
    }

    // Traveler with yellow raincoat + red umbrella
    {
        const int ux = 52;
        const int hop = twirl ? ((frame % 4 < 2) ? 1 : 0) : 0;
        const int uy = 30 + bob - hop;
        int tilt = 0;
        if (hoverTrav && cursorActive_) tilt = (cursorX_ > static_cast<float>(ux) + 4.0f) ? 1 : ((cursorX_ < static_cast<float>(ux) - 4.0f) ? -1 : 0);
        // Umbrella canopy (stripes spin while twirling)
        const uint32_t cA = 0xDC2626u, cB = twirl ? 0xFDE68Au : 0xB91C1Cu;
        for (int i = -11; i <= 11; ++i) {
            const int top = uy - 3 + (i * i * 4) / 121;
            const uint32_t col = ((((i + 11) + (twirl ? frame : 0)) / 3) & 1) ? cB : cA;
            DrawVLine(ux + i + tilt, top, uy + 1, col);
        }
        DrawHLine(ux - 11 + tilt, ux + 11 + tilt, uy + 1, 0x7F1D1Du);
        for (int i = -10; i <= 10; i += 5) Plot(ux + i + tilt, uy + 2, 0xDC2626u);  // scalloped edge
        Plot(ux + tilt, uy - 3, 0xE2E8F0u);
        Plot(ux - 4 + tilt, uy - 1, 0xFCA5A5u);
        DrawVLine(ux, uy + 2, uy + 15, 0x94A3B8u);

        Chibi c;
        c.hat = 0xF2C230u; c.trim = 0xD8A31Au; c.pom = 0; c.hair = 0xD8A31Au;
        int lx = 0, ly = 0;
        LookToward(ux - 3, uy + 5, 0, &lx, &ly);
        DrawChibiHead(ux - 3, uy + 4, c, lx, ly, blink, hoverTrav ? 1 : 0, 0);
        FillRectPx(ux - 5, uy + 11, 9, 9, 0xEAB308u);
        DrawVLine(ux - 5, uy + 11, uy + 19, 0xFACC15u);
        DrawVLine(ux + 3, uy + 11, uy + 19, 0xB88A06u);
        FillRectPx(ux - 1, uy + 12, 1, 7, 0xB88A06u);   // coat seam
        Plot(ux + 4, uy + 12, 0xFFD9B4u);               // hand on the handle
        FillRectPx(ux - 4, 51, 3, 5, 0x222C3Eu);
        FillRectPx(ux + 1, 51, 3, 5, 0x222C3Eu);
        FillRectPx(ux - 5, 54, 4, 2, 0xDC2626u);
        FillRectPx(ux + 1, 54, 4, 2, 0xDC2626u);
    }

    // Cat sitting under the lamp's edge
    {
        const int cx = 68;
        const bool happy = purr;
        const uint32_t fur = 0xF2812Cu, shade = 0xC9611Bu, lite = 0xFBB26Au;
        const int cb = happy ? 0 : ((frame / 7) & 1);
        FillRectPx(cx, 49, 7, 7, fur);
        FillRectPx(cx + 1, 51, 3, 5, lite);
        DrawVLine(cx + 6, 50, 55, shade);
        FillRectPx(cx - 1, 43 - 0, 8, 6, fur);             // head
        Plot(cx - 1, 42, fur); Plot(cx, 41, shade); Plot(cx + 6, 42, fur); Plot(cx + 5, 41, shade);   // ears
        Plot(cx, 42, 0xF9A8B8u); Plot(cx + 5, 42, 0xF9A8B8u);
        int lx = 0, ly = 0;
        LookToward(cx - 1, 43, -1, &lx, &ly);
        if (happy || blink) {
            Plot(cx + 1, 46, 0x2B1B14u); Plot(cx + 2, 45, 0x2B1B14u);
            Plot(cx + 4, 46, 0x2B1B14u); Plot(cx + 5, 45, 0x2B1B14u);
        } else {
            Plot(cx + 1 + (lx > 0 ? 1 : 0), 45 + ly, 0xFEF08Au);
            Plot(cx + 4 + (lx > 0 ? 1 : 0), 45 + ly, 0xFEF08Au);
            Plot(cx + 1 + (lx > 0 ? 1 : 0), 46 + ly, 0x1B1726u);
            Plot(cx + 4 + (lx > 0 ? 1 : 0), 46 + ly, 0x1B1726u);
        }
        Plot(cx + 3, 47, 0xF9A8B8u);
        DrawHLine(cx - 2, cx, 47, 0xFFFFFFu, 150u);   // whiskers
        DrawHLine(cx + 6, cx + 8, 47, 0xFFFFFFu, 150u);
        const int tail = happy ? (3 + ((frame / 2) & 1)) : (1 + cb);
        DrawVLine(cx + 7, 55 - tail, 54, fur);
        Plot(cx + 7, 54 - tail, lite);
        FillRectPx(cx + 1, 55, 2, 1, shade);
        FillRectPx(cx + 4, 55, 2, 1, shade);
    }

    ApplyOutline(55);

    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const int rx = static_cast<int>(pt.x);
        const int ry = static_cast<int>(pt.y);
        const uint32_t col = (rx >= 14 && rx <= 44) ? 0xFEF08Au : 0x9CCBFFu;
        Plot(rx, ry, col, 190u);
        Plot(rx, ry - 1, col, 110u);
    }
}

// =============================================================================
// Scene 4: Sakura Shrine (trunk, paper lantern, napping cat, stone lantern)
// =============================================================================
void DesktopDiorama::DrawSakuraShrineScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 8.0f);
    const float shake = std::min(1.0f, react_[kR0] / 1.0f);
    const float swayF = windSmooth_ * 2.0f + std::sin(animTime_ * 2.4f) * 1.0f + std::sin(animTime_ * 14.0f) * 1.4f * shake;
    const int sway = static_cast<int>(std::lround(swayF));
    const float toroGlow = (0.86f + 0.14f * std::sin(animTime_ * 6.0f) + 0.25f * audioPulseSmooth_ + 0.7f * std::min(1.0f, react_[kR2]));
    const bool awake = react_[kR1] > 0.0f;
    const bool hoverCat = CursorIn(28, 30, 52, 48);
    const bool hoverBranch = CursorIn(2, 2, 56, 28);

    glowCenterNormX_ = 0.74f;
    glowCenterNormY_ = 0.62f;
    glowStrength_ = std::clamp(0.58f * toroGlow, 0.32f, 1.0f);

    DrawGround(55, 8, 0x5CA654u, 0x3A7A45u, 0x24472Fu, 0x7BC96Au);
    for (int px : {16, 25, 44, 59, 80, 84, 13, 70}) {
        Plot(px, 55, 0xF9A8D4u);
        Plot(px + 1, 56, 0xFCE7F3u);
    }

    // Gnarled trunk on the left with roots
    for (int y = 14; y <= 55; ++y) {
        const int w = 5 + ((y > 46) ? (y - 46) / 2 : 0);
        const int off = static_cast<int>(std::lround(std::sin(static_cast<float>(y) * 0.18f) * 1.0f));
        FillRectPx(3 + off, y, w, 1, 0x5B2E16u);
        Plot(3 + off, y, 0x7A4425u);
        Plot(4 + off, y, 0x7A4425u);
        Plot(3 + off + w - 1, y, 0x3A1C0Cu);
        if ((Hash2(y, 3) & 7u) == 0u) Plot(5 + off, y, 0x3A1C0Cu);
    }
    // Branches
    DrawLinePx(7, 22, 20, 16, 0x5B2E16u);  DrawLinePx(7, 23, 20, 17, 0x4A2411u);
    DrawLinePx(20, 16, 36, 17, 0x5B2E16u); DrawLinePx(20, 17, 36, 18, 0x4A2411u);
    DrawLinePx(34, 17, 50, 19, 0x5B2E16u);
    DrawLinePx(14, 19, 15, 26, 0x4A2411u);

    // Hanging chochin paper lantern (swings on its own, more when poked)
    {
        const float swing = std::sin(animTime_ * 3.0f) * (0.6f + 1.8f * std::min(1.0f, react_[kR3] / 1.5f) + (hoverBranch ? 0.4f : 0.0f)) + swayF * 0.2f;
        const int lx = 40 + static_cast<int>(std::lround(swing));
        DrawVLine(40, 18, 21, 0x3A1C0Cu);
        FillRectPx(lx - 2, 22, 5, 1, 0x222222u);
        FillRectPx(lx - 3, 23, 7, 5, 0xE23D3Du);
        FillRectPx(lx - 2, 24, 5, 3, 0xFF7B6Bu);
        DrawHLine(lx - 3, lx + 3, 25, 0xB91C1Cu);
        FillRectPx(lx - 2, 28, 5, 1, 0x222222u);
        Plot(lx, 29, 0xFACC15u); Plot(lx, 30, 0xFACC15u);
        AddSoftPixelGlow(lx, 25, 8, 0xFF8A65u, 0.18f * toroGlow);
    }

    // Bench
    FillRectPx(22, 46, 36, 3, 0x9A4A12u);
    DrawHLine(22, 57, 46, 0xC2701Fu);
    FillRectPx(25, 49, 3, 6, 0x6F3510u);
    FillRectPx(52, 49, 3, 6, 0x6F3510u);
    DrawHLine(28, 51, 51, 0x5C280Cu);

    // Napping calico cat (wakes up and stretches when poked)
    {
        const int cx = 34;
        const int cy = awake ? 38 : 40;
        if (awake) {
            const float st = 1.0f - std::min(1.0f, react_[kR1] / 2.8f);
            const int stretch = (st < 0.45f) ? static_cast<int>(st / 0.45f * 4.0f) : 4 - static_cast<int>((st - 0.45f) / 0.55f * 3.0f);
            FillRectPx(cx, cy + 3, 12 + stretch / 2, 5, 0xF8FAFCu);
            FillRectPx(cx + 5, cy + 3, 4, 3, 0xFB923Cu);
            FillRectPx(cx + 9, cy + 5, 3, 3, 0x334155u);
            FillRectPx(cx - 2, cy - 1, 7, 6, 0xF8FAFCu);        // sitting head
            Plot(cx - 2, cy - 2, 0xFB923Cu); Plot(cx + 4, cy - 2, 0xF8FAFCu);
            Plot(cx - 1, cy - 1, 0xF9A8D4u);
            int lx = 0, ly = 0;
            LookToward(cx - 3, cy - 1, 1, &lx, &ly);
            Plot(cx - 1 + (lx > 0 ? 1 : 0), cy + 1, 0x0F172Au);
            Plot(cx + 2 + (lx > 0 ? 1 : 0), cy + 1, 0x0F172Au);
            Plot(cx + 1, cy + 3, 0xF9A8D4u);
            DrawVLine(cx + 13, cy + 3, cy + 8 - (frame & 1), 0xF8FAFCu);
            Plot(cx + 13, cy + 8, 0xFB923Cu);
        } else {
            FillRectPx(cx, cy + 1, 12, 5, 0xF8FAFCu);
            DrawHLine(cx + 1, cx + 10, cy, 0xF8FAFCu);
            FillRectPx(cx + 5, cy, 4, 3, 0xFB923Cu);
            FillRectPx(cx + 9, cy + 2, 3, 3, 0x334155u);
            FillRectPx(cx - 2, cy - 2, 6, 5, 0xF8FAFCu);
            Plot(cx - 2, cy - 3, 0xFB923Cu);
            Plot(cx + 3, cy - 3, (hoverCat && (frame % 6 < 2)) ? 0xF9A8D4u : 0xF8FAFCu);
            Plot(cx - 1, cy - 2, 0xF9A8D4u);
            if (hoverCat) {
                Plot(cx - 1, cy, 0x0F172Au);
                Plot(cx + 2, cy, 0x0F172Au);
            } else {
                DrawHLine(cx - 1, cx, cy, 0x475569u);
                DrawHLine(cx + 2, cx + 3, cy, 0x475569u);
            }
            const int breathe = (frame / 7) & 1;
            DrawHLine(cx + 1, cx + 10, cy + breathe, 0xFFFFFFu, 120u);
            const int wag = ((frame / 6) % 3) - 1;
            DrawVLine(cx + 12, cy + 3, cy + 7, 0xF8FAFCu);
            Plot(cx + 12 + wag, cy + 8, 0xFB923Cu);
            Plot(cx + 12 + wag * 2, cy + 9, 0xFB923Cu);
        }
    }

    // Stone garden lantern (toro)
    {
        const int lx = 71;
        AddSoftPixelGlow(lx, 39, 14, 0xF59E0Bu, 0.25f * toroGlow);
        FillRectPx(lx - 4, 52, 9, 4, 0x56637Au);
        FillRectPx(lx - 2, 43, 5, 9, 0x6F7F99u);
        DrawVLine(lx - 2, 43, 51, 0x9AA9C0u);
        FillRectPx(lx - 4, 36, 9, 7, 0x56637Au);
        FillRectPx(lx - 2, 37, 5, 5, 0xFDE047u);
        FillRectPx(lx - 1, 38, 3, 3, 0xFEF9C3u);
        DrawHLine(lx - 6, lx + 6, 35, 0x6F7F99u);
        DrawHLine(lx - 5, lx + 5, 34, 0x9AA9C0u);
        DrawHLine(lx - 3, lx + 3, 33, 0x6F7F99u);
        Plot(lx, 32, 0x9AA9C0u);
    }

    // Blossom clusters
    const std::pair<int, int> clusters[8] = {
        {11, 14}, {20, 11}, {28, 15}, {37, 13}, {46, 17}, {16, 19}, {33, 20}, {50, 21}
    };
    for (int i = 0; i < 8; ++i) {
        const int bx = clusters[i].first + ((i > 2) ? sway : sway / 2);
        const int by = clusters[i].second;
        FillCirclePx(bx, by, 5, 0xF472B6u);
        FillCirclePx(bx - 1, by - 1, 3, 0xF9A8D4u);
        Plot(bx - 2, by - 2, 0xFCE7F3u);
        Plot(bx + 1, by - 1, 0xFCE7F3u);
        Plot(bx + 2, by + 2, 0xDB5A9Au);
        Plot(bx - 3, by + 1, 0xDB5A9Au);
    }

    ApplyOutline(55);

    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        Plot(static_cast<int>(pt.x), static_cast<int>(pt.y), (pt.kind == 0u) ? 0xF9A8D4u : 0xFCE7F3u, 225u);
        Plot(static_cast<int>(pt.x) + 1, static_cast<int>(pt.y), 0xF9A8D4u, 120u);
    }
}

// =============================================================================
// Scene 5: Stargazer Camp (glowing tent + astronomer + cursor-aimed telescope)
// =============================================================================
void DesktopDiorama::DrawStargazerScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 8.0f);
    const float tent = lightLevel_;
    const float tentGlow = (0.86f + 0.14f * std::sin(animTime_ * 4.0f) + 0.24f * audioPulseSmooth_) * tent;
    const bool blink = ((frame % 40) == 0);
    const bool wave = react_[kR0] > 0.0f;
    const bool hoverAstro = CursorIn(54, 34, 68, 57);
    const int bob = (audioPulseSmooth_ > 0.28f) ? 1 : 0;

    glowCenterNormX_ = 0.29f;
    glowCenterNormY_ = 0.72f;
    glowStrength_ = std::clamp(0.68f * tentGlow, 0.05f, 1.0f);

    // Twinkling stars (they sparkle brighter when the cursor roams the sky)
    const std::pair<int, int> stars[8] = {{16, 10}, {36, 7}, {54, 12}, {74, 8}, {84, 18}, {64, 20}, {8, 24}, {44, 22}};
    for (int i = 0; i < 8; ++i) {
        const bool bright = (((frame / 3) + i) % 4) == 0;
        const uint32_t col = bright ? 0xFEF9C3u : 0x93C5FDu;
        const uint8_t a = bright ? 245u : 140u;
        Plot(stars[i].first, stars[i].second, col, a);
        if (bright) {
            Plot(stars[i].first - 1, stars[i].second, col, 110u);
            Plot(stars[i].first + 1, stars[i].second, col, 110u);
            Plot(stars[i].first, stars[i].second - 1, col, 110u);
            Plot(stars[i].first, stars[i].second + 1, col, 110u);
        }
    }

    DrawGround(55, 8, 0x3A4F6Eu, 0x27384Fu, 0x161F31u, 0x4A6486u);

    // Glowing A-frame tent
    AddSoftPixelGlow(28, 46, 20, 0xF59E0Bu, 0.24f * tentGlow);
    for (int row = 0; row < 22; ++row) {
        const int lx = 28 - (row * 15) / 21;
        const int rx = 28 + (row * 15) / 21;
        const int py = 33 + row;
        DrawHLine(lx, rx, py, 0x115E59u);
        DrawHLine(lx + 1, 28, py, 0x0F766Eu);
        if (row >= 7) {
            const int innerHW = ((row - 7) * 6) / 14;
            const uint32_t c1 = Mix(0x24324Au, (row > 14) ? 0xF59E0Bu : 0xFDE047u, tent);
            DrawHLine(28 - innerHW, 28 + innerHW, py, c1);
            if (innerHW >= 2) DrawHLine(28 - innerHW + 1, 28 + innerHW - 1, py, Mix(0x2C3C58u, 0xFEF9C3u, tent));
        }
    }
    DrawHLine(21, 35, 55, 0xF59E0Bu, A8(130.0f * tent));
    Plot(28, 32, 0xE2E8F0u);
    DrawVLine(28, 28, 32, 0x94A3B8u);
    FillRectPx(29, 28, 4, 2, 0xF43F5Eu);   // tiny flag
    Plot(32, 29, 0xFB7185u);

    // Camp lantern post
    DrawVLine(48, 39, 54, 0x6B4226u);
    DrawHLine(48, 51, 39, 0x6B4226u);
    FillRectPx(50, 41, 3, 4, Mix(0x4A4030u, 0xFDE047u, tent));
    Plot(51, 42, 0xFFFFFFu);
    AddSoftPixelGlow(51, 43, 7, 0xFDE047u, 0.20f * tent);

    // Astronomer
    {
        const int ax = 58;
        Chibi c;
        c.hat = 0x6366F1u; c.trim = 0xA5B4FCu; c.pom = 0xFDE68Au;
        int lx = 1, ly = 0;
        if (cursorActive_) {
            LookToward(ax, 36 + bob, 1, &lx, &ly);
            if (cursorY_ < 38.0f) ly = 0;
        }
        DrawChibiHead(ax, 36 + bob, c, lx, ly, blink, (hoverAstro || wave) ? 1 : 0, 1);
        DrawHLine(ax - 1, ax + 7, 43 + bob, 0xFACC15u);
        FillRectPx(ax - 1, 44 + bob, 9, 7 - bob, 0x3B3A9Cu);
        DrawVLine(ax + 7, 45 + bob, 50, 0x6366F1u);
        FillRectPx(ax, 51, 3, 4, 0x1E293Bu);
        FillRectPx(ax + 4, 51, 3, 4, 0x1E293Bu);
        FillRectPx(ax - 1, 54, 4, 1, 0x4A2E1Du);
        FillRectPx(ax + 4, 54, 4, 1, 0x4A2E1Du);
        if (wave) {
            const int wob = (frame / 2) & 1;
            DrawVLine(ax + 9, 38, 44, 0x2D2C80u);
            FillRectPx(ax + 8 + wob, 35, 2, 3, 0xFFD9B4u);
        } else {
            DrawHLine(ax + 8, ax + 10, 46, 0x2D2C80u);
            Plot(ax + 11, 46, 0xFFD9B4u);
        }
    }

    // Brass tripod telescope that follows the mouse
    {
        const int px = 73;
        const int py = 44;
        DrawLinePx(px, py + 1, px - 4, 55, 0x5B6B84u);
        DrawLinePx(px, py + 1, px, 55, 0x71829Cu);
        DrawLinePx(px, py + 1, px + 4, 55, 0x5B6B84u);
        const int ex = px + static_cast<int>(std::lround(std::cos(aimAngle_) * 14.0f));
        const int ey = py - static_cast<int>(std::lround(std::sin(aimAngle_) * 14.0f));
        DrawLinePx(px - 2, py + 1, ex, ey + 1, 0xB45309u);
        DrawLinePx(px - 2, py, ex, ey, 0xF59E0Bu);
        FillRectPx(px - 1, py - 1, 3, 3, 0x78350Fu);
        Plot(ex, ey, 0xBAE6FDu);
        Plot(ex + 1, ey - 1, 0xE0F2FEu, 200u);
    }

    ApplyOutline(55);

    // Fireflies
    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const float pulse = 0.45f + 0.55f * std::sin(animTime_ * 5.0f + pt.x);
        const uint8_t a = A8(pulse * 245.0f + 50.0f);
        Plot(static_cast<int>(pt.x), static_cast<int>(pt.y), (pt.kind == 0u) ? 0xBEF264u : 0xFDE047u, a);
        Plot(static_cast<int>(pt.x) + 1, static_cast<int>(pt.y), 0xBEF264u, static_cast<uint8_t>(a / 4));
    }
}

// =============================================================================
// Scene 6: Midnight Cozy Yatai Ramen Stall (Chef, Steaming Broth, Lantern & Cat)
// =============================================================================
void DesktopDiorama::DrawRamenStallScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 9.0f);
    const float warmGlow = 0.88f + 0.12f * std::sin(animTime_ * 5.2f) + 0.24f * audioPulseSmooth_ +
                           0.35f * std::min(1.0f, react_[kR0]);
    const int bob = (audioPulseSmooth_ > 0.25f) ? 1 : 0;
    const bool blink = ((frame % 38) == 0);
    const bool hoverChef = CursorIn(24, 26, 52, 46);
    const bool hoverCust = CursorIn(54, 34, 71, 56);
    const bool hoverCat = CursorIn(73, 42, 88, 57);
    const bool chefCheer = react_[kR1] > 0.0f;
    const bool custCheer = react_[kR2] > 0.0f;
    const bool catJump = react_[kR3] > 0.0f;

    glowCenterNormX_ = 0.44f;
    glowCenterNormY_ = 0.62f;
    glowStrength_ = std::clamp(0.76f * warmGlow, 0.45f, 1.15f);

    // 1. Cozy street alley stone ledge with warm lantern reflection
    DrawGround(55, 8, 0x4E5B72u, 0x323C4Fu, 0x1A2130u, 0x5E6B84u);
    DrawHLine(16, 66, 55, 0xF5B341u, A8(135.0f * warmGlow));
    DrawHLine(22, 60, 57, 0xFDE047u, A8(85.0f * warmGlow));

    // 2. Warm glowing interior backdrop of the wooden Yatai ramen stall
    AddSoftPixelGlow(42, 37, 28, 0xF59E0Bu, 0.24f * warmGlow);
    FillRectPx(21, 24, 44, 20, 0x3D2316u);
    FillRectPx(23, 26, 40, 17, 0x7C431Du);
    FillRectPx(25, 28, 36, 14, 0xB46525u);

    // 3. Cozy Chef NPC inside the stall (white hachimaki headband + ladle)
    {
        const int cx = 39;
        const int cy = 32 + bob;
        Chibi chef;
        chef.hat = 0xF8FAFCu; chef.trim = 0xDC2626u; chef.pom = 0; chef.hair = 0x262626u;
        int lx = 0, ly = 0;
        LookToward(cx, cy, 1, &lx, &ly);
        DrawChibiHead(cx, cy, chef, lx, ly, blink, (hoverChef || chefCheer) ? 1 : 0, 0);
        // White chef apron
        FillRectPx(cx - 1, cy + 7, 9, 5 - bob, 0xF1F5F9u);
        DrawHLine(cx - 1, cx + 7, cy + 7, 0x334155u);
        if (chefCheer) {
            DrawLinePx(cx - 2, cy + 8, cx - 6, cy + 3, 0x94A3B8u);  // Raised ladle
            Plot(cx - 7, cy + 2, 0xCBD5E1u);
        } else {
            DrawLinePx(cx - 1, cy + 9, cx - 5, cy + 9, 0x94A3B8u);
        }
    }

    // 4. Steaming Iron Ramen Broth Pot on left side of counter
    FillRectPx(25, 39, 11, 5, 0x334155u);
    DrawHLine(25, 35, 39, 0x64748Bu);
    DrawHLine(27, 33, 40, 0xFDE047u);  // Golden simmering broth surface

    // 5. Wooden Yatai Counter, Vertical Slats & Cart Wheel
    FillRectPx(19, 43, 48, 3, 0xA86428u);
    DrawHLine(19, 66, 43, 0xD48B3Eu);
    FillRectPx(21, 46, 44, 9, 0x6B3B1Cu);
    for (int sx = 24; sx < 64; sx += 4) {
        DrawVLine(sx, 46, 54, 0x4A2611u);
    }
    // Side support posts
    FillRectPx(20, 23, 2, 32, 0x5C3218u);
    FillRectPx(64, 23, 2, 32, 0x5C3218u);
    // Wooden spoked cart wheel on left
    FillCirclePx(22, 51, 4, 0x4A2611u);
    FillCirclePx(22, 51, 2, 0x7C4A22u);
    Plot(22, 51, 0xD48B3Eu);

    // 6. Steaming Ceramic Ramen Bowl on Counter
    FillRectPx(50, 41, 7, 3, 0xDC2626u);
    DrawHLine(50, 56, 41, 0xFEF08Au);  // Noodle & broth rim
    Plot(52, 41, 0xF472B6u);           // Narutomaki pink swirl!
    Plot(54, 41, 0x22C55Eu);           // Scallions!

    // 7. Sloped Wooden Awning Roof + 4 Fluttering Crimson Noren Curtains
    for (int row = 0; row < 6; ++row) {
        DrawHLine(16 + row, 70 - row, 22 - row, (row & 1) ? 0x334155u : 0x475569u);
    }
    DrawHLine(16, 70, 23, 0x78350Fu);
    const int norenSway = static_cast<int>(std::lround(windSmooth_ * 1.5f + std::sin(animTime_ * 3.5f) * 0.6f));
    for (int i = 0; i < 4; ++i) {
        const int nx = 23 + i * 10;
        FillRectPx(nx, 24, 8, 6, 0xB91C1Cu);
        DrawHLine(nx + norenSway, nx + 7 + norenSway, 30, 0x991B1Bu);
        Plot(nx + 3, 26, 0xFEF3C7u);
        DrawHLine(nx + 2, nx + 5, 27, 0xFEF3C7u);
        Plot(nx + 4, 28, 0xFEF3C7u);
    }

    // 8. Hanging Glowing Red Chochin Paper Lantern on left eave
    {
        const float sw = std::sin(animTime_ * 3.4f) * (0.7f + 2.0f * std::min(1.0f, react_[kR0])) + windSmooth_ * 0.9f;
        const int lx = 14 + static_cast<int>(std::lround(sw));
        DrawVLine(14, 23, 25, 0x3A1C0Cu);
        FillRectPx(lx - 2, 25, 5, 1, 0x1E293Bu);
        FillRectPx(lx - 3, 26, 7, 7, 0xDC2626u);
        FillRectPx(lx - 2, 27, 5, 5, 0xFB7185u);
        FillRectPx(lx - 1, 28, 3, 3, 0xFEF08Au);
        DrawHLine(lx - 3, lx + 3, 29, 0x991B1Bu);
        FillRectPx(lx - 2, 33, 5, 1, 0x1E293Bu);
        Plot(lx, 34, 0xFACC15u);
        AddSoftPixelGlow(lx, 29, 11, 0xF97316u, 0.28f * warmGlow);
    }

    // 9. Cozy Customer NPC on wooden stool enjoying ramen
    {
        const int sx = 64;
        const int sy = 38 + ((bob && (frame & 1)) ? 1 : 0);
        // Stool
        FillRectPx(sx - 1, 50, 7, 2, 0x8B5A2Bu);
        DrawVLine(sx, 52, 55, 0x5C3A21u);
        DrawVLine(sx + 4, 52, 55, 0x5C3A21u);

        Chibi cust;
        cust.hat = 0x3B82F6u; cust.trim = 0x93C5FDu; cust.pom = 0; cust.hair = 0x3B2314u;
        int lx = -1, ly = 0;
        LookToward(sx - 1, sy, -1, &lx, &ly);
        DrawChibiHead(sx - 1, sy, cust, lx, ly, blink, (hoverCust || custCheer) ? 1 : 0, -1);
        FillRectPx(sx - 2, sy + 7, 8, 6, 0x475569u);
        DrawHLine(sx - 2, sx + 5, sy + 7, 0xF59E0Bu);
        // Chopsticks lifting noodles!
        const int lift = custCheer ? 2 : ((frame / 5) & 1);
        DrawLinePx(sx - 3, sy + 8 - lift, sx - 6, sy + 5 - lift, 0xE2E8F0u);
        Plot(sx - 6, sy + 6 - lift, 0xFEF08Au);
    }

    // 10. Curious Alley Cat waiting for a bite
    {
        const int cx = 77;
        const int hop = catJump ? ((frame % 4 < 2) ? 3 : 1) : 0;
        const int cy = 48 - hop;
        FillRectPx(cx, cy + 1, 6, 6, 0x1E293Bu);
        FillRectPx(cx + 1, cy + 3, 3, 4, 0xF8FAFCu);
        FillRectPx(cx - 1, cy - 4, 7, 5, 0x1E293Bu);
        Plot(cx - 1, cy - 5, 0x1E293Bu); Plot(cx + 5, cy - 5, 0x1E293Bu);
        Plot(cx, cy - 4, 0xF9A8B8u); Plot(cx + 4, cy - 4, 0xF9A8B8u);
        if (hoverCat || catJump) {
            Plot(cx + 1, cy - 2, 0xFDE047u);
            Plot(cx + 3, cy - 2, 0xFDE047u);
        } else {
            Plot(cx + 1, cy - 2, 0x86EFACu);
            Plot(cx + 3, cy - 2, 0x86EFACu);
        }
        const int wag = ((frame / 4) % 3) - 1;
        DrawVLine(cx + 6, cy + 2, cy + 6, 0x1E293Bu);
        Plot(cx + 6 + wag, cy + 1, 0xF8FAFCu);
    }

    ApplyOutline(55);

    // 11. Rising Warm Broth & Ramen Steam Wisps
    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const float u = pt.age / pt.maxLife;
        const uint8_t a = A8((1.0f - u) * 185.0f + 20.0f);
        const int sx = static_cast<int>(pt.x + std::sin(animTime_ * 4.0f + pt.y * 0.4f) * 1.1f);
        Plot(sx, static_cast<int>(pt.y), 0xF8FAFCu, a);
        if (pt.kind == 0u && u > 0.35f) {
            Plot(sx + 1, static_cast<int>(pt.y), 0xE2E8F0u, static_cast<uint8_t>(a / 2u));
        }
    }
}

// =============================================================================
// Scene 7: Cozy Coffee Window (Lo-Fi café sill, steaming mug, ginger cat, plant, candle)
// =============================================================================
void DesktopDiorama::DrawCoffeeWindowScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 8.0f);
    const float candle = lightLevel_;
    const float warmGlow = 0.78f + 0.14f * std::sin(animTime_ * 9.5f) + 0.24f * audioPulseSmooth_ +
                           0.30f * std::min(1.0f, react_[kR0]);
    const bool hoverCat = CursorIn(58, 34, 82, 53);
    const bool hoverMug = CursorIn(39, 39, 53, 52);
    const bool catPurr = react_[kR1] > 0.0f;
    const int plantShake = (react_[kR2] > 0.0f) ? ((frame & 1) ? 1 : -1) : 0;

    glowCenterNormX_ = 0.48f;
    glowCenterNormY_ = 0.62f;
    glowStrength_ = std::clamp((0.46f + 0.36f * candle) * warmGlow, 0.28f, 1.05f);

    // 1. Twilight window sky backdrop inside the walnut frame (x=15..80, y=10..51)
    for (int y = 11; y <= 50; ++y) {
        const float t = static_cast<float>(y - 11) / 39.0f;
        const uint32_t skyCol = Mix(0x1E294Bu, 0x4A2E52u, t);
        DrawHLine(16, 79, y, skyCol, 228u);
    }
    // Distant cozy city skyline silhouette & glowing tiny apartment lights outside
    for (int i = 0; i < 6; ++i) {
        static constexpr int kBx[6] = {18, 28, 38, 50, 61, 70};
        static constexpr int kBw[6] = {8, 9, 10, 9, 8, 8};
        static constexpr int kBh[6] = {15, 22, 17, 25, 19, 14};
        FillRectPx(kBx[i], 51 - kBh[i], kBw[i], kBh[i], 0x171D33u);
        for (int wy = 51 - kBh[i] + 3; wy < 48; wy += 4) {
            for (int wx = kBx[i] + 2; wx < kBx[i] + kBw[i] - 2; wx += 3) {
                if ((Hash2(wx, wy) & 3u) != 0u) {
                    Plot(wx, wy, ((wx + wy) & 1) ? 0xFDE68Au : 0xFDBA74u, 200u);
                }
            }
        }
    }
    // Crescent moon & twinkling twilight stars
    FillCirclePx(68, 18, 3, 0xFEF3C7u);
    FillCirclePx(70, 17, 2, 0x222A4Cu);
    for (const auto& st : std::array<std::pair<int, int>, 5>{{{24, 16}, {35, 20}, {47, 15}, {57, 21}, {22, 26}}}) {
        const bool tw = (((frame / 3) + st.first) % 3) != 0;
        Plot(st.first, st.second, 0xF8FAFCu, tw ? 235u : 120u);
    }

    // 2. Walnut Wooden Window Frame & Mullions
    FillRectPx(13, 8, 70, 4, 0x451A03u);   // Top lintel
    DrawHLine(13, 82, 8, 0x78350Fu);
    FillRectPx(13, 12, 4, 40, 0x5C280Cu);  // Left jamb
    FillRectPx(79, 12, 4, 40, 0x5C280Cu);  // Right jamb
    DrawVLine(14, 12, 51, 0x78350Fu);
    DrawVLine(80, 12, 51, 0x78350Fu);
    // Center cross mullions
    FillRectPx(47, 12, 2, 39, 0x4E2109u);
    FillRectPx(17, 30, 62, 2, 0x4E2109u);

    // 3. Soft Draping Cream Curtains on both outer corners
    for (int y = 12; y <= 49; ++y) {
        const int w = 5 - (y - 12) / 14;
        DrawHLine(17, 17 + w, y, (y & 2) ? 0xD6C7B2u : 0xC4B299u, 220u);
        DrawHLine(78 - w, 78, y, (y & 2) ? 0xD6C7B2u : 0xC4B299u, 220u);
    }

    // 4. Warm String Fairy Lights across the top window bar (music reactive!)
    static constexpr uint32_t kFairy[4] = {0xFEF08Au, 0xFDBA74u, 0xFDE68Au, 0xF9A8D4u};
    for (int i = 0; i < 9; ++i) {
        const int fx = 20 + i * 7;
        const int fy = 13 + ((i & 1) ? 2 : 1);
        const bool bright = (((frame / 4) + i) % 3 != 0) || audioPulseSmooth_ > 0.24f;
        Plot(fx, fy, bright ? kFairy[i & 3] : Shade(kFairy[i & 3], 0.55f));
        if (bright) AddSoftPixelGlow(fx, fy, 4, kFairy[i & 3], 0.24f);
    }

    // 5. Deep Oak Windowsill & Ground Base
    FillRectPx(10, 51, 76, 4, 0x8B5A2Bu);
    DrawHLine(10, 85, 51, 0xB8804Au);      // Warm top edge highlight
    DrawHLine(10, 85, 54, 0x5C3A21u);
    FillRectPx(12, 55, 72, 8, 0x3B2314u);  // Interior wall below sill
    DrawHLine(12, 83, 55, 0x26150Bu);

    // 6. Potted Terracotta Succulent (left sill, x=20..29)
    {
        FillRectPx(21, 46, 7, 5, 0xC25934u);
        DrawHLine(20, 28, 45, 0xDF754Cu);
        DrawHLine(21, 27, 50, 0x8A371Cu);
        // Lush pixel leaves
        FillRectPx(23 + plantShake, 41, 3, 4, 0x22C55Eu);
        FillRectPx(20 + plantShake, 42, 3, 3, 0x16A34Au);
        FillRectPx(26 + plantShake, 42, 3, 3, 0x4ADE80u);
        Plot(24 + plantShake, 40, 0x86EFACu);
    }

    // 7. Stacked Vintage Books + Flickering Brass Candle (x=31..39)
    {
        FillRectPx(31, 49, 8, 2, 0x7F1D1Du);   // Crimson hardcover
        DrawHLine(32, 38, 49, 0xFEF3C7u);      // Pages edge
        FillRectPx(32, 47, 7, 2, 0x1E3A5Fu);   // Navy book
        // Candle body
        FillRectPx(34, 44, 3, 3, 0xFEF9C3u);
        DrawHLine(33, 37, 46, 0xD97706u);      // Brass saucer
        if (candle > 0.25f) {
            const int flSway = (frame & 1) ? 0 : 1;
            Plot(35, 43, 0xF97316u);
            Plot(35 + flSway - 1, 42, 0xFDE047u);
            Plot(35, 41, 0xFEF9C3u);
            AddSoftPixelGlow(35, 42, 13, 0xF59E0Bu, 0.30f * candle * warmGlow);
        }
    }

    // 8. Steaming Ceramic Coffee Mug (center sill, x=41..50)
    {
        FillRectPx(42, 43, 8, 8, 0xF8FAFCu);
        DrawVLine(49, 44, 50, 0xCBD5E1u);      // Soft right shade
        DrawHLine(42, 49, 43, 0x78350Fu);      // Rich espresso rim
        Plot(45, 43, 0xFDE68Au);               // Latte crema dot
        // Ceramic handle
        DrawVLine(50, 45, 48, 0xE2E8F0u);
        Plot(51, 45, 0xE2E8F0u);
        Plot(51, 48, 0xE2E8F0u);
        DrawVLine(52, 46, 47, 0xCBD5E1u);
        // Cute tiny coffee-heart emblem on mug
        Plot(45, 47, 0xF472B6u);
        Plot(46, 47, 0xF472B6u);
        if (hoverMug || react_[kR0] > 0.0f) {
            AddSoftPixelGlow(46, 46, 9, 0xFDE68Au, 0.22f);
        }
    }

    // 9. Cozy Ginger Window Cat perched on right sill (x=61..77)
    {
        const int hop = catPurr ? (((frame % 4) < 2) ? 2 : 0) : 0;
        const int cy = 44 - hop;
        const uint32_t fur = 0xEA8A3Cu, dark = 0xC2621Du, cream = 0xFEF3C7u;
        // Fluffy sitting loaf body
        FillRectPx(62, cy + 1, 10, 6, fur);
        FillRectPx(64, cy + 3, 5, 4, cream);
        DrawHLine(62, 71, cy + 6, dark);
        // Cat head + ears
        FillRectPx(61, cy - 5, 8, 6, fur);
        Plot(61, cy - 6, fur); Plot(68, cy - 6, fur);
        Plot(62, cy - 5, 0xF9A8B8u); Plot(67, cy - 5, 0xF9A8B8u);
        // Stripes on forehead
        Plot(64, cy - 5, dark); Plot(66, cy - 5, dark);
        // Eyes tracking cursor (or blissful happy arcs when petted!)
        if (catPurr) {
            DrawHLine(62, 63, cy - 3, 0x1E1B2Eu);
            DrawHLine(66, 67, cy - 3, 0x1E1B2Eu);
        } else {
            const int ex = (cursorActive_ && cursorX_ < 65.0f) ? 0 : 1;
            const uint32_t eyeCol = hoverCat ? 0xFEF08Au : 0x86EFACu;
            Plot(62 + ex, cy - 3, eyeCol);
            Plot(66 + ex - 1, cy - 3, eyeCol);
        }
        Plot(64, cy - 1, 0xFB7185u);           // Pink nose
        // Tail gently swaying over the front edge of the oak sill!
        const int tailSway = static_cast<int>(std::lround(std::sin(animTime_ * 3.2f) * 1.8f));
        DrawVLine(72, cy + 4, cy + 9, fur);
        DrawVLine(72 + tailSway, cy + 10, cy + 12, dark);
        Plot(72 + tailSway, cy + 13, cream);
    }

    ApplyOutline(51);

    // 10. Rising Curling Coffee Steam Wisps
    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const float u = pt.age / pt.maxLife;
        const uint8_t a = A8((1.0f - u) * 185.0f + 22.0f);
        const int sx = static_cast<int>(pt.x + std::sin(animTime_ * 3.8f + pt.y * 0.45f) * 1.3f);
        Plot(sx, static_cast<int>(pt.y), 0xFEF9C3u, a);
    }
}

// =============================================================================
// Scene 8: Stormy Sea Lighthouse (sweeping beam, coastal cliff, keeper cottage, waves)
// =============================================================================
void DesktopDiorama::DrawLighthouseScene() noexcept {
    const int frame = static_cast<int>(animTime_ * 8.0f);
    const float flare = std::min(1.0f, react_[kR0] / 0.7f);
    const float beamPower = 0.85f + 0.15f * std::sin(animTime_ * 6.0f) + 0.30f * audioPulseSmooth_ + 0.65f * flare;
    const float cottageLight = lightLevel_;

    glowCenterNormX_ = 0.50f;
    glowCenterNormY_ = 0.24f;
    glowStrength_ = std::clamp(0.75f * beamPower, 0.45f, 1.25f);

    // 1. Sweeping Volumetric Golden Lighthouse Beam (rotates smoothly left <-> right)
    {
        const float sweep = std::sin(animTime_ * 1.05f);  // -1 (left) .. +1 (right)
        const float dirX = (sweep >= 0.0f) ? 1.0f : -1.0f;
        const float span = 0.28f + 0.72f * std::abs(sweep);
        const int maxDist = static_cast<int>(44.0f * span);
        const float tiltY = -0.14f + 0.08f * std::cos(animTime_ * 1.05f);
        for (int step = 2; step <= maxDist; ++step) {
            const float u = static_cast<float>(step) / static_cast<float>(std::max(1, maxDist));
            const int bx = 48 + static_cast<int>(std::lround(dirX * static_cast<float>(step)));
            const float centerY = 15.0f + static_cast<float>(step) * tiltY;
            const int halfH = 1 + static_cast<int>(u * 6.5f);
            for (int dy = -halfH; dy <= halfH; ++dy) {
                const int by = static_cast<int>(std::lround(centerY)) + dy;
                const float v = 1.0f - (std::abs(static_cast<float>(dy)) / static_cast<float>(halfH + 1));
                const float alphaF = (1.0f - u * 0.78f) * v * (95.0f + 55.0f * flare) * std::min(1.2f, beamPower);
                Plot(bx, by, (u < 0.35f) ? 0xFEF9C3u : 0xFDE047u, A8(alphaF));
            }
        }
        AddSoftPixelGlow(48, 15, 16, 0xFEF08Au, 0.36f * std::min(1.25f, beamPower));
    }

    // 2. Coastal Slate Cliff Rock (x=19..73, y=45..57)
    for (int y = 45; y <= 56; ++y) {
        const int spread = (y - 45) * 2;
        const int x0 = std::max(16, 26 - spread);
        const int x1 = std::min(78, 63 + spread);
        const uint32_t rock = (y < 49) ? 0x475569u : ((y < 53) ? 0x334155u : 0x1E293Bu);
        DrawHLine(x0, x1, y, rock);
    }
    DrawHLine(24, 65, 45, 0x64748Bu);
    DrawHLine(26, 62, 46, 0x3F6212u);  // Mossy cliff top grass

    // 3. Cozy Keeper's Cottage tucked beside tower (x=25..40, y=38..46)
    FillRectPx(26, 40, 14, 7, 0xE2E8F0u);
    DrawVLine(26, 40, 46, 0xCBD5E1u);
    for (int row = 0; row < 4; ++row) {
        DrawHLine(24 + row, 41 - row, 39 - row, 0x991B1Bu);
    }
    // Warm cottage window (click toggles light!)
    const uint32_t winCol = (cottageLight > 0.3f) ? 0xFDE047u : 0x334155u;
    FillRectPx(30, 42, 4, 3, winCol);
    if (cottageLight > 0.3f) {
        AddSoftPixelGlow(32, 43, 8, 0xF59E0Bu, 0.25f * cottageLight);
    }
    FillRectPx(36, 43, 2, 4, 0x78350Fu);  // Cottage door

    // 4. Tapered Red & White Striped Lighthouse Tower (x=43..53, y=19..46)
    for (int y = 19; y <= 46; ++y) {
        const float u = static_cast<float>(y - 19) / 27.0f;
        const int halfW = 3 + static_cast<int>(u * 2.6f);
        const bool redStripe = (((y - 19) / 5) & 1) == 0;
        const uint32_t baseCol = redStripe ? 0xDC2626u : 0xF8FAFCu;
        const uint32_t shCol = redStripe ? 0x991B1Bu : 0xCBD5E1u;
        DrawHLine(48 - halfW, 48 + halfW, y, baseCol);
        Plot(48 + halfW, y, shCol);
        Plot(48 + halfW - 1, y, Mix(baseCol, shCol, 0.5f));
    }
    // Tiny warm glowing porthole windows in tower
    FillRectPx(47, 29, 2, 2, 0xFEF08Au);
    FillRectPx(47, 38, 2, 2, 0xFEF08Au);

    // 5. Iron Gallery Balcony + Glass Lantern Room + Crimson Dome
    FillRectPx(43, 18, 11, 2, 0x1E293Bu);   // Balcony deck
    DrawHLine(43, 53, 17, 0x475569u);       // Iron rail
    FillRectPx(45, 13, 7, 5, 0xFEF9C3u);    // Glowing lantern glass
    DrawVLine(45, 13, 17, 0x334155u);       // Left mullion
    DrawVLine(51, 13, 17, 0x334155u);       // Right mullion
    FillRectPx(46, 14, 5, 3, (flare > 0.1f) ? 0xFFFFFFu : 0xFDE047u);
    // Dome roof + spire
    DrawHLine(44, 52, 12, 0xB91C1Cu);
    DrawHLine(45, 51, 11, 0xDC2626u);
    DrawHLine(47, 49, 10, 0xEF4444u);
    DrawVLine(48, 7, 9, 0xCBD5E1u);

    // 6. Gliding Coastal Seagull (wings flap gently; dives on click!)
    {
        const float dive = (react_[kR1] > 0.0f) ? (std::sin(react_[kR1] * 4.0f) * 4.0f) : 0.0f;
        const int gx = 73 + static_cast<int>(std::lround(std::sin(animTime_ * 1.3f) * 6.0f));
        const int gy = 21 + static_cast<int>(std::lround(std::cos(animTime_ * 2.0f) * 2.0f + dive));
        const int flap = ((frame / 3) & 1) ? -1 : 1;
        Plot(gx, gy, 0xF8FAFCu);
        Plot(gx - 1, gy + flap, 0xE2E8F0u);
        Plot(gx - 2, gy + flap * 2, 0xCBD5E1u);
        Plot(gx + 1, gy + flap, 0xE2E8F0u);
        Plot(gx + 2, gy + flap * 2, 0xCBD5E1u);
    }

    ApplyOutline(55);

    // 7. Rolling Animated Ocean Waves & White Seafoam Crests (y=54..63)
    for (int y = 54; y <= 63; ++y) {
        const uint32_t deepCol = (y < 57) ? 0x1D4ED8u : ((y < 60) ? 0x1E3A8Au : 0x172554u);
        for (int x = 3; x < static_cast<int>(kCanvasW) - 3; ++x) {
            const float wave = std::sin(static_cast<float>(x) * 0.24f - animTime_ * 3.2f + static_cast<float>(y) * 0.7f);
            if (y == 54 && wave < 0.15f) continue;
            const bool isFoam = (y <= 56 && wave > 0.62f) || ((x >= 16 && x <= 78) && y == 55 && wave > 0.30f);
            const uint32_t col = isFoam ? 0xE0F2FEu : ((wave > 0.25f) ? Mix(deepCol, 0x38BDF8u, 0.35f) : deepCol);
            Plot(x, y, col, 245u);
        }
    }

    // 8. Sea Spray Mist Particles
    for (const auto& pt : particles_) {
        if (!pt.active) continue;
        const float u = pt.age / pt.maxLife;
        Plot(static_cast<int>(pt.x), static_cast<int>(pt.y), 0xE0F2FEu, A8((1.0f - u) * 200.0f));
    }
}

void DesktopDiorama::Render(
    ID2D1DeviceContext* ctx,
    uint32_t deviceGeneration,
    const D2D1_RECT_F& dstRect,
    float masterOpacity,
    const D2D1_COLOR_F& dayNightTint) noexcept {
    if (!ctx || lastEffectiveScene_ == DioramaScene::Off) {
        return;
    }
    if (!EnsureGpuResources(ctx, deviceGeneration)) {
        return;
    }

    if (bitmapDirty_) {
        const D2D1_RECT_U fullRect = D2D1::RectU(0u, 0u, kCanvasW, kCanvasH);
        canvasBitmap_->CopyFromMemory(&fullRect, pixels_.data(), kCanvasW * sizeof(uint32_t));
        bitmapDirty_ = false;
    }

    const float dstW = dstRect.right - dstRect.left;
    const float dstH = dstRect.bottom - dstRect.top;
    const float opa = std::clamp(masterOpacity, 0.30f, 1.0f);
    (void)dayNightTint;

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    if (warmHaloBrush_ && glowStrength_ > 0.05f) {
        const float gx = dstRect.left + dstW * glowCenterNormX_;
        const float gy = dstRect.top + dstH * glowCenterNormY_;
        warmHaloBrush_->SetCenter(D2D1::Point2F(gx, gy));
        warmHaloBrush_->SetRadiusX(dstW * 0.42f);
        warmHaloBrush_->SetRadiusY(dstH * 0.44f);
        warmHaloBrush_->SetOpacity(std::clamp(glowStrength_ * 0.55f * opa, 0.0f, 0.65f));
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), dstW * 0.42f, dstH * 0.44f), warmHaloBrush_.Get());
    }

    const D2D1_RECT_F srcRect = D2D1::RectF(0.0f, 0.0f, static_cast<float>(kCanvasW), static_cast<float>(kCanvasH));
    ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    ctx->DrawBitmap(
        canvasBitmap_.Get(),
        dstRect,
        opa,
        D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
        srcRect);
    ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}

}  // namespace rime
