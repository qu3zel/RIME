#include "weather_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rime {

namespace {
constexpr float kTwoPi = 6.283185307f;

inline float FastSinFx(float x) noexcept {
    constexpr float kInvTwoPi = 0.159154943f;
    constexpr float kB = 1.273239545f;
    constexpr float kC = -0.405284735f;
    x -= std::floor(x * kInvTwoPi + 0.5f) * kTwoPi;
    const float y = kB * x + kC * x * std::abs(x);
    return 0.225f * (y * std::abs(y) - y) + y;
}

inline float SmoothStepFx(float e0, float e1, float x) noexcept {
    const float span = e1 - e0;
    if (std::abs(span) < 1e-6f) {
        return (x >= e1) ? 1.0f : 0.0f;
    }
    const float t = std::clamp((x - e0) / span, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline D2D1_COLOR_F RgbToD2D(uint32_t rgb, float alpha = 1.0f) noexcept {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(rgb & 0xFFu) / 255.0f,
        alpha);
}
}  // namespace

// =============================================================================
// Theme Palette & Day-Night Automatic Color Temperature
// =============================================================================
void WeatherEngine::UpdateDayNightTint(float dt) noexcept {
    if (!settings_.dayNightTint) {
        dayNightTint_ = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);
        dayNightPollAccum_ = 999.0f;
        return;
    }

    dayNightPollAccum_ += dt;
    if (dayNightPollAccum_ < 60.0f) {
        return;
    }
    dayNightPollAccum_ = 0.0f;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    const float hour = static_cast<float>(st.wHour) + static_cast<float>(st.wMinute) / 60.0f;

    // Smooth circadian atmospheric tint:
    // Daylight (07:00..16:30): pure crisp white (1.00, 1.00, 1.00)
    // Golden sunset (16:30..19:30): warm amber-peach (1.00, 0.90, 0.78)
    // Night (19:30..05:30): cinematic moonlight cool-blue (0.80, 0.90, 1.00)
    // Dawn (05:30..07:00): soft rose-gold morning transition
    float r = 1.0f, g = 1.0f, b = 1.0f;
    if (hour >= 7.0f && hour < 16.5f) {
        r = 1.00f; g = 1.00f; b = 1.00f;
    } else if (hour >= 16.5f && hour < 19.5f) {
        const float t = SmoothStepFx(16.5f, 18.2f, hour) * (1.0f - 0.5f * SmoothStepFx(18.5f, 19.5f, hour));
        r = 1.00f;
        g = 1.00f - 0.10f * t;
        b = 1.00f - 0.22f * t;
    } else if (hour >= 5.5f && hour < 7.0f) {
        const float t = SmoothStepFx(5.5f, 7.0f, hour);
        r = 0.84f + 0.16f * t;
        g = 0.90f + 0.10f * t;
        b = 0.98f + 0.02f * t;
    } else {
        r = 0.80f; g = 0.90f; b = 1.00f;
    }
    dayNightTint_ = D2D1::ColorF(r, g, b, 1.0f);
}

D2D1_COLOR_F WeatherEngine::ComputeThemeAccentColor(float alpha) const noexcept {
    D2D1_COLOR_F c{};
    if (themeAccentSmoothedInit_) {
        c = D2D1::ColorF(smoothedAccentR_, smoothedAccentG_, smoothedAccentB_, alpha);
    } else {
        const uint32_t rgb = ResolveThemeAccentRgb(settings_.themePalette, windowsAccentRgb_, wallpaperAccentRgb_);
        c = RgbToD2D(rgb, alpha);
    }
    if (settings_.dayNightTint) {
        c.r = std::clamp(c.r * dayNightTint_.r, 0.0f, 1.0f);
        c.g = std::clamp(c.g * dayNightTint_.g, 0.0f, 1.0f);
        c.b = std::clamp(c.b * dayNightTint_.b, 0.0f, 1.0f);
    }
    return c;
}

bool WeatherEngine::IsPointOccludedByForeground(int slotOrderIdx, float worldX, float worldY) const noexcept {
    const int ix = static_cast<int>(std::floor(worldX));
    const int iy = static_cast<int>(std::floor(worldY));
    for (int j = 0; j < slotOrderIdx; ++j) {
        const SurfaceSnowState& fg = surfaceSlots_[activeSlotIndices_[static_cast<size_t>(j)]];
        if (fg.isDesktopFloor) {
            continue;
        }
        if (ix >= fg.bounds.left && ix < fg.bounds.right &&
            iy >= fg.bounds.top && iy < fg.bounds.bottom) {
            return true;
        }
    }
    return false;
}

// =============================================================================
// Phase 2A: Starfall / Meteor Shower
// =============================================================================
void WeatherEngine::UpdateStarfall(float dt, const VirtualScreenBounds& screenBounds, float frameKickHit) noexcept {
    if (settings_.kind != WeatherKind::Starfall) {
        for (auto& m : meteors_) {
            m.active = false;
        }
        return;
    }

    float domL = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.left) : static_cast<float>(screenBounds.left);
    float domT = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.top) : static_cast<float>(screenBounds.top);
    float domW = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.right - monitorClipRect_.left)
                                 : static_cast<float>(screenBounds.width);
    float domH = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.bottom - monitorClipRect_.top)
                                 : static_cast<float>(screenBounds.height);
    if (!pomodoroState_.zenFullscreen && settings_.targetMode == TargetMode::SingleWindow && settings_.targetWindow != nullptr) {
        if (const SurfaceSnowState* tgt = FindSurfaceSlotConst(settings_.targetWindow)) {
            domL = static_cast<float>(tgt->bounds.left);
            domT = static_cast<float>(tgt->bounds.top);
            domW = static_cast<float>(std::max<LONG>(1, tgt->bounds.right - tgt->bounds.left));
            domH = static_cast<float>(std::max<LONG>(1, tgt->bounds.bottom - tgt->bounds.top));
        } else {
            return;
        }
    }

    auto spawnMeteor = [&]() {
        for (auto& m : meteors_) {
            if (!m.active) {
                m.active = true;
                const float dirSign = (settings_.windDirection >= -0.05f) ? 1.0f : -1.0f;
                m.x = domL + NextRange(domW * 0.06f, domW * 0.94f);
                m.y = domT + NextRange(domH * 0.02f, domH * 0.65f);
                const float spd = NextRange(780.0f, 1380.0f) * std::clamp(settings_.fallSpeed, 0.55f, 1.85f);
                const float ang = NextRange(0.32f, 0.62f);
                m.vx = dirSign * std::cos(ang) * spd;
                m.vy = std::sin(ang) * spd;
                m.age = 0.0f;
                m.maxLife = NextRange(0.42f, 0.82f);
                m.tailSec = NextRange(0.09f, 0.16f);
                m.width = NextRange(1.4f, 2.6f) * std::clamp(settings_.particleSize, 0.7f, 1.5f);
                break;
            }
        }
    };

    meteorCooldown_ -= dt;
    if (meteorCooldown_ <= 0.0f || (settings_.audioReactive && frameKickHit > 0.58f && NextFloat01() < 0.42f)) {
        spawnMeteor();
        const float rateScale = 1.35f - 0.50f * std::clamp(static_cast<float>(settings_.particleCount) / 1000.0f, 0.0f, 1.0f);
        meteorCooldown_ = NextRange(0.65f, 2.15f) * rateScale;
    }

    for (auto& m : meteors_) {
        if (!m.active) {
            continue;
        }
        m.age += dt;
        m.x += m.vx * dt;
        m.y += m.vy * dt;
        if (m.age >= m.maxLife) {
            m.active = false;
        }
    }
}

void WeatherEngine::RenderStarfallMeteors(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !fxBrush_ || settings_.kind != WeatherKind::Starfall) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const D2D1_COLOR_F accent = ComputeThemeAccentColor(1.0f);
    const float masterOpa = std::clamp(settings_.particleOpacity * weatherTransitionAlpha_, 0.0f, 1.0f);
    if (masterOpa <= 0.01f) {
        return;
    }

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    for (const auto& m : meteors_) {
        if (!m.active) {
            continue;
        }
        const float t = m.age / std::max(0.01f, m.maxLife);
        const float fade = SmoothStepFx(0.0f, 0.14f, t) * SmoothStepFx(1.0f, 0.35f, t);
        if (fade <= 0.01f) {
            continue;
        }

        const float hx = m.x - originX;
        const float hy = m.y - originY;
        const float tx = hx - m.vx * m.tailSec;
        const float ty = hy - m.vy * m.tailSec;
        const float midX = hx - m.vx * (m.tailSec * 0.42f);
        const float midY = hy - m.vy * (m.tailSec * 0.42f);

        // Outer themed corona trail
        fxBrush_->SetColor(D2D1::ColorF(accent.r, accent.g, accent.b, fade * masterOpa * 0.32f));
        ctx->DrawLine(D2D1::Point2F(tx, ty), D2D1::Point2F(hx, hy), fxBrush_.Get(), m.width * 2.4f);

        // Crisp mid-body streak
        fxBrush_->SetColor(D2D1::ColorF(0.75f + 0.25f * accent.r, 0.85f + 0.15f * accent.g, 1.0f, fade * masterOpa * 0.68f));
        ctx->DrawLine(D2D1::Point2F(midX, midY), D2D1::Point2F(hx, hy), fxBrush_.Get(), m.width * 1.15f);

        // White-hot meteor head
        fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, fade * masterOpa * 0.96f));
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), m.width * 1.25f, m.width * 1.25f), fxBrush_.Get());
    }
}

// =============================================================================
// Phase 2B: Aurora Borealis (3-Curtain Ultra-Light Direct2D Ribbon Engine)
// =============================================================================
void WeatherEngine::RenderAurora(
    ID2D1Factory1* factory,
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!factory || !ctx || settings_.kind != WeatherKind::Aurora) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    float areaL = hasMonitorClip_ ? (static_cast<float>(monitorClipRect_.left) - originX) : 0.0f;
    float areaT = hasMonitorClip_ ? (static_cast<float>(monitorClipRect_.top) - originY) : 0.0f;
    float areaW = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.right - monitorClipRect_.left)
                                  : static_cast<float>(screenBounds.width);
    float areaH = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.bottom - monitorClipRect_.top)
                                  : static_cast<float>(screenBounds.height);
    if (!pomodoroState_.zenFullscreen && settings_.targetMode == TargetMode::SingleWindow && settings_.targetWindow != nullptr) {
        if (const SurfaceSnowState* tgt = FindSurfaceSlotConst(settings_.targetWindow)) {
            areaL = static_cast<float>(tgt->bounds.left) - originX;
            areaT = static_cast<float>(tgt->bounds.top) - originY;
            areaW = static_cast<float>(std::max<LONG>(1, tgt->bounds.right - tgt->bounds.left));
            areaH = static_cast<float>(std::max<LONG>(1, tgt->bounds.bottom - tgt->bounds.top));
        } else {
            return;
        }
    }

    const float audioLift = settings_.audioReactive
                                ? std::clamp((audioFrame_.subBass * 0.45f + audioPulseBloom_ * 0.35f) * settings_.audioSensitivity, 0.0f, 0.65f)
                                : 0.0f;
    const float effWind = paramsSmoothedInit_ ? smoothedWindDir_ : settings_.windDirection;
    const float effOpa = (paramsSmoothedInit_ ? smoothedParticleOpacity_ : settings_.particleOpacity) * weatherTransitionAlpha_;
    const float effSize = paramsSmoothedInit_ ? smoothedParticleSize_ : settings_.particleSize;
    const float driftPhase = auroraPhase_ + effWind * 1.4f;
    const float waveAmp = (22.0f + 42.0f * settings_.gustiness) * (1.0f + audioLift * 0.65f);
    const float masterAlpha = std::clamp(effOpa * (0.30f + 0.16f * audioLift), 0.04f, 0.52f);

    // Choose 3 luminous curtain colors (Default: classic arctic emerald -> cyan -> violet; or ThemePalette!)
    D2D1_COLOR_F curtainCols[3]{};
    if (settings_.themePalette == ThemePalette::Default) {
        curtainCols[0] = D2D1::ColorF(0.16f, 0.88f, 0.62f, 1.0f);  // Emerald green
        curtainCols[1] = D2D1::ColorF(0.22f, 0.78f, 0.98f, 1.0f);  // Arctic cyan
        curtainCols[2] = D2D1::ColorF(0.56f, 0.44f, 0.98f, 1.0f);  // High-altitude violet
    } else {
        const D2D1_COLOR_F theme = ComputeThemeAccentColor(1.0f);
        curtainCols[0] = theme;
        curtainCols[1] = D2D1::ColorF(std::min(1.0f, theme.r * 0.72f + 0.28f), std::min(1.0f, theme.g * 0.88f + 0.12f), std::min(1.0f, theme.b * 0.78f + 0.22f), 1.0f);
        curtainCols[2] = D2D1::ColorF(std::min(1.0f, theme.b * 0.65f + 0.25f), std::min(1.0f, theme.r * 0.55f + 0.20f), std::min(1.0f, theme.g * 0.75f + 0.25f), 1.0f);
    }

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    constexpr int kSegs = 28;
    const float baseMaxDepth = std::clamp(areaH * 0.36f * (0.78f + 0.22f * effSize), 150.0f, 440.0f);

    for (int layer = 0; layer < 3; ++layer) {
        const float fL = static_cast<float>(layer);
        const float layerDepth = baseMaxDepth * (0.96f - fL * 0.16f);
        const float topDrop = areaT - 6.0f;

        ComPtr<ID2D1PathGeometry> geo;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory->CreatePathGeometry(geo.ReleaseAndGetAddressOf())) ||
            FAILED(geo->Open(sink.ReleaseAndGetAddressOf()))) {
            continue;
        }

        sink->BeginFigure(D2D1::Point2F(areaL - 4.0f, topDrop), D2D1_FIGURE_BEGIN_FILLED);
        for (int s = 0; s <= kSegs; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(kSegs);
            const float x = areaL - 4.0f + u * (areaW + 8.0f);
            const float w1 = FastSinFx(u * 5.2f + driftPhase * (0.85f + 0.22f * fL) + fL * 1.9f);
            const float w2 = FastSinFx(u * 10.6f - driftPhase * 1.25f + fL * 3.1f) * 0.42f;
            const float arch = 0.62f + 0.38f * FastSinFx(u * 3.14159265f);
            const float y = areaT + layerDepth * arch + (w1 + w2) * waveAmp;
            sink->AddLine(D2D1::Point2F(x, y));
        }
        sink->AddLine(D2D1::Point2F(areaL + areaW + 4.0f, topDrop));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();

        const D2D1_COLOR_F& c = curtainCols[layer];
        const float peakA = masterAlpha * (layer == 0 ? 1.0f : (layer == 1 ? 0.78f : 0.56f));
        const auto uLayer = static_cast<size_t>(layer);
        const bool needGradRebuild = !auroraGradBrushes_[uLayer] ||
                                     auroraGradGen_ != cachedDeviceGeneration_ ||
                                     std::abs(auroraGradCols_[uLayer].r - c.r) > 0.015f ||
                                     std::abs(auroraGradCols_[uLayer].g - c.g) > 0.015f ||
                                     std::abs(auroraGradCols_[uLayer].b - c.b) > 0.015f;
        if (needGradRebuild) {
            const D2D1_GRADIENT_STOP stops[4] = {
                {0.00f, D2D1::ColorF(c.r, c.g, c.b, 0.32f)},
                {0.42f, D2D1::ColorF(c.r, c.g, c.b, 1.00f)},
                {0.76f, D2D1::ColorF(c.r, c.g, c.b, 0.45f)},
                {1.00f, D2D1::ColorF(c.r, c.g, c.b, 0.00f)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(ctx->CreateGradientStopCollection(stops, 4, sc.ReleaseAndGetAddressOf())) &&
                SUCCEEDED(ctx->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(areaL, areaT), D2D1::Point2F(areaL, areaT + layerDepth + waveAmp)),
                    sc.Get(),
                    auroraGradBrushes_[uLayer].ReleaseAndGetAddressOf()))) {
                auroraGradCols_[uLayer] = c;
                auroraGradGen_ = cachedDeviceGeneration_;
            }
        }
        if (auroraGradBrushes_[uLayer]) {
            auroraGradBrushes_[uLayer]->SetStartPoint(D2D1::Point2F(areaL, areaT));
            auroraGradBrushes_[uLayer]->SetEndPoint(D2D1::Point2F(areaL, areaT + layerDepth + waveAmp));
            auroraGradBrushes_[uLayer]->SetOpacity(peakA);
            ctx->FillGeometry(geo.Get(), auroraGradBrushes_[uLayer].Get());
        }
    }
}

// =============================================================================
// Phase 2C: Rain Window Glass Droplets (Stick-Slip Surface Tension)
// =============================================================================
void WeatherEngine::UpdateWindowDroplets(float dt) noexcept {
    if (settings_.kind != WeatherKind::Rain || !settings_.windowDroplets ||
        settings_.targetMode == TargetMode::DesktopOnly) {
        for (auto& d : droplets_) {
            d.active = false;
        }
        return;
    }

    // Spawn new droplets gently on exposed left/right window edges
    dropletSpawnAccum_ += dt * (2.5f + 5.0f * (static_cast<float>(settings_.particleCount) / 1000.0f));
    while (dropletSpawnAccum_ >= 1.0f) {
        dropletSpawnAccum_ -= 1.0f;
        if (activeSlotCount_ == 0) {
            break;
        }

        // Pick a random open non-floor window
        const uint32_t startIdx = NextRandomU32() % activeSlotCount_;
        SurfaceSnowState* chosen = nullptr;
        for (uint32_t k = 0; k < activeSlotCount_; ++k) {
            SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[(startIdx + k) % activeSlotCount_]];
            if (slot.isDesktopFloor) continue;
            if (settings_.targetMode == TargetMode::SingleWindow && slot.hwnd != settings_.targetWindow) continue;
            if ((slot.bounds.bottom - slot.bounds.top) < 120) continue;
            chosen = &slot;
            break;
        }
        if (!chosen) {
            break;
        }

        for (auto& d : droplets_) {
            if (!d.active) {
                d.active = true;
                d.hwnd = chosen->hwnd;
                d.side = static_cast<uint8_t>(NextRandomU32() & 1u);
                d.yOff = NextRange(6.0f, 36.0f);
                d.vy = NextRange(12.0f, 28.0f);
                d.radius = NextRange(1.5f, 2.7f) * std::clamp(settings_.particleSize, 0.7f, 1.4f);
                d.stickTimer = NextRange(0.25f, 1.15f);
                d.trailLen = 0.0f;
                d.opacity = NextRange(0.55f, 0.88f);
                break;
            }
        }
    }

    for (auto& d : droplets_) {
        if (!d.active) {
            continue;
        }
        const SurfaceSnowState* slot = FindSurfaceSlotConst(d.hwnd);
        if (!slot) {
            d.active = false;
            continue;
        }
        const float winH = static_cast<float>(slot->bounds.bottom - slot->bounds.top);
        if (d.stickTimer > 0.0f) {
            d.stickTimer -= dt;
            d.vy *= std::exp(-6.0f * dt);
            d.yOff += d.vy * dt * 0.25f;
        } else {
            // Stick-slip slide acceleration along window border
            d.vy = std::min(220.0f * settings_.fallSpeed, d.vy + 140.0f * dt);
            d.yOff += d.vy * dt;
            d.trailLen = std::min(32.0f, d.trailLen + d.vy * dt * 0.45f);
            if (NextFloat01() < 0.85f * dt) {
                d.stickTimer = NextRange(0.12f, 0.50f);
            }
        }
        if (d.yOff >= winH - 4.0f) {
            // Release off bottom corner as a tiny micro-splash droplet!
            const float wx = static_cast<float>(d.side == 0 ? slot->bounds.left + 2 : slot->bounds.right - 2);
            const float wy = static_cast<float>(slot->bounds.bottom);
            SpawnRainSplash(wx, wy, 0.0f, 0.55f);
            d.active = false;
        }
    }
}

void WeatherEngine::RenderWindowDroplets(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !fxBrush_ || settings_.kind != WeatherKind::Rain || !settings_.windowDroplets) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const D2D1_COLOR_F accent = (settings_.themePalette == ThemePalette::Default)
                                    ? D2D1::ColorF(0.76f, 0.91f, 1.00f, 1.0f)
                                    : ComputeThemeAccentColor(1.0f);
    const float masterOpa = std::clamp(settings_.particleOpacity, 0.30f, 1.0f);

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    for (const auto& d : droplets_) {
        if (!d.active) {
            continue;
        }
        int orderIdx = -1;
        const SurfaceSnowState* slot = nullptr;
        for (uint32_t i = 0; i < activeSlotCount_; ++i) {
            const SurfaceSnowState& cand = surfaceSlots_[activeSlotIndices_[i]];
            if (cand.hwnd == d.hwnd) {
                slot = &cand;
                orderIdx = static_cast<int>(i);
                break;
            }
        }
        if (!slot) {
            continue;
        }

        const float wx = static_cast<float>(d.side == 0 ? slot->bounds.left + 2 : slot->bounds.right - 2);
        const float wy = static_cast<float>(slot->bounds.top) + d.yOff;
        if (IsPointOccludedByForeground(orderIdx, wx, wy)) {
            continue;
        }

        const float lx = wx - originX;
        const float ly = wy - originY;
        const float opa = d.opacity * masterOpa;

        if (d.trailLen > 2.0f) {
            fxBrush_->SetColor(D2D1::ColorF(accent.r, accent.g, accent.b, opa * 0.34f));
            ctx->DrawLine(D2D1::Point2F(lx, ly - d.trailLen), D2D1::Point2F(lx, ly), fxBrush_.Get(), d.radius * 0.75f);
        }

        fxBrush_->SetColor(D2D1::ColorF(accent.r, accent.g, accent.b, opa * 0.85f));
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx, ly), d.radius * 0.85f, d.radius * 1.25f), fxBrush_.Get());
        fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, opa * 0.90f));
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx - d.radius * 0.25f, ly - d.radius * 0.35f), d.radius * 0.32f, d.radius * 0.32f), fxBrush_.Get());
    }
}

// =============================================================================
// Phase 3A: Window Edge Icicles + Breaking Crystal Shards
// =============================================================================
void WeatherEngine::SpawnIcicleShard(float x, float y, float vx, float vy, float len, float w) noexcept {
    for (auto& s : icicleShards_) {
        if (!s.active) {
            s.active = true;
            s.x = x;
            s.y = y;
            s.vx = vx;
            s.vy = vy;
            s.length = std::clamp(len, 4.0f, 22.0f);
            s.width = std::clamp(w, 1.5f, 4.5f);
            s.angle = NextRange(-0.25f, 0.25f);
            s.spin = NextRange(-6.5f, 6.5f);
            s.opacity = 0.90f;
            ++activeShardCount_;
            return;
        }
    }
}

void WeatherEngine::DetachWindowIcicles(SurfaceSnowState& state, float inheritVx, float inheritVy, bool detachAll) noexcept {
    for (auto& ic : state.icicles) {
        if (!ic.active || ic.length < 3.0f) {
            ic.active = false;
            ic.length = 0.0f;
            continue;
        }
        if (detachAll || NextFloat01() < 0.65f) {
            const float wx = static_cast<float>(state.bounds.left) + ic.xRel;
            const float wy = static_cast<float>(state.bounds.top);
            SpawnIcicleShard(wx, wy + ic.length * 0.4f, inheritVx * 0.35f + NextRange(-35.0f, 35.0f), std::max(20.0f, inheritVy * 0.25f + 35.0f), ic.length, ic.baseWidth);
            ic.active = false;
            ic.length = 0.0f;
        }
    }
}

void WeatherEngine::UpdateIcicles(float dt, float cursorSpeed) noexcept {
    icicleSnapCooldown_ = std::max(0.0f, icicleSnapCooldown_ - dt);
    const bool allowGrow = settings_.icicles && (settings_.kind == WeatherKind::Snow) && !meltAllActive_;
    const float curX = static_cast<float>(lastCursorPt_.x);
    const float curY = static_cast<float>(lastCursorPt_.y);
    const float curMinX = curX + cursorOffLeft_ - 4.0f;
    const float curMaxX = curX + cursorOffRight_ + 4.0f;
    const float curMinY = curY + cursorOffTop_ - 4.0f;
    const float curMaxY = curY + cursorOffBottom_ + 4.0f;

    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.isDesktopFloor) {
            continue;
        }
        const int winW = slot.bounds.right - slot.bounds.left;
        const bool targetOk = (settings_.targetMode == TargetMode::DesktopWide) ||
                              (settings_.targetMode == TargetMode::SingleWindow && slot.hwnd == settings_.targetWindow);
        const bool canGrowOnWin = allowGrow && targetOk && (winW >= 180) && (slot.idleSec > 3.5f) && (slot.topMaxH > 4.2f);

        if (canGrowOnWin && NextFloat01() < dt * 0.55f * settings_.accumSpeed) {
            for (auto& ic : slot.icicles) {
                if (!ic.active) {
                    const float xRel = NextRange(16.0f, static_cast<float>(winW) - 16.0f);
                    const int wxInt = slot.bounds.left + static_cast<int>(xRel);
                    const int col = std::clamp<int>(static_cast<int>(xRel) / kBinWidthPx, 1, static_cast<int>(slot.numCols) - 2);
                    if (slot.topExposed.Contains(wxInt) && slot.topHeights[static_cast<size_t>(col)] > 4.0f) {
                        ic.active = true;
                        ic.xRel = xRel;
                        ic.length = 1.2f;
                        ic.maxLen = NextRange(9.0f, 22.0f) * std::clamp(settings_.maxPileScale, 0.65f, 1.45f);
                        ic.baseWidth = NextRange(2.8f, 4.8f);
                    }
                    break;
                }
            }
        }

        for (auto& ic : slot.icicles) {
            if (!ic.active) {
                continue;
            }
            const float wx = static_cast<float>(slot.bounds.left) + ic.xRel;
            const float wy = static_cast<float>(slot.bounds.top);

            // Cursor collision breaks ONLY unoccluded visible icicles into falling crystal shards!
            if (cursorInitialized_ && settings_.cursorWind && cursorSpeed > 45.0f &&
                wx >= curMinX && wx <= curMaxX &&
                (wy + ic.length) >= curMinY && wy <= curMaxY &&
                !IsPointOccludedByForeground(static_cast<int>(sIdx), wx, wy + ic.length * 0.5f)) {
                SpawnIcicleShard(
                    wx,
                    wy + ic.length * 0.5f,
                    std::clamp(cursorVx_ * 0.25f + NextRange(-40.0f, 40.0f), -260.0f, 260.0f),
                    std::max(25.0f, cursorVy_ * 0.20f + 45.0f),
                    ic.length,
                    ic.baseWidth);
                if (icicleSnapCooldown_ <= 0.0f) {
                    if (settings_.interactiveSfx && settings_.sfxIcicleSnap) {
                        PushSfx(SfxEvent::IcicleSnap);
                    }
                    icicleSnapCooldown_ = 0.11f;
                }
                ic.active = false;
                ic.length = 0.0f;
                continue;
            }

            if (canGrowOnWin) {
                ic.length = std::min(ic.maxLen, ic.length + (1.4f + 0.8f * settings_.accumSpeed) * dt);
            } else {
                ic.length -= 9.5f * dt;
                if (ic.length <= 0.4f) {
                    ic.active = false;
                    ic.length = 0.0f;
                }
            }
        }
    }

    // Step falling crystal shards
    if (activeShardCount_ > 0) {
        uint32_t rem = 0;
        const float killY = static_cast<float>(lastBounds_.Bottom()) + 32.0f;
        for (auto& s : icicleShards_) {
            if (!s.active) continue;
            s.vy = std::min(720.0f, s.vy + 680.0f * dt);
            s.x += s.vx * dt;
            s.y += s.vy * dt;
            s.angle += s.spin * dt;
            s.opacity = std::max(0.0f, s.opacity - 0.55f * dt);
            if (s.y > killY || s.opacity <= 0.02f) {
                s.active = false;
                continue;
            }
            ++rem;
        }
        activeShardCount_ = rem;
    }
}

void WeatherEngine::RenderIciclesAndShards(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !fxBrush_) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const D2D1_COLOR_F iceCol = (settings_.themePalette == ThemePalette::Default)
                                    ? D2D1::ColorF(0.80f, 0.94f, 1.00f, 1.0f)
                                    : ComputeThemeAccentColor(1.0f);
    const float masterOpa = std::clamp(settings_.particleOpacity, 0.35f, 1.0f);

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // Render attached icicles back-to-front respecting foreground 2D occlusion
    for (int sIdx = static_cast<int>(activeSlotCount_) - 1; sIdx >= 0; --sIdx) {
        const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[static_cast<size_t>(sIdx)]];
        if (slot.isDesktopFloor) continue;

        for (const auto& ic : slot.icicles) {
            if (!ic.active || ic.length < 1.2f) continue;
            const float wx = static_cast<float>(slot.bounds.left) + ic.xRel;
            const float wy = static_cast<float>(slot.bounds.top);
            if (IsPointOccludedByForeground(sIdx, wx, wy + ic.length * 0.5f)) {
                continue;
            }

            const float lx = wx - originX;
            const float ly = wy - originY;
            // Tapered 3-segment crystal icicle (ultra-fast direct DrawLine, zero PathGeometry heap work!)
            const float len = ic.length;
            fxBrush_->SetColor(D2D1::ColorF(iceCol.r, iceCol.g, iceCol.b, 0.78f * masterOpa));
            ctx->DrawLine(D2D1::Point2F(lx, ly), D2D1::Point2F(lx, ly + len * 0.45f), fxBrush_.Get(), ic.baseWidth);
            ctx->DrawLine(D2D1::Point2F(lx, ly + len * 0.40f), D2D1::Point2F(lx, ly + len * 0.78f), fxBrush_.Get(), ic.baseWidth * 0.62f);
            ctx->DrawLine(D2D1::Point2F(lx, ly + len * 0.74f), D2D1::Point2F(lx, ly + len), fxBrush_.Get(), std::max(0.8f, ic.baseWidth * 0.28f));

            // Specular highlight glint down the left facet
            fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.82f * masterOpa));
            ctx->DrawLine(D2D1::Point2F(lx - ic.baseWidth * 0.18f, ly + 1.0f), D2D1::Point2F(lx - 0.3f, ly + len * 0.72f), fxBrush_.Get(), 0.9f);
        }
    }

    // Render falling broken shards
    if (activeShardCount_ > 0) {
        for (const auto& s : icicleShards_) {
            if (!s.active) continue;
            const float lx = s.x - originX;
            const float ly = s.y - originY;
            const float ca = std::cos(s.angle);
            const float sa = std::sin(s.angle);
            const float half = s.length * 0.5f;
            fxBrush_->SetColor(D2D1::ColorF(iceCol.r, iceCol.g, iceCol.b, s.opacity * masterOpa));
            ctx->DrawLine(
                D2D1::Point2F(lx - sa * half, ly - ca * half),
                D2D1::Point2F(lx + sa * half, ly + ca * half),
                fxBrush_.Get(),
                s.width * 0.75f);
        }
    }
}

// =============================================================================
// Phase 3B: Organic Settled Autumn Leaves & Sakura Petals on Windows & Taskbar
// =============================================================================
void WeatherEngine::TrySettleLeaf(const WeatherParticle& p, SurfaceSnowState& slot) noexcept {
    if (meltAllActive_) {
        return;
    }
    const float relX = p.x - static_cast<float>(slot.bounds.left);
    const float winW = static_cast<float>(slot.bounds.right - slot.bounds.left);
    if (relX < 10.0f || relX > winW - 10.0f) {
        return;
    }

    // Count nearby settled leaves on this surface so piles stay natural and bounded
    uint32_t localCluster = 0;
    for (const auto& sl : settledLeaves_) {
        if (sl.active && sl.hwnd == slot.hwnd && std::abs(sl.xRel - relX) < 18.0f) {
            ++localCluster;
        }
    }
    const uint32_t maxStack = static_cast<uint32_t>(std::clamp(std::lround(3.0f * settings_.maxPileScale), 1L, 6L));
    if (localCluster >= maxStack) {
        return;
    }

    // Allocate into ring buffer (evicts oldest settled leaf gently when pool reaches 220)
    SettledLeaf& dst = settledLeaves_[settledLeafCursor_];
    if (!dst.active) {
        ++activeSettledLeafCount_;
    }
    settledLeafCursor_ = (settledLeafCursor_ + 1u) % static_cast<uint32_t>(kMaxSettledLeaves);

    dst.active = true;
    dst.hwnd = slot.hwnd;
    dst.xRel = relX;
    dst.yLift = static_cast<float>(localCluster) * 2.2f + NextRange(0.5f, 2.2f);
    dst.radius = p.baseRadius * settings_.particleSize * NextRange(0.82f, 1.02f);
    dst.angle = NextRange(-0.55f, 0.55f);
    dst.opacity = std::clamp(p.baseOpacity * 1.05f, 0.72f, 0.98f);
    dst.kindTag = p.kindTag;
    dst.variant = p.variant;
}

void WeatherEngine::ReleaseWindowLeaves(HWND hwnd, float inheritVx, float inheritVy) noexcept {
    if (activeSettledLeafCount_ == 0) {
        return;
    }
    uint32_t rem = 0;
    for (auto& sl : settledLeaves_) {
        if (!sl.active) continue;
        if (sl.hwnd == hwnd) {
            sl.active = false;
            (void)inheritVx;
            (void)inheritVy;
            continue;
        }
        ++rem;
    }
    activeSettledLeafCount_ = rem;
}

void WeatherEngine::UpdateSettledLeaves(float dt, float cursorSpeed, float ambientWindX) noexcept {
    if (activeSettledLeafCount_ == 0) {
        return;
    }
    const bool validMode = (settings_.kind == WeatherKind::Leaves || settings_.kind == WeatherKind::Sakura) && !meltAllActive_;
    const float curX = static_cast<float>(lastCursorPt_.x);
    const float curY = static_cast<float>(lastCursorPt_.y);
    const float gustBlowChance = std::max(0.0f, settings_.gustiness - 0.45f) * 0.35f * dt;

    uint32_t rem = 0;
    for (auto& sl : settledLeaves_) {
        if (!sl.active) continue;
        if (!validMode || sl.kindTag != static_cast<uint8_t>(settings_.kind)) {
            sl.opacity -= 1.15f * dt;
            if (sl.opacity <= 0.03f) {
                sl.active = false;
                continue;
            }
            ++rem;
            continue;
        }

        int orderIdx = -1;
        const SurfaceSnowState* slot = nullptr;
        for (uint32_t i = 0; i < activeSlotCount_; ++i) {
            const SurfaceSnowState& cand = surfaceSlots_[activeSlotIndices_[i]];
            if (cand.hwnd == sl.hwnd) {
                slot = &cand;
                orderIdx = static_cast<int>(i);
                break;
            }
        }
        if (!slot ||
            (settings_.targetMode == TargetMode::SingleWindow && slot->hwnd != settings_.targetWindow) ||
            (settings_.targetMode == TargetMode::DesktopOnly && !slot->isDesktopFloor)) {
            sl.active = false;
            continue;
        }

        const float wx = static_cast<float>(slot->bounds.left) + sl.xRel;
        const float wy = static_cast<float>(slot->bounds.top) - sl.yLift;

        // Cursor sweep (strictly on unoccluded leaves!) or strong wind gust lifts settled leaves back into the air!
        const bool cursorHit = cursorInitialized_ && settings_.cursorWind && cursorSpeed > 65.0f &&
                               std::abs(wx - curX) < 38.0f && std::abs(wy - curY) < 30.0f &&
                               !IsPointOccludedByForeground(orderIdx, wx, wy);
        const bool gustLift = (gustBlowChance > 0.0f && NextFloat01() < gustBlowChance);
        if (cursorHit || gustLift) {
            // Re-inject into a nearby active particle slot so the leaf visibly takes flight!
            for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
                if (!particles_[i].spawned || particles_[i].y > static_cast<float>(lastBounds_.Bottom()) - 60.0f) {
                    WeatherParticle& p = particles_[i];
                    if (p.kindTag != static_cast<uint8_t>(settings_.kind)) {
                        ConfigureParticleProfile(p, settings_.kind);
                    }
                    p.spawned = true;
                    p.x = wx;
                    p.y = wy - 2.0f;
                    p.vx = cursorHit ? std::clamp(cursorVx_ * 0.45f + NextRange(-55.0f, 55.0f), -420.0f, 420.0f)
                                     : (ambientWindX * 1.35f + NextRange(-40.0f, 40.0f));
                    p.vy = -NextRange(45.0f, 130.0f);
                    p.variant = sl.variant;
                    break;
                }
            }
            sl.active = false;
            continue;
        }
        ++rem;
    }
    activeSettledLeafCount_ = rem;
}

void WeatherEngine::RenderSettledLeaves(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || activeSettledLeafCount_ == 0) {
        return;
    }
    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const D2D1_RECT_F src64 = D2D1::RectF(0.0f, 0.0f, 64.0f, 64.0f);

    for (const auto& sl : settledLeaves_) {
        if (!sl.active) continue;
        int orderIdx = -1;
        const SurfaceSnowState* slot = nullptr;
        for (uint32_t i = 0; i < activeSlotCount_; ++i) {
            const SurfaceSnowState& cand = surfaceSlots_[activeSlotIndices_[i]];
            if (cand.hwnd == sl.hwnd) {
                slot = &cand;
                orderIdx = static_cast<int>(i);
                break;
            }
        }
        if (!slot) continue;

        const float wx = static_cast<float>(slot->bounds.left) + sl.xRel;
        const float wy = static_cast<float>(slot->bounds.top) - sl.yLift;
        if (IsPointOccludedByForeground(orderIdx, wx, wy)) {
            continue;
        }

        ID2D1Bitmap* bmp = (sl.kindTag == static_cast<uint8_t>(WeatherKind::Sakura))
                               ? sakuraSprites_[sl.variant % 2u].Get()
                               : leafSprites_[sl.variant % 3u].Get();
        if (!bmp) continue;

        const float lx = wx - originX;
        const float ly = wy - originY;
        const float r = sl.radius;
        const D2D1::Matrix3x2F xform =
            D2D1::Matrix3x2F::Scale(1.0f, 0.56f) *
            D2D1::Matrix3x2F::Rotation(sl.angle * 57.29578f) *
            D2D1::Matrix3x2F::Translation(lx, ly);
        ctx->SetTransform(xform);
        const float effOpa = paramsSmoothedInit_ ? smoothedParticleOpacity_ : settings_.particleOpacity;
        ctx->DrawBitmap(bmp, D2D1::RectF(-r, -r, r, r), sl.opacity * effOpa, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src64);
    }
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
}

// =============================================================================
// Phase 3C & 3D: Click Shockwave Ripples & Privacy-First Typing Breeze
// =============================================================================
void WeatherEngine::UpdateClickRipplesAndTyping(float dt, const VirtualScreenBounds& screenBounds) noexcept {
    // 1. Click Ripple edge detection (0 hooks, ~50 ns!)
    if (settings_.clickRipple) {
        const bool downNow = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (downNow && !prevLeftBtnDown_) {
            POINT pt{};
            if (GetCursorPos(&pt)) {
                const float cx = static_cast<float>(pt.x);
                const float cy = static_cast<float>(pt.y);
                bool blocked = false;
                if (pomodoroState_.zenFullscreen) {
                    if (HitTestZenDock(pt.x - screenBounds.left, pt.y - screenBounds.top, screenBounds) != ZenDockAction::None) {
                        blocked = true;
                    }
                    if (!blocked && hasMonitorClip_ &&
                        (pt.x < monitorClipRect_.left || pt.x >= monitorClipRect_.right ||
                         pt.y < monitorClipRect_.top || pt.y >= monitorClipRect_.bottom)) {
                        blocked = true;
                    }
                } else {
                    if (hasMonitorClip_ && settings_.targetMode != TargetMode::SingleWindow &&
                        (pt.x < monitorClipRect_.left || pt.x >= monitorClipRect_.right ||
                         pt.y < monitorClipRect_.top || pt.y >= monitorClipRect_.bottom)) {
                        blocked = true;
                    }
                    if (!blocked && settings_.targetMode == TargetMode::DesktopOnly && IsPointInsideAnyOpenWindow(cx, cy)) {
                        blocked = true;
                    }
                    if (!blocked && settings_.targetMode == TargetMode::SingleWindow) {
                        const SurfaceSnowState* tgt = settings_.targetWindow ? FindSurfaceSlotConst(settings_.targetWindow) : nullptr;
                        if (!tgt || pt.x < tgt->bounds.left || pt.x >= tgt->bounds.right ||
                            pt.y < tgt->bounds.top || pt.y >= tgt->bounds.bottom) {
                            blocked = true;
                        }
                    }
                    if (!blocked) {
                        for (uint32_t i = 0; i < taskbarOccluderCount_; ++i) {
                            const RECT& tb = taskbarOccluders_[i];
                            if (pt.x >= tb.left && pt.x < tb.right && pt.y >= tb.top && pt.y < tb.bottom) {
                                blocked = true;
                                break;
                            }
                        }
                    }
                    if (!blocked) {
                        for (uint32_t i = 0; i < shellOccluderCount_; ++i) {
                            const RECT& sh = shellOccluders_[i];
                            if (pt.x >= sh.left && pt.x < sh.right && pt.y >= sh.top && pt.y < sh.bottom) {
                                blocked = true;
                                break;
                            }
                        }
                    }
                }
                if (!blocked) {
                    for (auto& rp : clickRipples_) {
                        if (!rp.active) {
                            rp.active = true;
                            rp.x = cx;
                            rp.y = cy;
                            rp.age = 0.0f;
                            rp.maxLife = 0.42f;
                            rp.maxRadius = (settings_.kind == WeatherKind::Rain) ? 72.0f : 112.0f;
                            ++activeRippleCount_;
                            if (settings_.interactiveSfx && settings_.sfxClickRipple) {
                                PushSfx((settings_.kind == WeatherKind::Rain) ? SfxEvent::WaterPlink : SfxEvent::FrostChime);
                            }
                            break;
                        }
                    }
                    // Apply crisp radial wind gust to nearby falling particles!
                    constexpr float kBlastR = 135.0f;
                    constexpr float kBlastRSq = kBlastR * kBlastR;
                    for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
                        WeatherParticle& p = particles_[i];
                        if (!p.spawned) continue;
                        const float dx = p.x - cx;
                        const float dy = p.y - cy;
                        const float dSq = dx * dx + dy * dy;
                        if (dSq > 1.0f && dSq < kBlastRSq) {
                            const float d = std::sqrt(dSq);
                            const float falloff = 1.0f - (d / kBlastR);
                            const float push = falloff * falloff * 240.0f;
                            p.vx += (dx / d) * push;
                            p.vy += (dy / d) * push * 0.70f;
                        }
                    }
                }
            }
        }
        prevLeftBtnDown_ = downNow;
    } else {
        prevLeftBtnDown_ = false;
    }

    if (activeRippleCount_ > 0) {
        uint32_t rem = 0;
        for (auto& rp : clickRipples_) {
            if (!rp.active) continue;
            rp.age += dt;
            if (rp.age >= rp.maxLife) {
                rp.active = false;
                continue;
            }
            ++rem;
        }
        activeRippleCount_ = rem;
    }

    // 2. Typing Breeze (subtle rhythmic micro-flutter around active foreground window — zero keycode reading!)
    if (pendingTypingPulses_ > 0) {
        const uint32_t pulses = pendingTypingPulses_;
        pendingTypingPulses_ = 0;
        if (settings_.typingBreeze && !pomodoroState_.zenFullscreen && settings_.targetMode != TargetMode::DesktopOnly && activeSlotCount_ > 0) {
            const SurfaceSnowState* fgPtr = (settings_.targetMode == TargetMode::SingleWindow && settings_.targetWindow != nullptr)
                                                ? FindSurfaceSlotConst(settings_.targetWindow)
                                                : &surfaceSlots_[activeSlotIndices_[0]];
            if (fgPtr && !fgPtr->isDesktopFloor) {
                const SurfaceSnowState& fg = *fgPtr;
                const float cx = 0.5f * static_cast<float>(fg.bounds.left + fg.bounds.right);
                const float cy = 0.5f * static_cast<float>(fg.bounds.top + fg.bounds.bottom);
                const float strength = std::min(1.0f, static_cast<float>(pulses) * 0.45f);
                const float sideSign = (NextFloat01() < 0.5f) ? -1.0f : 1.0f;

                // Subtle flutter around foreground window perimeter
                const float margin = 95.0f;
                const float minX = static_cast<float>(fg.bounds.left) - margin;
                const float maxX = static_cast<float>(fg.bounds.right) + margin;
                const float minY = static_cast<float>(fg.bounds.top) - margin;
                const float maxY = static_cast<float>(fg.bounds.bottom) + margin;
                for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
                    WeatherParticle& p = particles_[i];
                    if (!p.spawned) continue;
                    if (p.x < minX || p.x > maxX || p.y < minY || p.y > maxY) continue;
                    p.vx += sideSign * NextRange(8.0f, 26.0f) * strength;
                    p.vy -= NextRange(4.0f, 16.0f) * strength;
                }

                // In Embers mode, release 1 delicate rising spark near active window bottom edge!
                if (settings_.kind == WeatherKind::Embers) {
                    for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
                        if (!particles_[i].spawned || particles_[i].y < static_cast<float>(screenBounds.top) + 40.0f) {
                            WeatherParticle& p = particles_[i];
                            if (p.kindTag != static_cast<uint8_t>(settings_.kind)) {
                                ConfigureParticleProfile(p, settings_.kind);
                            }
                            p.spawned = true;
                            p.x = cx + NextRange(-0.35f, 0.35f) * static_cast<float>(fg.bounds.right - fg.bounds.left);
                            p.y = cy + NextRange(-0.15f, 0.35f) * static_cast<float>(fg.bounds.bottom - fg.bounds.top);
                            p.vx = NextRange(-24.0f, 24.0f);
                            p.vy = -NextRange(55.0f, 105.0f);
                            break;
                        }
                    }
                }
            }
        }
    }
}

void WeatherEngine::RenderClickRipples(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !fxBrush_ || activeRippleCount_ == 0) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const D2D1_COLOR_F accent = ComputeThemeAccentColor(1.0f);
    const float masterOpa = std::clamp(settings_.particleOpacity, 0.35f, 1.0f);

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    for (const auto& rp : clickRipples_) {
        if (!rp.active) continue;
        const float t = std::clamp(rp.age / std::max(0.01f, rp.maxLife), 0.0f, 1.0f);
        const float ease = 1.0f - (1.0f - t) * (1.0f - t);
        const float radius = 8.0f + rp.maxRadius * ease;
        const float alpha = (1.0f - t) * (1.0f - t) * 0.42f * masterOpa;
        if (alpha <= 0.005f) continue;

        const float lx = rp.x - originX;
        const float ly = rp.y - originY;
        fxBrush_->SetColor(D2D1::ColorF(accent.r, accent.g, accent.b, alpha));
        ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(lx, ly), radius, radius), fxBrush_.Get(), 1.6f * (1.0f - 0.5f * t));
    }
}

}  // namespace rime
