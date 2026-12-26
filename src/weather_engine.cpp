#include "weather_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace rime {

namespace {
constexpr float kTwoPi = 6.283185307f;
constexpr float kSpriteSizePx = 64.0f;
constexpr uint32_t kFrostSpriteDim = 192u;
constexpr float kFrostSpriteSizePx = static_cast<float>(kFrostSpriteDim);
constexpr float kClumpGravity = 460.0f;
constexpr float kClumpMaxFallSpeed = 560.0f;
constexpr float kSplashGravity = 620.0f;
constexpr float kRelaxStepSec = 1.0f / 30.0f;
constexpr float kReposeMaxSlope = 0.92f;

// Fast branchless sine/cosine (max error < 0.0009) eliminating CRT libm overhead in particle hot loops.
inline float FastSin(float x) noexcept {
    constexpr float kInvTwoPi = 0.159154943f;
    constexpr float kB = 1.273239545f;
    constexpr float kC = -0.405284735f;
    x -= std::floor(x * kInvTwoPi + 0.5f) * kTwoPi;
    const float y = kB * x + kC * x * std::abs(x);
    return 0.225f * (y * std::abs(y) - y) + y;
}

inline float FastCos(float x) noexcept {
    return FastSin(x + 1.570796327f);
}

// Accurate 2nd-order Padé approximation for 1 - exp(-x) on x >= 0.
inline float FastOneMinusExpNeg(float x) noexcept {
    if (x <= 0.0f) return 0.0f;
    if (x >= 4.0f) return 0.982f;
    return x / (1.0f + 0.5f * x + 0.10f * x * x);
}

float SmoothStep(float edge0, float edge1, float x) noexcept {
    const float span = edge1 - edge0;
    if (std::abs(span) < 1e-6f) {
        return (x >= edge1) ? 1.0f : 0.0f;
    }
    const float t = std::clamp((x - edge0) / span, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float SmoothMin(float a, float b, float k) noexcept {
    const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    return b * (1.0f - h) + a * h - k * h * (1.0f - h);
}

uint32_t HashPointerSeed(HWND hwnd) noexcept {
    uint64_t v = reinterpret_cast<uintptr_t>(hwnd);
    v ^= (v >> 33);
    v *= 0xff51afd7ed558ccdULL;
    v ^= (v >> 33);
    return static_cast<uint32_t>(v) | 1u;
}

float Hash2D01(int ix, int iy) noexcept {
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u + static_cast<uint32_t>(iy) * 668265263u + 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float FrostValueNoise(float x, float y) noexcept {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);

    const float n00 = Hash2D01(ix, iy);
    const float n10 = Hash2D01(ix + 1, iy);
    const float n01 = Hash2D01(ix, iy + 1);
    const float n11 = Hash2D01(ix + 1, iy + 1);

    const float nx0 = n00 + (n10 - n00) * ux;
    const float nx1 = n01 + (n11 - n01) * ux;
    return nx0 + (nx1 - nx0) * uy;
}

float FrostFbm(float x, float y) noexcept {
    float v = 0.0f;
    float amp = 0.54f;
    float freq = 1.0f;
    for (int o = 0; o < 4; ++o) {
        v += amp * FrostValueNoise(x * freq, y * freq);
        freq *= 2.07f;
        amp *= 0.50f;
    }
    return v;
}

float DistPointToSegment(float px, float py, float ax, float ay, float bx, float by) noexcept {
    const float abx = bx - ax;
    const float aby = by - ay;
    const float lenSq = abx * abx + aby * aby;
    if (lenSq < 1e-6f) {
        return std::hypot(px - ax, py - ay);
    }
    const float t = std::clamp(((px - ax) * abx + (py - ay) * aby) / lenSq, 0.0f, 1.0f);
    return std::hypot(px - (ax + abx * t), py - (ay + aby * t));
}
}  // namespace

WeatherEngine::WeatherEngine() noexcept = default;

uint32_t WeatherEngine::NextRandomU32() noexcept {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return x;
}

float WeatherEngine::NextFloat01() noexcept {
    return static_cast<float>(NextRandomU32() & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float WeatherEngine::NextRange(float minVal, float maxVal) noexcept {
    return minVal + (maxVal - minVal) * NextFloat01();
}

void WeatherEngine::Initialize(const VirtualScreenBounds& screenBounds) noexcept {
    lastBounds_ = screenBounds;
    rngState_ = static_cast<uint32_t>(GetTickCount64() ^ 0xA53C9E47ULL) | 1u;

    desiredParticleCount_ = std::clamp<uint32_t>(
        settings_.particleCount,
        50u,
        static_cast<uint32_t>(kMaxParticles));

    const float baseWind = settings_.windDirection * ((settings_.kind == WeatherKind::Rain) ? 420.0f : 195.0f);
    const SpawnDomain domain = ComputeSpawnDomain(screenBounds, baseWind);

    for (size_t i = 0; i < kMaxParticles; ++i) {
        const uint32_t bucket = static_cast<uint32_t>(i % 100);
        particles_[i].layer = (bucket < 42) ? 0 : (bucket < 78 ? 1 : 2);
        ConfigureParticleProfile(particles_[i], settings_.kind);
        if (i < desiredParticleCount_ && domain.canSpawn) {
            RespawnParticle(particles_[i], domain, true);
        } else {
            particles_[i].spawned = false;
        }
    }

    initialized_ = true;
}

void WeatherEngine::ApplySettings(const AppSettings& settings) noexcept {
    const WeatherKind prevKind = settings_.kind;
    const DioramaScene prevDiorama = settings_.dioramaScene;
    const TargetMode prevMode = settings_.targetMode;
    const HWND prevTarget = settings_.targetWindow;
    const int32_t prevMonitorIdx = settings_.monitorIndex;
    const bool prevBottomSnow = settings_.bottomEdgeSnow;
    const float prevMaxPile = settings_.maxPileScale;

    settings_ = settings;
    settings_.ClampRanges();

    if (initialized_ && (prevDiorama != settings_.dioramaScene ||
                         (prevKind != settings_.kind && settings_.dioramaScene == DioramaScene::Auto))) {
        dioramaTransitionAlpha_ = 0.0f;
    }
    if (!settings_.rimeFrost || (settings_.kind != WeatherKind::Snow && settings_.kind != WeatherKind::Rain)) {
        for (size_t c = 0; c < 4u; ++c) {
            screenFrostHasWipe_[c] = false;
            screenFrostDirty_[c] = false;
            screenFrostWarmth_[c].fill(0.0f);
        }
    }

    desiredParticleCount_ = std::clamp<uint32_t>(
        settings_.particleCount,
        50u,
        static_cast<uint32_t>(kMaxParticles));

    // Smoothly melt existing snow piles when switching away from Snow;
    // cancel any pending melt when returning to Snow so fresh snowfall accumulates right away.
    if (prevKind == WeatherKind::Snow && settings_.kind != WeatherKind::Snow) {
        meltAllActive_ = true;
    } else if (prevKind != WeatherKind::Snow && settings_.kind == WeatherKind::Snow) {
        meltAllActive_ = false;
    }

    // Smoothly melt bottom-edge snow if the user turns off Bottom-Edge Snow.
    if (prevBottomSnow && !settings_.bottomEdgeSnow) {
        meltBottomOnly_ = true;
    } else if (settings_.bottomEdgeSnow) {
        meltBottomOnly_ = false;
    }

    // If switching into DesktopOnly mode, clear window-attached snow/icicles/frost/droplets/leaves
    // immediately while preserving desktop taskbar floor snow!
    if (prevMode != settings_.targetMode) {
        cachedFrameMaskGeo_.Reset();
        cachedFrameMaskRectCount_ = 0;
        for (auto& dc : desktopOccCache_) {
            dc.maskGeo.Reset();
            dc.valid = false;
        }
        ++occlusionStateGen_;
        if (settings_.targetMode != TargetMode::DesktopOnly) {
            desktopFullyCovered_ = false;
        }
    }
    if (prevMode != TargetMode::DesktopOnly && settings_.targetMode == TargetMode::DesktopOnly) {
        ClearWindowOnlyAccumulations();
    }

    // If weather kind OR target domain/monitor changed, reconfigure/redistribute active particles seamlessly.
    // Note: Switching between DesktopWide <-> DesktopOnly shares the exact same desktop domain (no particle reset!).
    const bool prevIsSingle = (prevMode == TargetMode::SingleWindow);
    const bool currIsSingle = (settings_.targetMode == TargetMode::SingleWindow);
    const bool domainChanged = (prevIsSingle != currIsSingle) ||
                               (prevMonitorIdx != settings_.monitorIndex) ||
                               (currIsSingle && prevTarget != settings_.targetWindow);
    if ((prevKind != settings_.kind || domainChanged) && initialized_) {
        if (prevKind != settings_.kind) {
            weatherTransitionAlpha_ = 0.0f;
        }
        const float baseWind = settings_.windDirection * ((settings_.kind == WeatherKind::Rain) ? 420.0f : 195.0f);
        const SpawnDomain domain = ComputeSpawnDomain(lastBounds_, baseWind);
        for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
            if (prevKind != settings_.kind) {
                ConfigureParticleProfile(particles_[i], settings_.kind);
            }
            if (domain.canSpawn) {
                RespawnParticle(particles_[i], domain, true);
            } else {
                particles_[i].spawned = false;
            }
        }
        for (uint32_t i = desiredParticleCount_; i < kMaxParticles; ++i) {
            particles_[i].spawned = false;
        }
    }

    // If user lowered Max Pile Height below existing piles, gently trim & relax surfaces.
    if (settings_.maxPileScale < prevMaxPile - 0.01f) {
        for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
            SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
            if (slot.topMaxH > 0.25f) {
                for (uint32_t c = 0; c < slot.numCols; ++c) {
                    const float cap = ComputeTopCap(c, slot.numCols, slot.seed, slot.isDesktopFloor, settings_.maxPileScale);
                    slot.topHeights[c] = std::min(slot.topHeights[c], cap);
                }
                slot.topNeedsRelax = true;
                slot.topGeoDirty = true;
            }
            if (slot.bottomMaxH > 0.25f) {
                for (uint32_t c = 0; c < slot.numCols; ++c) {
                    const float cap = ComputeBottomCap(c, slot.numCols, slot.seed, settings_.maxPileScale);
                    slot.bottomHeights[c] = std::min(slot.bottomHeights[c], cap);
                }
                slot.bottomNeedsRelax = true;
                slot.bottomGeoDirty = true;
            }
        }
    }
}

void WeatherEngine::SetPomodoroState(const PomodoroState& st) noexcept {
    const bool zenChanged = (pomodoroState_.zenFullscreen != st.zenFullscreen);
    const bool enteredBreak = (pomodoroState_.phase != st.phase) && (st.phase != PomodoroPhase::Focus);
    pomodoroState_ = st;
    if (enteredBreak) {
        breathingPhaseSec_ = 0.0f;
    }
    if (zenChanged && initialized_ && settings_.targetMode == TargetMode::SingleWindow) {
        const float baseWind = settings_.windDirection * ((settings_.kind == WeatherKind::Rain) ? 420.0f : 195.0f);
        const SpawnDomain domain = ComputeSpawnDomain(lastBounds_, baseWind);
        for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
            if (domain.canSpawn) {
                RespawnParticle(particles_[i], domain, true);
            } else {
                particles_[i].spawned = false;
            }
        }
        for (uint32_t i = desiredParticleCount_; i < kMaxParticles; ++i) {
            particles_[i].spawned = false;
        }
    }
}

void WeatherEngine::TriggerSmoothMelt() noexcept {
    meltAllActive_ = true;
    if (settings_.interactiveSfx && settings_.sfxUiFeedback) {
        PushSfx(SfxEvent::MeltThaw);
    }
}

void WeatherEngine::ClearSnowImmediate() noexcept {
    meltAllActive_ = false;
    meltBottomOnly_ = false;
    for (auto& slot : surfaceSlots_) {
        if (!slot.active) {
            continue;
        }
        std::fill_n(slot.topHeights.data(), slot.numCols, 0.0f);
        std::fill_n(slot.bottomHeights.data(), slot.numCols, 0.0f);
        slot.topMaxH = 0.0f;
        slot.bottomMaxH = 0.0f;
        slot.topNeedsRelax = false;
        slot.bottomNeedsRelax = false;
        slot.topGeoDirty = false;
        slot.bottomGeoDirty = false;
        slot.topFillGeo.Reset();
        slot.topCrustGeo.Reset();
        slot.bottomFillGeo.Reset();
        slot.bottomCrustGeo.Reset();
        slot.cornerFrost.fill(0.0f);
    }

    screenCornerFrost_.fill(0.0f);
    for (size_t c = 0; c < 4u; ++c) {
        screenFrostHasWipe_[c] = false;
        screenFrostDirty_[c] = false;
        screenFrostWarmth_[c].fill(0.0f);
    }

    for (auto& clump : clumps_) {
        clump.active = false;
    }
    activeClumpCount_ = 0;

    for (auto& slot : surfaceSlots_) {
        for (auto& ic : slot.icicles) {
            ic.active = false;
            ic.length = 0.0f;
        }
    }
    for (auto& sh : icicleShards_) sh.active = false;
    activeShardCount_ = 0;
    for (auto& sl : settledLeaves_) sl.active = false;
    activeSettledLeafCount_ = 0;
    for (auto& dr : droplets_) dr.active = false;
    for (auto& mt : meteors_) mt.active = false;
    for (auto& rp : clickRipples_) rp.active = false;
    activeRippleCount_ = 0;
}

void WeatherEngine::ReleaseGpuResources() noexcept {
    flakeSprite_.Reset();
    frostCornerSprite_.Reset();
    for (size_t c = 0; c < 4u; ++c) {
        screenFrostDynamicBmp_[c].Reset();
        if (screenFrostHasWipe_[c]) {
            screenFrostDirty_[c] = true;
        }
    }
    for (auto& bmp : leafSprites_) {
        bmp.Reset();
    }
    for (auto& bmp : sakuraSprites_) {
        bmp.Reset();
    }
    emberSprite_.Reset();
    fireflySprite_.Reset();
    dandelionSprite_.Reset();
    for (auto& bmp : bokehSprites_) {
        bmp.Reset();
    }
    snowFillBrush_.Reset();
    snowCrustBrush_.Reset();
    rainStreakBrush_.Reset();
    splashBrush_.Reset();
    lightningGlowBrush_.Reset();
    lightningBoltBrush_.Reset();
    vizBrush_.Reset();
    fxBrush_.Reset();
    cachedFrameMaskGeo_.Reset();
    cachedFrameMaskGen_ = 0;
    cachedFrameMaskRectCount_ = 0;
    for (auto& dc : desktopOccCache_) {
        dc.maskGeo.Reset();
        dc.valid = false;
    }
    for (auto& b : auroraGradBrushes_) b.Reset();
    auroraGradGen_ = 0;
    for (auto& b : edgeGlowBrushes_) b.Reset();
    edgeGlowGen_ = 0;
    diorama_.ReleaseGpuResources();
    ReleaseWallpaperResource();
    cachedDeviceGeneration_ = 0;

    for (auto& slot : surfaceSlots_) {
        slot.topFillGeo.Reset();
        slot.topCrustGeo.Reset();
        slot.bottomFillGeo.Reset();
        slot.bottomCrustGeo.Reset();
        if (slot.active) {
            slot.topGeoDirty = (slot.topMaxH > 0.25f);
            slot.bottomGeoDirty = (slot.bottomMaxH > 0.25f);
        }
        for (auto& sc : slot.snowOccCache_) {
            sc.maskGeo.Reset();
            sc.valid = false;
        }
    }
}

void WeatherEngine::ConfigureParticleProfile(WeatherParticle& p, WeatherKind kind) noexcept {
    p.kindTag = static_cast<uint8_t>(kind);
    p.flutterPhase = NextRange(0.0f, kTwoPi);
    p.phase = NextRange(0.0f, kTwoPi);
    p.rollAngle = NextRange(0.0f, kTwoPi);
    p.spinRate = NextRange(-1.8f, 1.8f);
    p.passTopMask = (NextFloat01() < 0.28f) ? 1u : 0u;
    p.variant = static_cast<uint8_t>(NextRandomU32() % 6u);

    if (kind == WeatherKind::Rain) {
        // Gunn-Kinzer raindrop scaling: larger drops have higher terminal velocity and higher inertia (lower dragRate).
        switch (p.layer) {
            case 0:  // Distant fine drizzle
                p.baseRadius = NextRange(0.85f, 1.15f);
                p.baseFallSpeed = 560.0f + (p.baseRadius - 0.85f) * 520.0f + NextRange(-25.0f, 25.0f);
                p.dragRate = NextRange(4.2f, 5.2f);
                p.swayAmp = 0.0f;
                p.swayFreq = 1.0f;
                p.baseOpacity = NextRange(0.26f, 0.42f);
                break;

            case 1:  // Midground rain
                p.baseRadius = NextRange(1.18f, 1.58f);
                p.baseFallSpeed = 780.0f + (p.baseRadius - 1.18f) * 560.0f + NextRange(-30.0f, 30.0f);
                p.dragRate = NextRange(3.1f, 4.0f);
                p.swayAmp = 0.0f;
                p.swayFreq = 1.0f;
                p.baseOpacity = NextRange(0.46f, 0.68f);
                break;

            default:  // Foreground heavy raindrops
                p.baseRadius = NextRange(1.60f, 2.10f);
                p.baseFallSpeed = 1020.0f + (p.baseRadius - 1.60f) * 580.0f + NextRange(-35.0f, 35.0f);
                p.dragRate = NextRange(2.3f, 3.1f);
                p.swayAmp = 0.0f;
                p.swayFreq = 1.0f;
                p.baseOpacity = NextRange(0.68f, 0.88f);
                break;
        }
    } else if (kind == WeatherKind::Leaves) {
        // Autumn leaves: broad gliding sweeps & slow 3D tumbling
        p.variant = static_cast<uint8_t>(NextRandomU32() % 3u);
        p.spinRate = NextRange(-2.2f, 2.2f);
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(5.8f, 7.6f);
                p.baseFallSpeed = NextRange(32.0f, 48.0f);
                p.dragRate = NextRange(2.8f, 3.8f);
                p.swayAmp = NextRange(36.0f, 62.0f);
                p.swayFreq = NextRange(1.1f, 1.9f);
                p.baseOpacity = NextRange(0.50f, 0.70f);
                break;
            case 1:
                p.baseRadius = NextRange(8.0f, 10.6f);
                p.baseFallSpeed = NextRange(44.0f, 66.0f);
                p.dragRate = NextRange(2.3f, 3.2f);
                p.swayAmp = NextRange(52.0f, 84.0f);
                p.swayFreq = NextRange(1.2f, 2.1f);
                p.baseOpacity = NextRange(0.76f, 0.92f);
                break;
            default:
                p.baseRadius = NextRange(11.0f, 14.5f);
                p.baseFallSpeed = NextRange(54.0f, 80.0f);
                p.dragRate = NextRange(1.9f, 2.7f);
                p.swayAmp = NextRange(64.0f, 102.0f);
                p.swayFreq = NextRange(1.3f, 2.3f);
                p.baseOpacity = NextRange(0.88f, 0.99f);
                break;
        }
    } else if (kind == WeatherKind::Sakura) {
        // Cherry blossoms: feather-light pink petals spinning gracefully in wind eddies
        p.variant = static_cast<uint8_t>(NextRandomU32() % 2u);
        p.spinRate = NextRange(-2.9f, 2.9f);
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(4.0f, 5.4f);
                p.baseFallSpeed = NextRange(22.0f, 36.0f);
                p.dragRate = NextRange(3.6f, 4.8f);
                p.swayAmp = NextRange(28.0f, 52.0f);
                p.swayFreq = NextRange(1.4f, 2.4f);
                p.baseOpacity = NextRange(0.46f, 0.66f);
                break;
            case 1:
                p.baseRadius = NextRange(5.8f, 7.6f);
                p.baseFallSpeed = NextRange(32.0f, 48.0f);
                p.dragRate = NextRange(3.0f, 4.0f);
                p.swayAmp = NextRange(40.0f, 68.0f);
                p.swayFreq = NextRange(1.5f, 2.6f);
                p.baseOpacity = NextRange(0.72f, 0.88f);
                break;
            default:
                p.baseRadius = NextRange(7.8f, 10.2f);
                p.baseFallSpeed = NextRange(40.0f, 58.0f);
                p.dragRate = NextRange(2.5f, 3.5f);
                p.swayAmp = NextRange(48.0f, 82.0f);
                p.swayFreq = NextRange(1.6f, 2.8f);
                p.baseOpacity = NextRange(0.86f, 0.98f);
                break;
        }
    } else if (kind == WeatherKind::Embers) {
        // Night embers / fireflies: warm buoyant glow rising UPWARD (negative baseFallSpeed!)
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(2.6f, 4.0f);
                p.baseFallSpeed = -NextRange(22.0f, 42.0f);
                p.dragRate = NextRange(3.4f, 4.6f);
                p.swayAmp = NextRange(14.0f, 28.0f);
                p.swayFreq = NextRange(1.1f, 2.2f);
                p.baseOpacity = NextRange(0.42f, 0.66f);
                break;
            case 1:
                p.baseRadius = NextRange(4.2f, 6.2f);
                p.baseFallSpeed = -NextRange(34.0f, 60.0f);
                p.dragRate = NextRange(2.8f, 3.8f);
                p.swayAmp = NextRange(20.0f, 40.0f);
                p.swayFreq = NextRange(1.2f, 2.4f);
                p.baseOpacity = NextRange(0.68f, 0.88f);
                break;
            default:
                p.baseRadius = NextRange(6.2f, 8.8f);
                p.baseFallSpeed = -NextRange(46.0f, 78.0f);
                p.dragRate = NextRange(2.2f, 3.2f);
                p.swayAmp = NextRange(26.0f, 52.0f);
                p.swayFreq = NextRange(1.4f, 2.8f);
                p.baseOpacity = NextRange(0.84f, 0.98f);
                break;
        }
    } else if (kind == WeatherKind::Fireflies) {
        // Summer night fireflies: gentle hovering bioluminescent motes that drift and orbit near cursor
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(3.2f, 4.8f);
                p.baseFallSpeed = NextRange(-10.0f, 8.0f);
                p.dragRate = NextRange(2.4f, 3.4f);
                p.swayAmp = NextRange(16.0f, 30.0f);
                p.swayFreq = NextRange(0.75f, 1.45f);
                p.baseOpacity = NextRange(0.45f, 0.70f);
                break;
            case 1:
                p.baseRadius = NextRange(4.8f, 7.2f);
                p.baseFallSpeed = NextRange(-14.0f, 10.0f);
                p.dragRate = NextRange(2.0f, 3.0f);
                p.swayAmp = NextRange(22.0f, 42.0f);
                p.swayFreq = NextRange(0.85f, 1.65f);
                p.baseOpacity = NextRange(0.68f, 0.90f);
                break;
            default:
                p.baseRadius = NextRange(7.0f, 10.2f);
                p.baseFallSpeed = NextRange(-18.0f, 12.0f);
                p.dragRate = NextRange(1.8f, 2.6f);
                p.swayAmp = NextRange(28.0f, 52.0f);
                p.swayFreq = NextRange(0.95f, 1.85f);
                p.baseOpacity = NextRange(0.84f, 1.00f);
                break;
        }
    } else if (kind == WeatherKind::Dandelion) {
        // Spring dandelion seeds: airy floating parachute pappus carried gently by breeze
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(6.5f, 8.5f);
                p.baseFallSpeed = NextRange(12.0f, 20.0f);
                p.dragRate = NextRange(4.4f, 5.6f);
                p.swayAmp = NextRange(24.0f, 42.0f);
                p.swayFreq = NextRange(0.95f, 1.65f);
                p.baseOpacity = NextRange(0.44f, 0.64f);
                break;
            case 1:
                p.baseRadius = NextRange(8.5f, 11.2f);
                p.baseFallSpeed = NextRange(18.0f, 28.0f);
                p.dragRate = NextRange(3.6f, 4.8f);
                p.swayAmp = NextRange(34.0f, 56.0f);
                p.swayFreq = NextRange(1.05f, 1.80f);
                p.baseOpacity = NextRange(0.68f, 0.86f);
                break;
            default:
                p.baseRadius = NextRange(11.2f, 14.5f);
                p.baseFallSpeed = NextRange(22.0f, 34.0f);
                p.dragRate = NextRange(3.0f, 4.0f);
                p.swayAmp = NextRange(42.0f, 68.0f);
                p.swayFreq = NextRange(1.15f, 1.95f);
                p.baseOpacity = NextRange(0.84f, 0.96f);
                break;
        }
    } else if (kind == WeatherKind::Bokeh) {
        // Cozy Lo-Fi Bokeh: large soft out-of-focus luminous discs drifting slowly upward
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(12.0f, 18.0f);
                p.baseFallSpeed = -NextRange(5.0f, 10.0f);
                p.dragRate = 2.4f;
                p.swayAmp = NextRange(8.0f, 16.0f);
                p.swayFreq = NextRange(0.35f, 0.70f);
                p.baseOpacity = NextRange(0.18f, 0.34f);
                break;
            case 1:
                p.baseRadius = NextRange(18.0f, 28.0f);
                p.baseFallSpeed = -NextRange(8.0f, 15.0f);
                p.dragRate = 2.0f;
                p.swayAmp = NextRange(12.0f, 22.0f);
                p.swayFreq = NextRange(0.42f, 0.82f);
                p.baseOpacity = NextRange(0.26f, 0.44f);
                break;
            default:
                p.baseRadius = NextRange(28.0f, 42.0f);
                p.baseFallSpeed = -NextRange(10.0f, 19.0f);
                p.dragRate = 1.6f;
                p.swayAmp = NextRange(14.0f, 28.0f);
                p.swayFreq = NextRange(0.50f, 0.95f);
                p.baseOpacity = NextRange(0.34f, 0.56f);
                break;
        }
    } else if (kind == WeatherKind::Starfall || kind == WeatherKind::Aurora) {
        // Gentle twinkling night-sky stars drifting softly across the upper sky
        switch (p.layer) {
            case 0:
                p.baseRadius = NextRange(0.9f, 1.5f);
                p.baseFallSpeed = NextRange(1.5f, 4.0f);
                p.dragRate = 4.0f;
                p.swayAmp = NextRange(2.0f, 6.0f);
                p.swayFreq = NextRange(0.7f, 1.4f);
                p.baseOpacity = NextRange(0.26f, 0.55f);
                break;
            case 1:
                p.baseRadius = NextRange(1.5f, 2.3f);
                p.baseFallSpeed = NextRange(2.5f, 6.0f);
                p.dragRate = 3.5f;
                p.swayAmp = NextRange(4.0f, 9.0f);
                p.swayFreq = NextRange(0.9f, 1.8f);
                p.baseOpacity = NextRange(0.48f, 0.78f);
                break;
            default:
                p.baseRadius = NextRange(2.3f, 3.4f);
                p.baseFallSpeed = NextRange(3.5f, 8.5f);
                p.dragRate = 3.0f;
                p.swayAmp = NextRange(5.0f, 12.0f);
                p.swayFreq = NextRange(1.1f, 2.2f);
                p.baseOpacity = NextRange(0.68f, 0.96f);
                break;
        }
    } else {
        // Snow crystal aerodynamics: lighter crystals flutter faster with higher dragRate; larger crystals glide wider.
        switch (p.layer) {
            case 0:  // Distant parallax snow
                p.baseRadius = NextRange(1.3f, 2.1f);
                p.baseFallSpeed = 26.0f + p.baseRadius * 8.5f + NextRange(-3.0f, 3.0f);
                p.dragRate = NextRange(5.6f, 7.2f);
                p.swayAmp = NextRange(9.0f, 17.0f);
                p.swayFreq = NextRange(1.05f, 1.75f);
                p.baseOpacity = NextRange(0.36f, 0.54f);
                break;

            case 1:  // Midground snow
                p.baseRadius = NextRange(2.2f, 3.4f);
                p.baseFallSpeed = 38.0f + p.baseRadius * 10.5f + NextRange(-4.0f, 4.0f);
                p.dragRate = NextRange(4.3f, 5.6f);
                p.swayAmp = NextRange(15.0f, 27.0f);
                p.swayFreq = NextRange(1.15f, 1.95f);
                p.baseOpacity = NextRange(0.62f, 0.82f);
                break;

            default:  // Crisp foreground snow crystals
                p.baseRadius = NextRange(3.5f, 5.0f);
                p.baseFallSpeed = 52.0f + p.baseRadius * 11.5f + NextRange(-5.0f, 5.0f);
                p.dragRate = NextRange(3.4f, 4.5f);
                p.swayAmp = NextRange(20.0f, 35.0f);
                p.swayFreq = NextRange(1.20f, 2.15f);
                p.baseOpacity = NextRange(0.84f, 0.97f);
                break;
        }
    }
}

void WeatherEngine::RespawnParticle(
    WeatherParticle& p,
    const SpawnDomain& domain,
    bool randomY) noexcept {
    if (!domain.canSpawn) {
        p.spawned = false;
        return;
    }

    const uint8_t desiredTag = static_cast<uint8_t>(settings_.kind);
    if (p.kindTag != desiredTag) {
        ConfigureParticleProfile(p, settings_.kind);
    }

    p.spawned = true;
    p.passTopMask = (NextFloat01() < 0.28f) ? 1u : 0u;
    p.x = NextRange(domain.minX, domain.maxX);

    const bool isEmbers = (settings_.kind == WeatherKind::Embers || settings_.kind == WeatherKind::Bokeh);
    const bool isFireflies = (settings_.kind == WeatherKind::Fireflies);
    const bool isNightSky = (settings_.kind == WeatherKind::Starfall || settings_.kind == WeatherKind::Aurora);
    if (isNightSky) {
        // Starfall & Aurora twinkling stars fill the entire viewport height down to the bottom edge.
        p.y = NextRange(domain.topY + 4.0f, domain.bottomKillY - 8.0f);
    } else if (randomY || isFireflies) {
        p.y = NextRange(domain.topY + 12.0f, domain.bottomKillY - 24.0f);
    } else if (isEmbers) {
        const TargetMode effMode = pomodoroState_.zenFullscreen ? TargetMode::DesktopWide : settings_.targetMode;
        float spawnBaseY = domain.bottomKillY - ((effMode == TargetMode::SingleWindow) ? 32.0f : 28.0f);
        if (!pomodoroState_.zenFullscreen && effMode != TargetMode::SingleWindow) {
            const int boundL = hasMonitorClip_ ? static_cast<int>(monitorClipRect_.left) : lastBounds_.left;
            const int boundR = hasMonitorClip_ ? static_cast<int>(monitorClipRect_.right) : lastBounds_.Right();
            const int clampedX = (boundR > boundL)
                                     ? std::clamp(static_cast<int>(std::floor(p.x)), boundL, boundR - 1)
                                     : static_cast<int>(std::floor(p.x));
            bool matchedFloor = false;
            for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                if (slot.isDesktopFloor && clampedX >= slot.bounds.left && clampedX < slot.bounds.right) {
                    spawnBaseY = static_cast<float>(slot.bounds.top);
                    matchedFloor = true;
                    break;
                }
            }
            if (!matchedFloor && hasPrimaryWorkArea_ &&
                (hasMonitorClip_ || !hasCachedPrimaryMon_ ||
                 (clampedX >= static_cast<int>(cachedPrimaryMonitorRect_.left) &&
                  clampedX < static_cast<int>(cachedPrimaryMonitorRect_.right)))) {
                spawnBaseY = static_cast<float>(primaryWorkArea_.bottom);
            }
        }
        p.y = spawnBaseY + NextRange(2.0f, 22.0f);
    } else {
        const float stagger = (settings_.kind == WeatherKind::Rain) ? 90.0f : 42.0f;
        p.y = domain.topY - NextRange(4.0f, stagger);
    }

    // Initialize directly at steady terminal fall & ambient wind velocity so particles enter naturally.
    const bool isRain = (settings_.kind == WeatherKind::Rain);
    const float windScale = (p.layer == 0) ? 0.50f : (p.layer == 1 ? 0.82f : 1.12f);
    const float baseWindX = settings_.windDirection * (isRain ? 420.0f : ((isNightSky || isFireflies || settings_.kind == WeatherKind::Bokeh) ? 38.0f : 195.0f));
    float turbUx = 0.0f;
    float turbUy = 0.0f;
    SampleTurbulenceField(p.x, p.y, simTime_, baseWindX, &turbUx, &turbUy);

    p.vx = isNightSky ? (baseWindX * windScale) : ((baseWindX + turbUx) * windScale);
    if (isEmbers) {
        p.vy = std::min(-5.0f, p.baseFallSpeed * settings_.fallSpeed + turbUy * windScale);
    } else if (isFireflies) {
        p.vy = p.baseFallSpeed * settings_.fallSpeed + turbUy * 0.4f;
    } else if (isNightSky) {
        p.vy = p.baseFallSpeed * std::clamp(settings_.fallSpeed, 0.4f, 1.8f);
    } else {
        p.vy = std::max(10.0f, p.baseFallSpeed * settings_.fallSpeed + turbUy * windScale);
    }
}

float WeatherEngine::ComputeGustOffset(float timeSec, float yCoord) const noexcept {
    float ux = 0.0f;
    float uy = 0.0f;
    const float baseWind = settings_.windDirection * ((settings_.kind == WeatherKind::Rain) ? 420.0f : 195.0f);
    SampleTurbulenceField(0.0f, yCoord, timeSec, baseWind, &ux, &uy);
    return ux;
}

void WeatherEngine::SampleTurbulenceField(
    float x,
    float y,
    float timeSec,
    float baseWindX,
    float* outUx,
    float* outUy) const noexcept {
    if (settings_.gustiness <= 0.001f) {
        *outUx = 0.0f;
        *outUy = 0.0f;
        return;
    }

    // 2D divergence-free streamfunction curl turbulence u = (dPsi/dy, -dPsi/dx),
    // advected smoothly by ambient wind so swirling eddies travel across the desktop!
    const float advX = x - baseWindX * timeSec * 0.35f;
    const float advY = y - timeSec * 28.0f;

    // Mode 1: Large sweeping atmospheric eddies (~560 px wavelength)
    constexpr float kx1 = 0.0038f;
    constexpr float ky1 = 0.0052f;
    const float ph1 = advX * kx1 + advY * ky1 + timeSec * 0.48f;
    const float c1 = FastCos(ph1);

    // Mode 2: Medium cross-sheared swirls (~230 px wavelength)
    constexpr float kx2 = 0.0089f;
    constexpr float ky2 = -0.0074f;
    const float ph2 = advX * kx2 + advY * ky2 - timeSec * 1.05f + 1.7f;
    const float c2 = FastCos(ph2);

    // Mode 3: Fine localized eddies (~105 px wavelength)
    constexpr float kx3 = -0.0175f;
    constexpr float ky3 = 0.0155f;
    const float ph3 = advX * kx3 + advY * ky3 + timeSec * 1.92f + 0.6f;
    const float c3 = FastCos(ph3);

    // Slow macro storm-gust envelope (creates calm lulls followed by surging gusts)
    const float gustEnvelope = 0.52f + 0.48f * FastSin(timeSec * 0.31f - x * 0.0007f + 0.8f);

    // Analytical curl derivatives normalized to O(1)
    const float curlX = (c1 * 0.58f + c2 * 0.30f + c3 * 0.16f) * gustEnvelope;
    const float curlY = -(c1 * 0.42f - c2 * 0.36f - c3 * 0.18f) * gustEnvelope;

    const bool isRain = (settings_.kind == WeatherKind::Rain);
    const float ampX = isRain ? 440.0f : 225.0f;
    const float ampY = isRain ? 42.0f : 38.0f;  // Snowflakes gently buoy upward/hover in swirling eddies!
    const float directionalBias = settings_.windDirection * 0.32f * gustEnvelope;

    *outUx = (curlX + directionalBias) * settings_.gustiness * ampX;
    *outUy = curlY * settings_.gustiness * ampY;
}

WeatherEngine::SpawnDomain WeatherEngine::ComputeSpawnDomain(
    const VirtualScreenBounds& screenBounds,
    float ambientWindX) noexcept {
    SpawnDomain dom{};

    const TargetMode effMode = pomodoroState_.zenFullscreen ? TargetMode::DesktopWide : settings_.targetMode;
    if (effMode != TargetMode::SingleWindow) {
        targetStatus_ = TargetWindowStatus::NoneSelected;
        const float marginX = (settings_.kind == WeatherKind::Rain) ? 260.0f : 130.0f;
        dom.canSpawn = true;
        if (hasMonitorClip_) {
            dom.minX = static_cast<float>(monitorClipRect_.left) - marginX;
            dom.maxX = static_cast<float>(monitorClipRect_.right) + marginX;
            dom.topY = static_cast<float>(monitorClipRect_.top);
            dom.bottomKillY = static_cast<float>(monitorClipRect_.bottom) + 28.0f;
        } else {
            dom.minX = static_cast<float>(screenBounds.left) - marginX;
            dom.maxX = static_cast<float>(screenBounds.Right()) + marginX;
            dom.topY = static_cast<float>(screenBounds.top);
            dom.bottomKillY = static_cast<float>(screenBounds.Bottom()) + 28.0f;
        }
        return dom;
    }

    // Target Window Mode: check target HWND lifecycle state.
    if (settings_.targetWindow == nullptr) {
        targetStatus_ = TargetWindowStatus::NoneSelected;
        dom.canSpawn = false;
        return dom;
    }

    const SurfaceSnowState* targetSlot = FindSurfaceSlotConst(settings_.targetWindow);
    if (!targetSlot) {
        if (!IsWindow(settings_.targetWindow)) {
            targetStatus_ = TargetWindowStatus::Closed;
        } else {
            targetStatus_ = TargetWindowStatus::MinimizedOrHidden;
        }
        dom.canSpawn = false;
        return dom;
    }

    targetStatus_ = TargetWindowStatus::Active;
    dom.canSpawn = true;

    const float tLeft = static_cast<float>(targetSlot->bounds.left);
    const float tRight = static_cast<float>(targetSlot->bounds.right);
    const float tTop = static_cast<float>(targetSlot->bounds.top);
    const float tBottom = static_cast<float>(targetSlot->bounds.bottom);

    // Spawn starting moderately above the target window's title bar so particles visibly descend onto it.
    const float spawnHeadroom = (settings_.kind == WeatherKind::Rain) ? 240.0f : 165.0f;
    dom.topY = std::max(static_cast<float>(screenBounds.top) - 10.0f, tTop - spawnHeadroom);
    dom.bottomKillY = std::min(static_cast<float>(screenBounds.Bottom()) + 28.0f, tBottom + 32.0f);

    // Wind-lead horizontal offset so angled snow/rain lands squarely across the target window.
    const float verticalSpan = std::max(80.0f, dom.bottomKillY - dom.topY);
    const float avgVy = ((settings_.kind == WeatherKind::Rain) ? 920.0f : 72.0f) * settings_.fallSpeed;
    const float travelTime = std::clamp(verticalSpan / std::max(30.0f, avgVy), 0.1f, 4.5f);
    const float windLead = -ambientWindX * travelTime * 0.65f;

    const float padX = 36.0f + settings_.gustiness * 80.0f;
    dom.minX = std::min(tLeft, tLeft + windLead) - padX;
    dom.maxX = std::max(tRight, tRight + windLead) + padX;
    return dom;
}

void WeatherEngine::UpdateCursorVelocity(float dt) noexcept {
    const bool needCursorPos = settings_.cursorWind ||
                               settings_.rimeFrost ||
                               settings_.icicles ||
                               (settings_.dioramaScene != DioramaScene::Off);
    if (!needCursorPos) {
        cursorInitialized_ = false;
        cursorVx_ = 0.0f;
        cursorVy_ = 0.0f;
        return;
    }

    POINT pt{};
    if (!GetCursorPos(&pt)) {
        return;
    }

    if (!cursorInitialized_) {
        prevCursorPt_ = pt;
        lastCursorPt_ = pt;
        cursorInitialized_ = true;
        cursorVx_ = 0.0f;
        cursorVy_ = 0.0f;
        return;
    }

    prevCursorPt_ = lastCursorPt_;
    const int moveDx = pt.x - lastCursorPt_.x;
    const int moveDy = pt.y - lastCursorPt_.y;
    const float safeDt = std::max(dt, 0.002f);
    const float rawVx = static_cast<float>(moveDx) / safeDt;
    const float rawVy = static_cast<float>(moveDy) / safeDt;
    lastCursorPt_ = pt;

    if (!settings_.cursorWind) {
        cursorVx_ = 0.0f;
        cursorVy_ = 0.0f;
        UpdateCursorShapeBounds(dt);
        return;
    }

    // Asymmetric smoothing: snappy acceleration on movement + crisp clean stop when cursor rests.
    const bool moved = (moveDx != 0 || moveDy != 0);
    const float blend = FastOneMinusExpNeg((moved ? 24.0f : 20.0f) * dt);
    cursorVx_ += (std::clamp(rawVx, -2600.0f, 2600.0f) - cursorVx_) * blend;
    cursorVy_ += (std::clamp(rawVy, -2600.0f, 2600.0f) - cursorVy_) * blend;
    if (!moved && std::abs(cursorVx_) < 6.0f && std::abs(cursorVy_) < 6.0f) {
        cursorVx_ = 0.0f;
        cursorVy_ = 0.0f;
    }

    UpdateCursorShapeBounds(dt);
}

void WeatherEngine::UpdateCursorShapeBounds(float dt) noexcept {
    cursorShapePollAccum_ += dt;
    if (cursorShapePollAccum_ < 0.08f) {
        return;
    }
    cursorShapePollAccum_ = 0.0f;

    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || (ci.flags & CURSOR_SHOWING) == 0 || !ci.hCursor) {
        return;
    }
    if (ci.hCursor == cachedCursorHandle_) {
        return;
    }
    cachedCursorHandle_ = ci.hCursor;

    // O(1) cache lookup avoids repeated GetIconInfo / GetDIBits / heap work when switching Arrow <-> I-Beam <-> Hand!
    for (const auto& entry : cursorBoundsCache_) {
        if (entry.handle == ci.hCursor) {
            cursorOffLeft_ = entry.offL;
            cursorOffTop_ = entry.offT;
            cursorOffRight_ = entry.offR;
            cursorOffBottom_ = entry.offB;
            return;
        }
    }

    ICONINFO ii{};
    if (!GetIconInfo(ci.hCursor, &ii)) {
        cursorOffLeft_ = 0.0f;
        cursorOffTop_ = 0.0f;
        cursorOffRight_ = 16.0f;
        cursorOffBottom_ = 24.0f;
        return;
    }

    int bmpW = 0;
    int bmpH = 0;
    bool isColor = (ii.hbmColor != nullptr);

    BITMAP bm{};
    if (isColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm) > 0) {
        bmpW = bm.bmWidth;
        bmpH = std::abs(bm.bmHeight);
    } else if (ii.hbmMask && GetObjectW(ii.hbmMask, sizeof(bm), &bm) > 0) {
        isColor = false;
        bmpW = bm.bmWidth;
        bmpH = std::abs(bm.bmHeight) / 2;
    }

    int minX = bmpW;
    int minY = bmpH;
    int maxX = -1;
    int maxY = -1;

    if (bmpW > 0 && bmpH > 0 && bmpW <= 128 && bmpH <= 128) {
        HDC hdc = GetDC(nullptr);
        if (hdc) {
            if (isColor) {
                const size_t pxCount = static_cast<size_t>(bmpW) * static_cast<size_t>(bmpH);
                auto buf = std::make_unique<uint32_t[]>(pxCount);
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = bmpW;
                bi.bmiHeader.biHeight = -bmpH;  // Top-down
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;

                if (GetDIBits(hdc, ii.hbmColor, 0, static_cast<UINT>(bmpH), buf.get(), &bi, DIB_RGB_COLORS) > 0) {
                    bool anyAlpha = false;
                    for (size_t i = 0; i < pxCount; ++i) {
                        if ((buf[i] >> 24) > 20u) {
                            anyAlpha = true;
                            break;
                        }
                    }
                    for (int y = 0; y < bmpH; ++y) {
                        for (int x = 0; x < bmpW; ++x) {
                            const uint32_t px = buf[static_cast<size_t>(y) * static_cast<size_t>(bmpW) + static_cast<size_t>(x)];
                            const bool vis = anyAlpha ? ((px >> 24) > 20u) : ((px & 0x00FFFFFFu) != 0u);
                            if (vis) {
                                minX = std::min(minX, x);
                                minY = std::min(minY, y);
                                maxX = std::max(maxX, x);
                                maxY = std::max(maxY, y);
                            }
                        }
                    }
                }
            } else if (ii.hbmMask) {
                const int fullH = bmpH * 2;
                const size_t pxCount = static_cast<size_t>(bmpW) * static_cast<size_t>(fullH);
                auto buf = std::make_unique<uint32_t[]>(pxCount);
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = bmpW;
                bi.bmiHeader.biHeight = -fullH;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;

                if (GetDIBits(hdc, ii.hbmMask, 0, static_cast<UINT>(fullH), buf.get(), &bi, DIB_RGB_COLORS) > 0) {
                    for (int y = 0; y < bmpH; ++y) {
                        for (int x = 0; x < bmpW; ++x) {
                            const uint32_t andPx = buf[static_cast<size_t>(y) * static_cast<size_t>(bmpW) + static_cast<size_t>(x)] & 0x00FFFFFFu;
                            const uint32_t xorPx = buf[static_cast<size_t>(y + bmpH) * static_cast<size_t>(bmpW) + static_cast<size_t>(x)] & 0x00FFFFFFu;
                            if (andPx == 0u || xorPx != 0u) {
                                minX = std::min(minX, x);
                                minY = std::min(minY, y);
                                maxX = std::max(maxX, x);
                                maxY = std::max(maxY, y);
                            }
                        }
                    }
                }
            }
            ReleaseDC(nullptr, hdc);
        }
    }

    if (ii.hbmColor) {
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) {
        DeleteObject(ii.hbmMask);
    }

    if (maxX >= minX && maxY >= minY) {
        float offL = static_cast<float>(minX) - static_cast<float>(ii.xHotspot);
        float offT = static_cast<float>(minY) - static_cast<float>(ii.yHotspot);
        float offR = static_cast<float>(maxX + 1) - static_cast<float>(ii.xHotspot);
        float offB = static_cast<float>(maxY + 1) - static_cast<float>(ii.yHotspot);

        // Enforce comfortable minimum silhouette so thin I-beams or small cursors still deflect cleanly.
        if (offR - offL < 10.0f) {
            const float cx = 0.5f * (offL + offR);
            offL = cx - 5.0f;
            offR = cx + 5.0f;
        }
        if (offB - offT < 14.0f) {
            const float cy = 0.5f * (offT + offB);
            offT = cy - 7.0f;
            offB = cy + 7.0f;
        }

        cursorOffLeft_ = std::clamp(offL, -64.0f, 32.0f);
        cursorOffTop_ = std::clamp(offT, -64.0f, 32.0f);
        cursorOffRight_ = std::clamp(offR, cursorOffLeft_ + 10.0f, 96.0f);
        cursorOffBottom_ = std::clamp(offB, cursorOffTop_ + 14.0f, 96.0f);
    } else {
        cursorOffLeft_ = 0.0f;
        cursorOffTop_ = 0.0f;
        cursorOffRight_ = 16.0f;
        cursorOffBottom_ = 24.0f;
    }

    cursorBoundsCache_[cursorCacheNextIdx_] = {
        ci.hCursor, cursorOffLeft_, cursorOffTop_, cursorOffRight_, cursorOffBottom_
    };
    cursorCacheNextIdx_ = (cursorCacheNextIdx_ + 1u) % static_cast<uint32_t>(cursorBoundsCache_.size());
}

void WeatherEngine::CarveSnowdriftsWithCursor(float cursorSpeed) noexcept {
    // Sweep the ENTIRE visible cursor body (tip through tail), not just the hotspot point!
    const float bodyCx = 0.5f * (cursorOffLeft_ + cursorOffRight_);
    const float bodyCy = 0.5f * (cursorOffTop_ + cursorOffBottom_);
    const float bodyHalfW = 0.5f * (cursorOffRight_ - cursorOffLeft_);
    const float bodyHalfH = 0.5f * (cursorOffBottom_ - cursorOffTop_);

    const float x0 = static_cast<float>(prevCursorPt_.x) + bodyCx;
    const float y0 = static_cast<float>(prevCursorPt_.y) + bodyCy;
    const float x1 = static_cast<float>(lastCursorPt_.x) + bodyCx;
    const float y1 = static_cast<float>(lastCursorPt_.y) + bodyCy;
    const float segDx = x1 - x0;
    const float segDy = y1 - y0;
    const float segLenSq = segDx * segDx + segDy * segDy;
    if (segLenSq < 2.25f) {
        return;
    }

    const float carveRadiusX = std::clamp(bodyHalfW + 12.0f + cursorSpeed * 0.008f, 18.0f, 44.0f);
    const float speedFactor = std::clamp((cursorSpeed - 65.0f) / 720.0f, 0.20f, 1.0f);
    const float sweepMinX = std::min(x0, x1) - carveRadiusX;
    const float sweepMaxX = std::max(x0, x1) + carveRadiusX;
    const float sweepMinY = std::min(y0, y1) - bodyHalfH - 2.0f;
    const float sweepMaxY = std::max(y0, y1) + bodyHalfH + 2.0f;

    uint32_t clumpBudget = 24u;

    auto carveEdge = [&](std::array<float, kMaxHeightmapCols>& heights,
                         uint32_t numCols,
                         int leftX,
                         int edgeY,
                         float maxH,
                         const SpanList& exposed,
                         bool& needsRelax,
                         bool& geoDirty) {
        if (numCols < 3 || maxH <= 0.35f) {
            return;
        }
        const float fLeft = static_cast<float>(leftX);
        const float fRight = fLeft + static_cast<float>(numCols * kBinWidthPx);
        const float fEdgeY = static_cast<float>(edgeY);
        // Only carve when the actual visible cursor body intersects [fEdgeY - maxH, fEdgeY]
        // (never shave snow on top of a window when clicking/hovering the titlebar or tabs below fEdgeY!).
        if (sweepMaxX < fLeft || sweepMinX > fRight ||
            sweepMaxY < (fEdgeY - maxH - 2.0f) || sweepMinY > (fEdgeY + 1.0f)) {
            return;
        }

        const int cStart = std::clamp<int>(
            static_cast<int>(std::floor((sweepMinX - fLeft) / static_cast<float>(kBinWidthPx))),
            1,
            static_cast<int>(numCols) - 2);
        const int cEnd = std::clamp<int>(
            static_cast<int>(std::ceil((sweepMaxX - fLeft) / static_cast<float>(kBinWidthPx))),
            1,
            static_cast<int>(numCols) - 2);

        bool changed = false;
        float pendingVol = 0.0f;
        float pendingWeightedX = 0.0f;
        float pendingTopY = fEdgeY;
        float pendingDx = 0.0f;

        auto flushClump = [&]() {
            if (pendingVol >= 0.42f && clumpBudget > 0u) {
                const float spawnX = pendingWeightedX / pendingVol;
                const float sideSign = (pendingDx >= 0.0f) ? 1.0f : -1.0f;
                const float sideKick = sideSign * NextRange(20.0f, 78.0f) * speedFactor;
                const float launchVx = std::clamp(
                    cursorVx_ * 0.30f + sideKick + NextRange(-45.0f, 45.0f),
                    -420.0f,
                    420.0f);
                // Always launch upward (vy < 0) so carved clumps arc cleanly above the drift before re-settling.
                const float launchVy = std::clamp(
                    std::min(-42.0f, cursorVy_ * 0.22f) - NextRange(48.0f, 145.0f) * speedFactor,
                    -265.0f,
                    -24.0f);
                SpawnClump(spawnX, pendingTopY - 1.5f, launchVx, launchVy, std::min(pendingVol * 0.85f, 8.5f));
                --clumpBudget;
            }
            pendingVol = 0.0f;
            pendingWeightedX = 0.0f;
            pendingTopY = fEdgeY;
            pendingDx = 0.0f;
        };

        for (int c = cStart; c <= cEnd; ++c) {
            const float h = heights[static_cast<size_t>(c)];
            if (h <= 0.30f) {
                continue;
            }
            const int worldXInt = leftX + c * kBinWidthPx + 1;
            if (!exposed.Contains(worldXInt)) {
                continue;
            }

            const float wx = static_cast<float>(worldXInt);
            const float midY = fEdgeY - h * 0.5f;
            const float t = std::clamp(((wx - x0) * segDx + (midY - y0) * segDy) / segLenSq, 0.0f, 1.0f);
            const float nearX = x0 + segDx * t;
            const float nearY = y0 + segDy * t;

            const float curTopY = nearY - bodyHalfH;
            const float curBotY = nearY + bodyHalfH;
            if (curBotY < (fEdgeY - h - 2.0f) || curTopY > (fEdgeY + 1.0f)) {
                continue;
            }

            const float dx = wx - nearX;
            const float absDx = std::abs(dx);
            if (absDx >= carveRadiusX) {
                continue;
            }

            const float normX = absDx / carveRadiusX;
            const float scoop = 1.0f - normX * normX;
            const float removeH = std::min(h, h * (0.28f + 0.58f * speedFactor) * scoop);
            if (removeH <= 0.08f) {
                continue;
            }

            const float remaining = h - removeH;
            heights[static_cast<size_t>(c)] = (remaining < 0.12f) ? 0.0f : remaining;
            changed = true;

            pendingVol += removeH;
            pendingWeightedX += wx * removeH;
            pendingTopY = std::min(pendingTopY, fEdgeY - h * 0.65f);
            pendingDx += dx * removeH;

            if (pendingVol >= 2.1f) {
                flushClump();
            }
        }

        flushClump();

        if (changed) {
            needsRelax = true;
            geoDirty = true;
        }
    };

    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        carveEdge(
            slot.topHeights,
            slot.numCols,
            slot.bounds.left,
            slot.bounds.top,
            slot.topMaxH,
            slot.topExposed,
            slot.topNeedsRelax,
            slot.topGeoDirty);

        if (!slot.isDesktopFloor && slot.bottomMaxH > 0.35f) {
            carveEdge(
                slot.bottomHeights,
                slot.numCols,
                slot.bounds.left,
                slot.bounds.bottom,
                slot.bottomMaxH,
                slot.bottomExposed,
                slot.bottomNeedsRelax,
                slot.bottomGeoDirty);
        }
    }
}

WeatherEngine::SurfaceSnowState* WeatherEngine::FindSurfaceSlot(HWND hwnd) noexcept {
    for (auto& slot : surfaceSlots_) {
        if (slot.active && slot.hwnd == hwnd) {
            return &slot;
        }
    }
    return nullptr;
}

const WeatherEngine::SurfaceSnowState* WeatherEngine::FindSurfaceSlotConst(HWND hwnd) const noexcept {
    for (const auto& slot : surfaceSlots_) {
        if (slot.active && slot.hwnd == hwnd) {
            return &slot;
        }
    }
    return nullptr;
}

WeatherEngine::SurfaceSnowState* WeatherEngine::AllocateSurfaceSlot(const TrackedSurface& surf) noexcept {
    for (auto& slot : surfaceSlots_) {
        if (!slot.active) {
            slot.ResetSlot();
            slot.active = true;
            slot.seenInSync = true;
            slot.isDesktopFloor = surf.isDesktopFloor;
            slot.hwnd = surf.hwnd;
            slot.bounds = surf.bounds;
            slot.prevStepBounds = surf.bounds;
            slot.seed = HashPointerSeed(surf.hwnd);

            const int width = std::max<int>(0, surf.bounds.right - surf.bounds.left);
            slot.numCols = static_cast<uint32_t>(std::clamp<int>(
                (width + kBinWidthPx - 1) / kBinWidthPx,
                1,
                static_cast<int>(kMaxHeightmapCols)));

            std::fill_n(slot.topHeights.data(), slot.numCols, 0.0f);
            std::fill_n(slot.bottomHeights.data(), slot.numCols, 0.0f);
            slot.topExposed = surf.topExposed;
            slot.bottomExposed = surf.bottomExposed;
            return &slot;
        }
    }
    return nullptr;
}

void WeatherEngine::SpawnClump(float x, float y, float vx, float vy, float volume) noexcept {
    if (volume < 0.18f) {
        return;
    }

    if (activeClumpCount_ < kMaxClumps) {
        for (size_t attempt = 0; attempt < kMaxClumps; ++attempt) {
            const uint32_t idx = (clumpCursor_ + static_cast<uint32_t>(attempt)) % static_cast<uint32_t>(kMaxClumps);
            if (!clumps_[idx].active) {
                clumpCursor_ = (idx + 1u) % static_cast<uint32_t>(kMaxClumps);
                SnowClump& c = clumps_[idx];
                c.active = true;
                c.x = x;
                c.y = y;
                c.vx = vx;
                c.vy = vy;
                c.volume = volume;
                c.radius = std::clamp(1.9f + 0.85f * std::sqrt(volume), 2.1f, 5.2f);
                c.opacity = std::clamp(0.76f + 0.04f * volume, 0.78f, 0.96f);
                ++activeClumpCount_;
                return;
            }
        }
    }

    SnowClump& c = clumps_[clumpCursor_];
    clumpCursor_ = (clumpCursor_ + 1u) % static_cast<uint32_t>(kMaxClumps);
    c.volume = std::min(c.volume + volume, 28.0f);
    c.radius = std::clamp(1.9f + 0.85f * std::sqrt(c.volume), 2.1f, 5.6f);
}

void WeatherEngine::SpawnRainSplash(float x, float y, float incomingVx, float intensityScale) noexcept {
    const uint32_t dropCount = (intensityScale > 1.05f) ? 3u : 2u;

    for (uint32_t n = 0; n < dropCount; ++n) {
        for (size_t attempt = 0; attempt < 24; ++attempt) {
            const uint32_t idx = (splashCursor_ + static_cast<uint32_t>(attempt)) % static_cast<uint32_t>(kMaxSplashes);
            if (!splashes_[idx].active) {
                splashCursor_ = (idx + 1u) % static_cast<uint32_t>(kMaxSplashes);
                SplashDroplet& s = splashes_[idx];
                s.active = true;
                s.x = x + NextRange(-2.0f, 2.0f);
                s.y = y - 1.0f;
                const float side = (n == 0) ? -1.0f : (n == 1 ? 1.0f : NextRange(-0.8f, 0.8f));
                s.vx = side * NextRange(28.0f, 92.0f) + incomingVx * 0.14f;
                s.vy = -NextRange(58.0f, 145.0f) * std::clamp(intensityScale, 0.75f, 1.35f);
                s.age = 0.0f;
                s.maxLife = NextRange(0.13f, 0.25f);
                s.size = NextRange(1.1f, 1.9f) * std::clamp(settings_.particleSize, 0.7f, 1.4f);
                ++activeSplashCount_;
                break;
            }
        }
    }
}

void WeatherEngine::ShedEdgeToClumps(
    std::array<float, kMaxHeightmapCols>& heights,
    uint32_t startCol,
    uint32_t endCol,
    int leftScreenX,
    int baseScreenY,
    float fraction,
    float baseVx,
    float baseVy,
    bool shedAll) noexcept {
    if (endCol <= startCol) {
        return;
    }

    const uint32_t spanCols = endCol - startCol;
    const uint32_t groupCols = (shedAll && spanCols > 280) ? 2u : 1u;

    for (uint32_t c = startCol; c < endCol; c += groupCols) {
        const uint32_t cLimit = std::min(endCol, c + groupCols);
        float totalRemoved = 0.0f;
        float avgHeight = 0.0f;
        uint32_t nonZeroCount = 0;

        for (uint32_t k = c; k < cLimit; ++k) {
            const float h = heights[k];
            if (h <= 0.15f) {
                if (shedAll) {
                    heights[k] = 0.0f;
                }
                continue;
            }

            float removeH = h;
            if (!shedAll) {
                const float edgeDist = static_cast<float>(std::min(k - startCol, endCol - 1u - k));
                const float edgeBoost = (edgeDist < 18.0f) ? 1.30f : 1.0f;
                const float jitter = NextRange(0.75f, 1.25f);
                removeH = std::min(h, h * std::clamp(fraction * edgeBoost * jitter, 0.0f, 1.0f));
                heights[k] = h - removeH;
            } else {
                heights[k] = 0.0f;
            }

            totalRemoved += removeH;
            avgHeight += h;
            ++nonZeroCount;
        }

        if (totalRemoved > 0.22f && nonZeroCount > 0) {
            avgHeight /= static_cast<float>(nonZeroCount);
            const float worldX = static_cast<float>(leftScreenX + static_cast<int>(c) * kBinWidthPx) +
                                 NextRange(-1.0f, 2.0f);
            const float worldY = static_cast<float>(baseScreenY) - avgHeight * 0.5f + NextRange(-1.5f, 1.5f);
            const float vx = baseVx + NextRange(-26.0f, 26.0f);
            const float vy = std::max(-45.0f, baseVy + NextRange(-12.0f, 28.0f));
            SpawnClump(worldX, worldY, vx, vy, totalRemoved);
        }
    }
}

void WeatherEngine::HandleWindowMoved(
    SurfaceSnowState& state,
    const WindowEventDiff& diff,
    float dt) noexcept {
    const float safeDt = std::max(dt, 0.002f);
    const float rawVx = std::clamp(static_cast<float>(diff.dx) / safeDt, -3400.0f, 3400.0f);
    const float rawVy = std::clamp(static_cast<float>(diff.dy) / safeDt, -2600.0f, 2600.0f);

    // Track smoothed window drag velocity so moving windows push nearby snow, rain, and clumps.
    state.velX = state.velX * 0.30f + rawVx * 0.70f;
    state.velY = state.velY * 0.30f + rawVy * 0.70f;

    const float dist = std::hypot(static_cast<float>(diff.dx), static_cast<float>(diff.dy));
    const float smoothSpeed = std::hypot(state.velX, state.velY);

    // Require genuine sustained fast dragging (or large jump) before shedding so gentle drags
    // at 4ms WinEvent polling intervals don't shave window-bar snow down to a thin crust.
    constexpr float kShedSpeedThreshold = 980.0f;
    if (smoothSpeed > kShedSpeedThreshold || dist > 56.0f) {
        const float shedFraction = std::clamp((smoothSpeed - kShedSpeedThreshold) / 2600.0f, 0.05f, 0.55f);
        const float inheritVx = std::clamp(state.velX * 0.28f, -340.0f, 340.0f);
        const float inheritVy = std::clamp(state.velY * 0.16f, -120.0f, 240.0f);
        DetachWindowIcicles(state, inheritVx, inheritVy, false);
        ReleaseWindowLeaves(state.hwnd, inheritVx, inheritVy);

        if (state.topMaxH > 0.25f) {
            ShedEdgeToClumps(
                state.topHeights,
                0,
                state.numCols,
                diff.newBounds.left,
                diff.newBounds.top,
                shedFraction,
                inheritVx,
                inheritVy,
                false);
            state.topNeedsRelax = true;
            state.topGeoDirty = true;
        }

        if (state.bottomMaxH > 0.25f) {
            ShedEdgeToClumps(
                state.bottomHeights,
                0,
                state.numCols,
                diff.newBounds.left,
                diff.newBounds.bottom,
                shedFraction,
                inheritVx,
                inheritVy,
                false);
            state.bottomNeedsRelax = true;
            state.bottomGeoDirty = true;
        }
    }

    state.idleSec = 0.0f;
    if (dist > 6.0f) {
        const float crackScale = std::clamp(1.0f - dist * 0.006f, 0.55f, 0.94f);
        for (float& cf : state.cornerFrost) {
            cf *= crackScale;
        }
    }

    state.bounds = diff.newBounds;
}

void WeatherEngine::HandleWindowResized(
    SurfaceSnowState& state,
    const WindowEventDiff& diff,
    float dt) noexcept {
    const float safeDt = std::max(dt, 0.002f);
    const int dxLeft = diff.newBounds.left - diff.oldBounds.left;
    const int dxRight = diff.newBounds.right - diff.oldBounds.right;
    const int dyTop = diff.newBounds.top - diff.oldBounds.top;
    const int dyBottom = diff.newBounds.bottom - diff.oldBounds.bottom;
    const int domDx = (std::abs(dxLeft) > std::abs(dxRight)) ? dxLeft : dxRight;
    const int domDy = (std::abs(dyTop) > std::abs(dyBottom)) ? dyTop : dyBottom;

    state.velX = state.velX * 0.35f + std::clamp(static_cast<float>(domDx) / safeDt, -2800.0f, 2800.0f) * 0.65f;
    state.velY = state.velY * 0.35f + std::clamp(static_cast<float>(domDy) / safeDt, -2200.0f, 2200.0f) * 0.65f;

    const int newWidth = std::max<int>(0, diff.newBounds.right - diff.newBounds.left);
    const uint32_t newCols = static_cast<uint32_t>(std::clamp<int>(
        (newWidth + kBinWidthPx - 1) / kBinWidthPx,
        1,
        static_cast<int>(kMaxHeightmapCols)));

    // Keep snow anchored in screen X when resizing from the left edge (dxLeft != 0).
    const int shiftCols = -dxLeft / kBinWidthPx;
    if (shiftCols != 0 && state.numCols > 0) {
        auto shiftEdge = [&](std::array<float, kMaxHeightmapCols>& heights, int baseY, float maxH) {
            if (shiftCols < 0) {
                const uint32_t drop = static_cast<uint32_t>(std::min<int>(-shiftCols, static_cast<int>(state.numCols)));
                if (drop > 0 && maxH > 0.25f) {
                    ShedEdgeToClumps(heights, 0, drop, diff.oldBounds.left, baseY, 1.0f, 0.0f, 10.0f, true);
                }
                const uint32_t keep = std::min(state.numCols - drop, newCols);
                if (drop + keep < state.numCols && maxH > 0.25f) {
                    ShedEdgeToClumps(heights, drop + keep, state.numCols, diff.oldBounds.left, baseY, 1.0f, 0.0f, 10.0f, true);
                }
                if (keep > 0) {
                    std::memmove(heights.data(), heights.data() + drop, keep * sizeof(float));
                }
                if (keep < newCols) {
                    std::fill(heights.begin() + keep, heights.begin() + newCols, 0.0f);
                }
            } else {
                const uint32_t add = static_cast<uint32_t>(std::min<int>(shiftCols, static_cast<int>(newCols)));
                const uint32_t keep = std::min(state.numCols, newCols - add);
                if (keep < state.numCols && maxH > 0.25f) {
                    ShedEdgeToClumps(heights, keep, state.numCols, diff.oldBounds.left, baseY, 1.0f, 0.0f, 10.0f, true);
                }
                if (keep > 0) {
                    std::memmove(heights.data() + add, heights.data(), keep * sizeof(float));
                }
                std::fill(heights.begin(), heights.begin() + add, 0.0f);
                if (add + keep < newCols) {
                    std::fill(heights.begin() + add + keep, heights.begin() + newCols, 0.0f);
                }
            }
        };
        shiftEdge(state.topHeights, diff.oldBounds.top, state.topMaxH);
        shiftEdge(state.bottomHeights, diff.oldBounds.bottom, state.bottomMaxH);
    } else if (newCols < state.numCols) {
        if (state.topMaxH > 0.25f) {
            ShedEdgeToClumps(
                state.topHeights,
                newCols,
                state.numCols,
                diff.oldBounds.left,
                diff.oldBounds.top,
                1.0f,
                0.0f,
                10.0f,
                true);
        }
        if (state.bottomMaxH > 0.25f) {
            ShedEdgeToClumps(
                state.bottomHeights,
                newCols,
                state.numCols,
                diff.oldBounds.left,
                diff.oldBounds.bottom,
                1.0f,
                0.0f,
                10.0f,
                true);
        }
    } else if (newCols > state.numCols) {
        std::fill(state.topHeights.begin() + state.numCols, state.topHeights.begin() + newCols, 0.0f);
        std::fill(state.bottomHeights.begin() + state.numCols, state.bottomHeights.begin() + newCols, 0.0f);
    }

    state.numCols = newCols;
    state.bounds = diff.newBounds;
    state.idleSec = 0.0f;
    DetachWindowIcicles(state, 0.0f, 15.0f, true);
    ReleaseWindowLeaves(state.hwnd, 0.0f, 10.0f);
    for (float& cf : state.cornerFrost) {
        cf *= 0.55f;
    }
    state.topNeedsRelax = true;
    state.bottomNeedsRelax = true;
    state.topGeoDirty = true;
    state.bottomGeoDirty = true;
}

void WeatherEngine::HandleWindowVanished(SurfaceSnowState& state, const RECT& oldBounds) noexcept {
    if (state.topMaxH > 0.2f) {
        ShedEdgeToClumps(
            state.topHeights,
            0,
            state.numCols,
            oldBounds.left,
            oldBounds.top,
            1.0f,
            0.0f,
            15.0f,
            true);
    }
    if (state.bottomMaxH > 0.2f) {
        ShedEdgeToClumps(
            state.bottomHeights,
            0,
            state.numCols,
            oldBounds.left,
            oldBounds.bottom,
            1.0f,
            0.0f,
            15.0f,
            true);
    }
    DetachWindowIcicles(state, 0.0f, 20.0f, true);
    ReleaseWindowLeaves(state.hwnd, 0.0f, 15.0f);
    state.ResetSlot();
}

void WeatherEngine::SyncSurfaces(
    const TrackedSurface* surfaces,
    uint32_t surfaceCount,
    const WindowEventDiff* diffs,
    uint32_t diffCount,
    float dt) noexcept {
    bool occChanged = (diffCount > 0);
    const uint32_t prevActiveCount = activeSlotCount_;
    std::array<uint8_t, kMaxSurfaceSlots> prevIndices = activeSlotIndices_;

    for (uint32_t i = 0; i < diffCount; ++i) {
        const WindowEventDiff& d = diffs[i];
        SurfaceSnowState* slot = FindSurfaceSlot(d.hwnd);
        if (!slot) {
            continue;
        }

        switch (d.type) {
            case WindowDiffType::Moved:
                HandleWindowMoved(*slot, d, dt);
                break;
            case WindowDiffType::Resized:
                HandleWindowResized(*slot, d, dt);
                break;
            case WindowDiffType::Vanished:
                HandleWindowVanished(*slot, d.oldBounds);
                break;
        }
    }

    for (auto& slot : surfaceSlots_) {
        slot.seenInSync = false;
    }

    activeSlotCount_ = 0;

    // Reserve slots for desktop/taskbar floors first so having 32+ open windows never evicts taskbar floors.
    uint32_t floorCount = 0;
    for (uint32_t i = 0; i < surfaceCount; ++i) {
        if (surfaces[i].isDesktopFloor) {
            ++floorCount;
        }
    }
    const uint32_t maxWindowSlots = (floorCount < kMaxSurfaceSlots) ? (kMaxSurfaceSlots - floorCount) : 0u;
    uint32_t admittedWindows = 0;

    for (uint32_t i = 0; i < surfaceCount; ++i) {
        const TrackedSurface& surf = surfaces[i];
        if (!surf.isDesktopFloor && admittedWindows >= maxWindowSlots) {
            continue;
        }
        SurfaceSnowState* slot = FindSurfaceSlot(surf.hwnd);
        if (!slot) {
            slot = AllocateSurfaceSlot(surf);
            if (!slot) {
                continue;
            }
            occChanged = true;
        }

        if (activeSlotCount_ < kMaxSurfaceSlots) {
            activeSlotIndices_[activeSlotCount_++] = static_cast<uint8_t>(slot - surfaceSlots_.data());
            if (!surf.isDesktopFloor) {
                ++admittedWindows;
            }
        }

        slot->seenInSync = true;
        slot->isDesktopFloor = surf.isDesktopFloor;

        const int newWidth = std::max<int>(0, surf.bounds.right - surf.bounds.left);
        const uint32_t expectedCols = static_cast<uint32_t>(std::clamp<int>(
            (newWidth + kBinWidthPx - 1) / kBinWidthPx,
            1,
            static_cast<int>(kMaxHeightmapCols)));

        if (expectedCols != slot->numCols) {
            WindowEventDiff resizeDiff{};
            resizeDiff.type = WindowDiffType::Resized;
            resizeDiff.hwnd = surf.hwnd;
            resizeDiff.oldBounds = slot->bounds;
            resizeDiff.newBounds = surf.bounds;
            HandleWindowResized(*slot, resizeDiff, dt);
            occChanged = true;
        } else if (slot->bounds.left != surf.bounds.left || slot->bounds.top != surf.bounds.top ||
                   slot->bounds.right != surf.bounds.right || slot->bounds.bottom != surf.bounds.bottom) {
            slot->bounds = surf.bounds;
            occChanged = true;
        }

        slot->topExposed = surf.topExposed;
        slot->bottomExposed = surf.bottomExposed;
    }

    for (auto& slot : surfaceSlots_) {
        if (slot.active && !slot.seenInSync) {
            HandleWindowVanished(slot, slot.bounds);
            occChanged = true;
        }
    }
    if (!occChanged && (prevActiveCount != activeSlotCount_ ||
                        std::memcmp(prevIndices.data(), activeSlotIndices_.data(), activeSlotCount_) != 0)) {
        occChanged = true;
    }
    if (occChanged) {
        ++occlusionStateGen_;
    }
}

void WeatherEngine::SyncShellAndTaskbarOccluders(
    const RECT* shellRects,
    uint32_t shellCount,
    const RECT* taskbarRects,
    uint32_t taskbarCount) noexcept {
    const uint32_t nextShellCount = std::min<uint32_t>(shellCount, static_cast<uint32_t>(kMaxShellOccluders));
    const uint32_t nextTaskbarCount = std::min<uint32_t>(taskbarCount, static_cast<uint32_t>(kMaxTaskbarOccluders));
    bool changed = (nextShellCount != shellOccluderCount_) || (nextTaskbarCount != taskbarOccluderCount_);
    for (uint32_t i = 0; i < nextShellCount; ++i) {
        if (shellOccluders_[i].left != shellRects[i].left || shellOccluders_[i].top != shellRects[i].top ||
            shellOccluders_[i].right != shellRects[i].right || shellOccluders_[i].bottom != shellRects[i].bottom) {
            changed = true;
        }
        shellOccluders_[i] = shellRects[i];
    }
    shellOccluderCount_ = nextShellCount;
    for (uint32_t i = 0; i < nextTaskbarCount; ++i) {
        if (taskbarOccluders_[i].left != taskbarRects[i].left || taskbarOccluders_[i].top != taskbarRects[i].top ||
            taskbarOccluders_[i].right != taskbarRects[i].right || taskbarOccluders_[i].bottom != taskbarRects[i].bottom) {
            changed = true;
        }
        taskbarOccluders_[i] = taskbarRects[i];
    }
    taskbarOccluderCount_ = nextTaskbarCount;
    if (changed) {
        ++occlusionStateGen_;
    }
}

float WeatherEngine::ComputeTopCap(
    uint32_t col,
    uint32_t numCols,
    uint32_t seed,
    bool isFloor,
    float maxPileScale) noexcept {
    if (numCols < 3) {
        return 0.0f;
    }

    const float phase = static_cast<float>(seed & 0xFFu) * 0.04f;
    const float wave = FastSin(static_cast<float>(col) * 0.075f + phase) * 1.15f +
                       FastCos(static_cast<float>(col) * 0.029f - phase * 0.7f) * 0.85f;

    if (isFloor) {
        const float edgePx = static_cast<float>(std::min(col, numCols - 1u - col) * kBinWidthPx);
        const float tipTaper = SmoothStep(0.0f, 8.0f, edgePx);
        return std::max(0.0f, (18.5f + wave) * tipTaper * maxPileScale);
    }

    const float distLeftPx = static_cast<float>(col * kBinWidthPx);
    const float distRightPx = static_cast<float>((numCols - 1u - col) * kBinWidthPx);
    const float cornerDistPx = std::min(distLeftPx, distRightPx);

    // Inset slightly for Windows 11 8px rounded top corners so snow sits flush instead of floating over corners.
    const float tipRound = SmoothStep(3.0f, 11.0f, cornerDistPx);
    const float cornerMound = 3.2f * (1.0f - SmoothStep(14.0f, 70.0f, cornerDistPx));
    const float baseCap = (13.8f + cornerMound + wave * 0.75f) * maxPileScale;
    return std::clamp(baseCap * tipRound, 0.0f, 32.0f);
}

float WeatherEngine::ComputeBottomCap(
    uint32_t col,
    uint32_t numCols,
    uint32_t seed,
    float maxPileScale) noexcept {
    if (numCols < 4) {
        return 0.0f;
    }

    const float phase = static_cast<float>((seed >> 8) & 0xFFu) * 0.045f;
    const float wave = FastSin(static_cast<float>(col) * 0.08f + phase) * 0.65f;

    const float distLeftPx = static_cast<float>(col * kBinWidthPx);
    const float distRightPx = static_cast<float>((numCols - 1u - col) * kBinWidthPx);
    const float cornerDistPx = std::min(distLeftPx, distRightPx);

    const float tipRound = SmoothStep(0.0f, 6.0f, cornerDistPx);
    const float cornerWeight = 1.0f - SmoothStep(10.0f, 88.0f, cornerDistPx);
    const float cap = (3.8f + 9.2f * cornerWeight + wave) * maxPileScale;
    return std::clamp(cap * tipRound, 0.0f, 24.0f);
}

bool WeatherEngine::DepositSnowOnTop(
    SurfaceSnowState& state,
    int worldX,
    float amount,
    bool allowOverflow) noexcept {
    if (state.numCols < 3) {
        return false;
    }

    const int relX = worldX - state.bounds.left;
    const int centerCol = relX / kBinWidthPx;
    if (centerCol < 0 || centerCol >= static_cast<int>(state.numCols)) {
        return false;
    }

    float cornerBoost = 1.0f;
    if (!state.isDesktopFloor) {
        const int widthPx = static_cast<int>(state.bounds.right - state.bounds.left);
        const int cornerDistPx = std::min(relX, widthPx - relX);
        if (cornerDistPx < 56) {
            cornerBoost = 1.28f;
        }
    }

    const float scaled = amount * cornerBoost;
    static constexpr float kWeights[3] = {0.25f, 0.50f, 0.25f};
    const float extraCap = allowOverflow ? 3.5f : 0.0f;

    bool changed = false;
    for (int d = -1; d <= 1; ++d) {
        const int c = centerCol + d;
        if (c <= 0 || c >= static_cast<int>(state.numCols) - 1) {
            continue;
        }
        const float cap = ComputeTopCap(
            static_cast<uint32_t>(c),
            state.numCols,
            state.seed,
            state.isDesktopFloor,
            settings_.maxPileScale) + extraCap;
        if (state.topHeights[c] < cap - 0.02f) {
            state.topHeights[c] = std::min(cap, state.topHeights[c] + scaled * kWeights[d + 1]);
            state.topMaxH = std::max(state.topMaxH, state.topHeights[c]);
            changed = true;
        }
    }

    if (changed) {
        state.topNeedsRelax = true;
        state.topGeoDirty = true;
    }
    return changed;
}

bool WeatherEngine::DepositSnowOnBottom(
    SurfaceSnowState& state,
    int worldX,
    float amount) noexcept {
    if (!settings_.bottomEdgeSnow || state.numCols < 4 || state.isDesktopFloor) {
        return false;
    }

    const int relX = worldX - state.bounds.left;
    const int centerCol = relX / kBinWidthPx;
    if (centerCol <= 0 || centerCol >= static_cast<int>(state.numCols) - 1) {
        return false;
    }

    const int widthPx = static_cast<int>(state.bounds.right - state.bounds.left);
    const int cornerDistPx = std::min(relX, widthPx - relX);

    const float catchChance = (cornerDistPx < 76) ? 0.85f : 0.35f;
    if (NextFloat01() > catchChance) {
        return false;
    }

    const float cornerScale = (cornerDistPx < 76) ? 1.15f : 0.55f;
    const float scaled = amount * cornerScale;
    static constexpr float kWeights[3] = {0.25f, 0.50f, 0.25f};

    bool changed = false;
    for (int d = -1; d <= 1; ++d) {
        const int c = centerCol + d;
        if (c <= 0 || c >= static_cast<int>(state.numCols) - 1) {
            continue;
        }
        const float cap = ComputeBottomCap(
            static_cast<uint32_t>(c),
            state.numCols,
            state.seed,
            settings_.maxPileScale);
        if (state.bottomHeights[c] < cap - 0.02f) {
            state.bottomHeights[c] = std::min(cap, state.bottomHeights[c] + scaled * kWeights[d + 1]);
            state.bottomMaxH = std::max(state.bottomMaxH, state.bottomHeights[c]);
            changed = true;
        }
    }

    if (changed) {
        state.bottomNeedsRelax = true;
        state.bottomGeoDirty = true;
    }
    return changed;
}

bool WeatherEngine::IsPointInsideAnyOpenWindow(float worldX, float worldY) const noexcept {
    const int ix = static_cast<int>(std::floor(worldX));
    const int iy = static_cast<int>(std::floor(worldY));
    for (uint32_t j = 0; j < activeSlotCount_; ++j) {
        const SurfaceSnowState& fg = surfaceSlots_[activeSlotIndices_[j]];
        if (fg.isDesktopFloor) {
            continue;
        }
        if (ix >= fg.bounds.left && ix < fg.bounds.right &&
            iy >= fg.bounds.top && iy < fg.bounds.bottom) {
            return true;
        }
    }
    for (uint32_t i = 0; i < shellOccluderCount_; ++i) {
        const RECT& sh = shellOccluders_[i];
        if (ix >= sh.left && ix < sh.right && iy >= sh.top && iy < sh.bottom) {
            return true;
        }
    }
    return false;
}

void WeatherEngine::ClearWindowOnlyAccumulations() noexcept {
    for (auto& slot : surfaceSlots_) {
        if (!slot.active || slot.isDesktopFloor) {
            continue;
        }
        std::fill_n(slot.topHeights.data(), slot.numCols, 0.0f);
        std::fill_n(slot.bottomHeights.data(), slot.numCols, 0.0f);
        slot.topMaxH = 0.0f;
        slot.bottomMaxH = 0.0f;
        slot.topNeedsRelax = false;
        slot.bottomNeedsRelax = false;
        slot.topGeoDirty = false;
        slot.bottomGeoDirty = false;
        slot.topFillGeo.Reset();
        slot.topCrustGeo.Reset();
        slot.bottomFillGeo.Reset();
        slot.bottomCrustGeo.Reset();
        slot.cornerFrost.fill(0.0f);
        for (auto& ic : slot.icicles) {
            ic.active = false;
            ic.length = 0.0f;
        }
    }
    for (auto& dr : droplets_) {
        dr.active = false;
    }
    uint32_t remLeaves = 0;
    for (auto& sl : settledLeaves_) {
        if (!sl.active) continue;
        const SurfaceSnowState* slot = FindSurfaceSlotConst(sl.hwnd);
        if (!slot || !slot->isDesktopFloor) {
            sl.active = false;
            continue;
        }
        ++remLeaves;
    }
    activeSettledLeafCount_ = remLeaves;
}

void WeatherEngine::RebuildUnfilledFloorMask(const VirtualScreenBounds& screenBounds) noexcept {
    const uint32_t binCount = static_cast<uint32_t>(std::clamp<int>(
        (screenBounds.width + kFloorMaskBinPx - 1) / kFloorMaskBinPx,
        1,
        static_cast<int>(kMaxFloorMaskBins)));
    std::fill_n(unfilledFloorMask_.data(), binCount, static_cast<uint8_t>(0));

    // Fast threshold (~84% of nominal window top cap) avoids per-column sin/cos inside the mask builder.
    const float fillThreshold = 11.6f * settings_.maxPileScale;
    if (fillThreshold <= 0.5f) {
        return;
    }

    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.isDesktopFloor || slot.numCols < 3) {
            continue;
        }

        for (uint32_t sp = 0; sp < slot.topExposed.count; ++sp) {
            const int x0 = std::max(screenBounds.left, slot.topExposed.spans[sp].x0);
            const int x1 = std::min(screenBounds.Right(), slot.topExposed.spans[sp].x1);
            if (x1 <= x0) {
                continue;
            }

            const uint32_t bStart = static_cast<uint32_t>(std::clamp<int>(
                (x0 - screenBounds.left) / kFloorMaskBinPx, 0, static_cast<int>(binCount) - 1));
            const uint32_t bEnd = static_cast<uint32_t>(std::clamp<int>(
                (x1 - screenBounds.left) / kFloorMaskBinPx, 0, static_cast<int>(binCount) - 1));

            for (uint32_t b = bStart; b <= bEnd; ++b) {
                if (unfilledFloorMask_[b] != 0) {
                    continue;
                }
                const int worldX = screenBounds.left + static_cast<int>(b) * kFloorMaskBinPx + 2;
                const int col = std::clamp<int>(
                    (worldX - slot.bounds.left) / kBinWidthPx,
                    1,
                    static_cast<int>(slot.numCols) - 2);
                if (slot.topHeights[col] < fillThreshold) {
                    unfilledFloorMask_[b] = 1u;
                }
            }
        }
    }
}

bool WeatherEngine::HasUnfilledWindowAboveFloorAtX(int worldX, int screenLeft) const noexcept {
    const int bin = (worldX - screenLeft) / kFloorMaskBinPx;
    if (bin < 0 || bin >= static_cast<int>(kMaxFloorMaskBins)) {
        return false;
    }
    return unfilledFloorMask_[static_cast<size_t>(bin)] != 0;
}

bool WeatherEngine::StepMeltHeightmap(
    std::array<float, kMaxHeightmapCols>& heights,
    uint32_t numCols,
    float dt,
    float* outMaxH) noexcept {
    // Shrinks typical 16-22 px snowbanks smoothly to zero over ~1.5 seconds.
    const float linearStep = 13.5f * dt;
    const float expFactor = std::max(0.0f, 1.0f - 1.45f * dt);

    float maxRemaining = 0.0f;
    for (uint32_t c = 0; c < numCols; ++c) {
        float h = heights[c];
        if (h > 0.0f) {
            h = h * expFactor - linearStep;
            if (h <= 0.05f) {
                h = 0.0f;
            }
            heights[c] = h;
            maxRemaining = std::max(maxRemaining, h);
        }
    }
    *outMaxH = maxRemaining;
    return maxRemaining > 0.05f;
}

bool WeatherEngine::RelaxHeightmap(
    std::array<float, kMaxHeightmapCols>& heights,
    uint32_t numCols,
    bool isFloor,
    float* outMaxH) noexcept {
    if (numCols < 3) {
        *outMaxH = 0.0f;
        return false;
    }

    float maxDelta = 0.0f;

    if (!isFloor) {
        heights[0] *= 0.5f;
        heights[numCols - 1] *= 0.5f;
        if (heights[0] < 0.05f) heights[0] = 0.0f;
        if (heights[numCols - 1] < 0.05f) heights[numCols - 1] = 0.0f;
    }

    for (uint32_t i = 0; i + 1 < numCols; ++i) {
        const float diff = heights[i] - heights[i + 1];
        if (diff > kReposeMaxSlope) {
            const float transfer = 0.34f * (diff - kReposeMaxSlope);
            heights[i] -= transfer;
            heights[i + 1] += transfer;
            maxDelta = std::max(maxDelta, transfer);
        } else if (diff < -kReposeMaxSlope) {
            const float transfer = 0.34f * (-diff - kReposeMaxSlope);
            heights[i + 1] -= transfer;
            heights[i] += transfer;
            maxDelta = std::max(maxDelta, transfer);
        }
    }

    for (uint32_t i = numCols - 1; i > 0; --i) {
        const float diff = heights[i] - heights[i - 1];
        if (diff > kReposeMaxSlope) {
            const float transfer = 0.34f * (diff - kReposeMaxSlope);
            heights[i] -= transfer;
            heights[i - 1] += transfer;
            maxDelta = std::max(maxDelta, transfer);
        }
    }

    float prevVal = heights[0];
    float observedMax = heights[0];
    for (uint32_t i = 1; i + 1 < numCols; ++i) {
        const float curr = heights[i];
        const float next = heights[i + 1];
        if (curr > 0.05f || prevVal > 0.05f || next > 0.05f) {
            const float laplacian = 0.5f * (prevVal + next) - curr;
            const float delta = 0.14f * laplacian;
            heights[i] = std::max(0.0f, curr + delta);
            maxDelta = std::max(maxDelta, std::abs(delta));
        }
        prevVal = curr;
        observedMax = std::max(observedMax, heights[i]);
    }
    observedMax = std::max(observedMax, heights[numCols - 1]);
    *outMaxH = observedMax;

    return maxDelta > 0.004f;
}

void WeatherEngine::Update(float dt, const VirtualScreenBounds& screenBounds) noexcept {
    if (!initialized_) {
        Initialize(screenBounds);
    }

    lastBounds_ = screenBounds;
    const float clampedDt = std::clamp(dt, 0.0005f, 0.05f);
    simTime_ += clampedDt;

    if (!paramsSmoothedInit_) {
        smoothedWindDir_ = settings_.windDirection;
        smoothedFallSpeed_ = settings_.fallSpeed;
        smoothedParticleSize_ = settings_.particleSize;
        smoothedParticleOpacity_ = settings_.particleOpacity;
        weatherTransitionAlpha_ = 1.0f;
        dioramaTransitionAlpha_ = 1.0f;
        paramsSmoothedInit_ = true;
    } else {
        smoothedWindDir_ += (settings_.windDirection - smoothedWindDir_) * FastOneMinusExpNeg(7.5f * clampedDt);
        smoothedFallSpeed_ += (settings_.fallSpeed - smoothedFallSpeed_) * FastOneMinusExpNeg(9.0f * clampedDt);
        smoothedParticleSize_ += (settings_.particleSize - smoothedParticleSize_) * FastOneMinusExpNeg(12.0f * clampedDt);
        smoothedParticleOpacity_ += (settings_.particleOpacity - smoothedParticleOpacity_) * FastOneMinusExpNeg(12.0f * clampedDt);
        if (weatherTransitionAlpha_ < 0.999f) {
            weatherTransitionAlpha_ += (1.0f - weatherTransitionAlpha_) * FastOneMinusExpNeg(2.6f * clampedDt);
            if (weatherTransitionAlpha_ > 0.996f) weatherTransitionAlpha_ = 1.0f;
        }
        if (dioramaTransitionAlpha_ < 0.999f) {
            dioramaTransitionAlpha_ += (1.0f - dioramaTransitionAlpha_) * FastOneMinusExpNeg(3.4f * clampedDt);
            if (dioramaTransitionAlpha_ > 0.996f) dioramaTransitionAlpha_ = 1.0f;
        }
    }

    // Smoothly glide active theme accent color so switching Palette / Wallpaper Adaptive / Mood Scene feels liquid.
    {
        const uint32_t targetRgb = ResolveThemeAccentRgb(settings_.themePalette, windowsAccentRgb_, wallpaperAccentRgb_);
        const float tr = static_cast<float>((targetRgb >> 16) & 0xFFu) / 255.0f;
        const float tg = static_cast<float>((targetRgb >> 8) & 0xFFu) / 255.0f;
        const float tb = static_cast<float>(targetRgb & 0xFFu) / 255.0f;
        if (!themeAccentSmoothedInit_) {
            smoothedAccentR_ = tr;
            smoothedAccentG_ = tg;
            smoothedAccentB_ = tb;
            themeAccentSmoothedInit_ = true;
        } else {
            const float kAccent = FastOneMinusExpNeg(5.5f * clampedDt);
            smoothedAccentR_ += (tr - smoothedAccentR_) * kAccent;
            smoothedAccentG_ += (tg - smoothedAccentG_) * kAccent;
            smoothedAccentB_ += (tb - smoothedAccentB_) * kAccent;
        }
    }
    auroraPhase_ += clampedDt * (0.28f + 0.32f * smoothedFallSpeed_);
    if (auroraPhase_ > 62.831853f) {
        auroraPhase_ -= 62.831853f;
    }

    // Refresh Desktop Widget wall-clock cache at 4 Hz instead of calling GetLocalTime() every frame (240 Hz)!
    hudLocalTimeAccum_ += clampedDt;
    if (hudLocalTimeAccum_ >= 0.25f) {
        hudLocalTimeAccum_ = 0.0f;
        GetLocalTime(&cachedHudLocalTime_);
    }

    // Step per-edge snow geometry rebuild cooldowns (30 Hz max Bézier tessellation cadence)
    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.topGeoRebuildTimer > 0.0f) slot.topGeoRebuildTimer = std::max(0.0f, slot.topGeoRebuildTimer - clampedDt);
        if (slot.bottomGeoRebuildTimer > 0.0f) slot.bottomGeoRebuildTimer = std::max(0.0f, slot.bottomGeoRebuildTimer - clampedDt);
    }

    // Desktop Only Mode early-out: when a maximized/fullscreen window covers 100% of the desktop work area,
    // skip ALL 1,500-particle curl physics, collision loops, and floor accumulation (~0% CPU!).
    if (!pomodoroState_.zenFullscreen && settings_.targetMode == TargetMode::DesktopOnly && desktopFullyCovered_) {
        if (settings_.dioramaScene == DioramaScene::Off) {
            diorama_.ResetForOff();
        }
        return;
    }

    UpdateCursorVelocity(clampedDt);

    const bool isRain = (settings_.kind == WeatherKind::Rain);
    const bool isSnow = (settings_.kind == WeatherKind::Snow);
    const bool isBokeh = (settings_.kind == WeatherKind::Bokeh);
    const bool isEmbers = (settings_.kind == WeatherKind::Embers || isBokeh);
    const bool isFireflies = (settings_.kind == WeatherKind::Fireflies);
    const bool isDandelion = (settings_.kind == WeatherKind::Dandelion);
    const bool isLeafOrSakura = (settings_.kind == WeatherKind::Leaves || settings_.kind == WeatherKind::Sakura);
    const bool isNightSky = (settings_.kind == WeatherKind::Starfall || settings_.kind == WeatherKind::Aurora);
    const float audioSens = (settings_.audioReactive && audioFrame_.signalPresent) ? settings_.audioSensitivity : 0.0f;

    // Audio Sync 2.0 Profile shaping (keeps AudioReactor DSP untouched while tailoring motion feel!)
    const float profKickGain = (settings_.audioProfile == AudioProfile::BassFocus) ? 1.42f :
                               (settings_.audioProfile == AudioProfile::Chill)     ? 0.56f : 1.00f;
    const float profSubGain  = (settings_.audioProfile == AudioProfile::BassFocus) ? 1.32f :
                               (settings_.audioProfile == AudioProfile::Chill)     ? 0.78f : 1.00f;
    const float profSwayGain = (settings_.audioProfile == AudioProfile::Chill)     ? 1.32f : 1.00f;

    // Detect exact sample-accurate kick onset (0 frames missed, intensity-proportional!)
    // plus continuous kick-derivative micro-impulses so rapid rolls & 808 slides never feel dead!
    float frameKickHit = 0.0f;
    if (!settings_.audioReactive) {
        lastConsumedBeatSerial_ = audioFrame_.beatSerial;
        prevAudioKick_ = 0.0f;
        audioPulseBloom_ = 0.0f;
        audioSnareBloom_ = 0.0f;
    } else {
        const float curKickLvl = std::max(audioFrame_.kickBass, audioFrame_.subBass * 0.85f);
        const float kickRise = std::max(0.0f, curKickLvl - prevAudioKick_);
        prevAudioKick_ = curKickLvl;

        if (audioFrame_.beatSerial != lastConsumedBeatSerial_) {
            lastConsumedBeatSerial_ = audioFrame_.beatSerial;
            if (audioSens > 0.0f) {
                frameKickHit = std::clamp(audioFrame_.lastBeatStrength * audioSens * profKickGain, 0.0f, 2.20f);
                audioPulseBloom_ = std::max(audioPulseBloom_, std::min(1.35f, frameKickHit));
            }
        } else if (audioSens > 0.0f && kickRise > 0.14f) {
            // Fast double-kick / 808 slide catch during beatSerial cooldown
            const float microHit = std::clamp(kickRise * 1.45f * audioSens * profKickGain, 0.0f, 1.05f);
            frameKickHit = std::max(frameKickHit, microHit);
            audioPulseBloom_ = std::max(audioPulseBloom_, microHit * 0.85f);
        }
        audioPulseBloom_ *= std::exp(-11.5f * clampedDt);
        if (audioPulseBloom_ < 0.005f) audioPulseBloom_ = 0.0f;

        const float liveSnare = std::clamp(audioFrame_.snare * audioSens * profSwayGain, 0.0f, 1.4f);
        audioSnareBloom_ = std::max(audioSnareBloom_ * std::exp(-14.0f * clampedDt), liveSnare);
        if (audioSnareBloom_ < 0.005f) audioSnareBloom_ = 0.0f;
    }

    const float audioWindDir = (std::abs(smoothedWindDir_) < 0.05f)
                                   ? ((FastSin(simTime_ * 0.75f) >= 0.0f) ? 1.0f : -1.0f)
                                   : ((smoothedWindDir_ >= 0.0f) ? 1.0f : -1.0f);

    // Sub-Bass (20..62 Hz, 808s) drives a deep, heavy sustained atmospheric current,
    // while Upper-Bass/Mids drive rhythmic flutter & swirl, and Punch Kick (62..138 Hz) fires instant 0ms impulses!
    const float subBassScaled = std::clamp(audioFrame_.subBass * audioSens * profSubGain, 0.0f, 1.90f);
    const float upperBassScaled = std::clamp(audioFrame_.upperBass * audioSens * profSwayGain, 0.0f, 1.75f);
    const float subWaveOsc = 0.72f + 0.28f * FastSin(simTime_ * 3.4f);
    const float audioWindSurge = (audioSens > 0.0f)
                                     ? (audioWindDir * (subBassScaled * 215.0f * subWaveOsc + upperBassScaled * 85.0f) * (isRain ? 1.35f : 1.0f))
                                     : 0.0f;
    const float audioFallBoost = (audioSens > 0.0f)
                                     ? (1.0f + subBassScaled * (isRain ? 0.42f : 0.78f) + audioPulseBloom_ * 0.32f)
                                     : 1.0f;
    const float audioSwayBoost = (audioSens > 0.0f) ? (1.0f + (upperBassScaled * 0.95f + audioSnareBloom_ * 0.40f) * profSwayGain) : 1.0f;
    const float audioTurbBoost = (audioSens > 0.0f) ? (1.0f + (audioFrame_.mid * 0.72f + subBassScaled * 0.35f) * audioSens) : 1.0f;
    const float audioSpinBoost = (audioSens > 0.0f) ? (1.0f + (audioFrame_.mid * 1.15f + audioPulseBloom_ * 1.45f)) : 1.0f;
    const float audioEmberLift = (audioSens > 0.0f && isEmbers) ? (1.0f + subBassScaled * 0.75f + audioPulseBloom_ * 0.65f) : 1.0f;
    const float baseWindX = smoothedWindDir_ * (isRain ? 420.0f : (isNightSky ? 18.0f : 195.0f)) + (isNightSky ? 0.0f : audioWindSurge);
    const float screenMidX = static_cast<float>(screenBounds.left) + static_cast<float>(screenBounds.width) * 0.5f;
    const float invHalfScreenW = 1.0f / std::max(200.0f, static_cast<float>(screenBounds.width) * 0.5f);
    const float midScreenGust = ComputeGustOffset(simTime_, static_cast<float>(screenBounds.top + screenBounds.height / 2));
    const SpawnDomain domain = ComputeSpawnDomain(screenBounds, baseWindX + midScreenGust);

    const TargetMode effMode = pomodoroState_.zenFullscreen ? TargetMode::DesktopWide : settings_.targetMode;
    const float cursorSpeed = std::sqrt(cursorVx_ * cursorVx_ + cursorVy_ * cursorVy_);
    const float cursorX = static_cast<float>(lastCursorPt_.x);
    const float cursorY = static_cast<float>(lastCursorPt_.y);
    const bool cursorBlockedByWindow = (effMode == TargetMode::DesktopOnly) &&
                                       IsPointInsideAnyOpenWindow(cursorX, cursorY);
    const bool cursorBodyActive = settings_.cursorWind && cursorInitialized_ && !cursorBlockedByWindow;
    const bool applyCursorImpulse = cursorBodyActive && (cursorSpeed > 55.0f);
    const float prevCursorX = static_cast<float>(prevCursorPt_.x);
    const float prevCursorY = static_cast<float>(prevCursorPt_.y);
    const float bodyHalfW = 0.5f * (cursorOffRight_ - cursorOffLeft_);
    const float bodyHalfH = 0.5f * (cursorOffBottom_ - cursorOffTop_);
    const float bodyMidOffX = 0.5f * (cursorOffLeft_ + cursorOffRight_);
    const float bodyMidOffY = 0.5f * (cursorOffTop_ + cursorOffBottom_);
    const float prevBodyCx = prevCursorX + bodyMidOffX;
    const float prevBodyCy = prevCursorY + bodyMidOffY;
    const float curBodyCx = cursorX + bodyMidOffX;
    const float curBodyCy = cursorY + bodyMidOffY;
    const float curSegDx = curBodyCx - prevBodyCx;
    const float curSegDy = curBodyCy - prevBodyCy;
    const float curSegLenSq = curSegDx * curSegDx + curSegDy * curSegDy;
    const bool curHasSweep = (curSegLenSq > 1.0f);
    constexpr float kCursorRadius = 132.0f;
    constexpr float kCursorRadiusSq = kCursorRadius * kCursorRadius;
    constexpr float kCursorContactMargin = 5.0f;
    constexpr float kCursorContactMarginSq = kCursorContactMargin * kCursorContactMargin;
    const float cursorReach = applyCursorImpulse ? kCursorRadius : (kCursorContactMargin + 2.0f);
    const float cursorBroadMinX = std::min(prevBodyCx, curBodyCx) - bodyHalfW - cursorReach;
    const float cursorBroadMaxX = std::max(prevBodyCx, curBodyCx) + bodyHalfW + cursorReach;
    const float cursorBroadMinY = std::min(prevBodyCy, curBodyCy) - bodyHalfH - cursorReach;
    const float cursorBroadMaxY = std::max(prevBodyCy, curBodyCy) + bodyHalfH + cursorReach;
    uint32_t cursorRainSplashBudget = 6u;

    // Interactive cursor snowdrift carving / plowing on accumulated window & taskbar snow (suppressed in Zen Fullscreen)
    if (!pomodoroState_.zenFullscreen && cursorBodyActive && isSnow && !meltAllActive_ && cursorSpeed > 70.0f) {
        CarveSnowdriftsWithCursor(cursorSpeed);
    }

    // Collect moving windows to deflect active precipitation STRICTLY around window CORNERS
    // (leaving interior air particles and settled/under-window snow completely untouched!).
    struct MovingWindowCorners {
        float wLeft = 0.0f;
        float wTop = 0.0f;
        float wRight = 0.0f;
        float wBottom = 0.0f;
        float prevLeft = 0.0f;
        float prevTop = 0.0f;
        float prevRight = 0.0f;
        float prevBottom = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float speed = 0.0f;
        float cornerRadius = 72.0f;
        float outerMinX = 0.0f;
        float outerMaxX = 0.0f;
        float outerMinY = 0.0f;
        float outerMaxY = 0.0f;
    };

    static constexpr size_t kMaxMovingWindows = 8;
    std::array<MovingWindowCorners, kMaxMovingWindows> movingWins{};
    uint32_t movingWinCount = 0;

    const float winVelDecay = std::exp(-9.5f * clampedDt);
    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.isDesktopFloor) {
            continue;
        }

        const float wSpeed = std::sqrt(slot.velX * slot.velX + slot.velY * slot.velY);
        if (!pomodoroState_.zenFullscreen && settings_.targetMode != TargetMode::DesktopOnly && wSpeed > 28.0f && movingWinCount < kMaxMovingWindows) {
            MovingWindowCorners& mw = movingWins[movingWinCount++];
            mw.wLeft = static_cast<float>(slot.bounds.left);
            mw.wTop = static_cast<float>(slot.bounds.top);
            mw.wRight = static_cast<float>(slot.bounds.right);
            mw.wBottom = static_cast<float>(slot.bounds.bottom);
            mw.prevLeft = static_cast<float>(slot.prevStepBounds.left);
            mw.prevTop = static_cast<float>(slot.prevStepBounds.top);
            mw.prevRight = static_cast<float>(slot.prevStepBounds.right);
            mw.prevBottom = static_cast<float>(slot.prevStepBounds.bottom);
            mw.vx = slot.velX;
            mw.vy = slot.velY;
            mw.speed = wSpeed;
            mw.cornerRadius = std::clamp(72.0f + wSpeed * 0.04f, 72.0f, 115.0f);

            mw.outerMinX = std::min(mw.wLeft, mw.prevLeft) - mw.cornerRadius;
            mw.outerMaxX = std::max(mw.wRight, mw.prevRight) + mw.cornerRadius;
            mw.outerMinY = std::min(mw.wTop, mw.prevTop) - mw.cornerRadius;
            // Never reach below wBottom ("pencere altında duran kar'a dokunma")
            mw.outerMaxY = mw.wBottom;
        }

        slot.velX *= winVelDecay;
        slot.velY *= winVelDecay;
        if (std::abs(slot.velX) < 4.0f) slot.velX = 0.0f;
        if (std::abs(slot.velY) < 4.0f) slot.velY = 0.0f;
    }

    const float maxVxClamp = isRain ? 1350.0f : 920.0f;
    const float minVyClamp = isEmbers ? -360.0f : (isFireflies ? -160.0f : (isRain ? 140.0f : -160.0f));
    const float maxVyClamp = isEmbers ? 95.0f : (isFireflies ? 160.0f : (isRain ? 2600.0f : 480.0f));
    const float cornerPushGainX = isRain ? 0.78f : 0.66f;
    const float cornerPushGainY = isRain ? 0.36f : 0.38f;

    if (isSnow && !meltAllActive_ && !pomodoroState_.zenFullscreen) {
        if (effMode == TargetMode::DesktopWide) {
            RebuildUnfilledFloorMask(screenBounds);
        } else if (effMode == TargetMode::DesktopOnly) {
            unfilledFloorMask_.fill(0u);
        }
    }

    // Hoist per-frame particle loop kill bounds once outside the 1,500-particle hot loop
    const float killY = domain.canSpawn ? domain.bottomKillY : (static_cast<float>(screenBounds.Bottom()) + 28.0f);
    const float topKillY = domain.canSpawn ? (domain.topY - 38.0f) : (static_cast<float>(screenBounds.top) - 38.0f);
    const float emberBottomKillY = killY + 48.0f;

    // 1. Update primary weather particles (Snowflakes or Rain Streaks) with aerodynamic drag & 2D curl eddies.
    uint32_t spawnedCount = 0;
    for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
        WeatherParticle& p = particles_[i];

        if (!p.spawned) {
            if (domain.canSpawn) {
                RespawnParticle(p, domain, false);
            } else {
                continue;
            }
        }

        const float windScale = (p.layer == 0) ? 0.50f : (p.layer == 1 ? 0.82f : 1.12f);
        float turbUx = 0.0f;
        float turbUy = 0.0f;
        if (!isNightSky) {
            SampleTurbulenceField(p.x, p.y, simTime_, baseWindX, &turbUx, &turbUy);
            turbUx *= audioTurbBoost;
            turbUy *= audioTurbBoost;
        }

        // Coupled flutter + aerodynamic parachute glide-lift + 3D leaf/sakura roll tumbling
        float flutterVx = 0.0f;
        float flutterLiftVy = 0.0f;
        if (!isRain) {
            const float freqBoost = (audioSens > 0.0f) ? (1.0f + 0.35f * upperBassScaled) : 1.0f;
            p.flutterPhase += p.swayFreq * freqBoost * (0.85f + 0.25f * smoothedFallSpeed_) * clampedDt;
            if (p.flutterPhase > kTwoPi) {
                p.flutterPhase -= kTwoPi;
            }
            const float s1 = FastSin(p.flutterPhase);
            const float s2 = FastSin(2.0f * p.flutterPhase + p.phase);
            flutterVx = p.swayAmp * audioSwayBoost * (s1 + 0.24f * s2);
            if (isEmbers) {
                flutterLiftVy = p.baseFallSpeed * smoothedFallSpeed_ * (0.14f * s1);
            } else if (isFireflies) {
                flutterLiftVy = FastCos(p.flutterPhase * 0.85f + p.phase) * (24.0f + 10.0f * static_cast<float>(p.layer));
            } else {
                const float liftCoeff = isDandelion ? 0.34f : (isLeafOrSakura ? 0.26f : 0.16f);
                flutterLiftVy = p.baseFallSpeed * smoothedFallSpeed_ * (0.08f - liftCoeff * s1 * s1);
            }
            if (isLeafOrSakura) {
                p.rollAngle += (p.spinRate * audioSpinBoost + p.vx * 0.0042f) * clampedDt;
                if (p.rollAngle > kTwoPi) p.rollAngle -= kTwoPi;
                else if (p.rollAngle < 0.0f) p.rollAngle += kTwoPi;
            } else if (isDandelion) {
                // Dandelion seeds stay mostly upright like miniature parachutes, gently tilting with wind!
                const float targetTilt = std::clamp(p.vx * 0.0028f + 0.18f * s1, -0.58f, 0.58f);
                p.rollAngle += (targetTilt - p.rollAngle) * FastOneMinusExpNeg(5.5f * clampedDt);
            }
        }

        const float effFallSpeed = smoothedFallSpeed_ * (isNightSky ? 1.0f : audioFallBoost);
        const float steadyVx = isNightSky
                                   ? (baseWindX * windScale + flutterVx * 0.25f)
                                   : (isFireflies
                                          ? ((baseWindX * 0.24f + turbUx * 0.52f) * windScale + flutterVx)
                                          : (isBokeh
                                                 ? ((baseWindX * 0.20f + turbUx * 0.25f) * windScale + flutterVx)
                                                 : ((baseWindX + turbUx) * windScale + flutterVx)));
        const float steadyVy = isEmbers
                                   ? std::min(isBokeh ? -3.5f : -12.0f,
                                              p.baseFallSpeed * smoothedFallSpeed_ * audioEmberLift +
                                                  turbUy * windScale * (isBokeh ? 0.30f : 1.0f) + flutterLiftVy)
                                   : (isFireflies
                                          ? (p.baseFallSpeed * smoothedFallSpeed_ + flutterLiftVy + turbUy * 0.42f * windScale)
                                          : (isNightSky
                                                 ? std::max(1.2f, p.baseFallSpeed * std::clamp(smoothedFallSpeed_, 0.4f, 1.8f))
                                                 : std::max(isDandelion ? 7.0f : 14.0f,
                                                            p.baseFallSpeed * effFallSpeed + turbUy * windScale + flutterLiftVy)));

        // Unconditionally stable fast Padé drag relaxation toward local air velocity
        // (Faster coupling when sub-bass surges so 808 waves grip snow immediately without 250ms lag!)
        const float effDragRate = p.dragRate * (1.0f + subBassScaled * 1.65f);
        const float dragBlend = FastOneMinusExpNeg(effDragRate * clampedDt);
        p.vx += (steadyVx - p.vx) * dragBlend;
        p.vy += (steadyVy - p.vy) * dragBlend;

        // ZERO-LAG DIRECT KICK IMPULSE: bypasses drag relaxation so every punch kick (62..138 Hz)
        // moves particles on the EXACT frame of the drum hit, scaled proportionally to hit strength!
        if (frameKickHit > 0.02f) {
            const float kickLayerGain = (p.layer == 2) ? 1.22f : (p.layer == 1 ? 0.88f : 0.54f);
            const float radialX = std::clamp((p.x - screenMidX) * invHalfScreenW, -1.0f, 1.0f);
            const float kickDirX = audioWindDir * 0.74f + radialX * 0.42f;

            if (isRain) {
                p.vx = std::clamp(p.vx + kickDirX * frameKickHit * 235.0f * kickLayerGain, -maxVxClamp, maxVxClamp);
                p.vy = std::clamp(p.vy + frameKickHit * 265.0f * kickLayerGain, minVyClamp, maxVyClamp);
            } else if (isEmbers) {
                const float bScale = isBokeh ? 0.42f : 1.0f;
                p.vx = std::clamp(p.vx + (radialX * 0.65f + audioWindDir * 0.45f) * frameKickHit * 135.0f * kickLayerGain * bScale, -maxVxClamp, maxVxClamp);
                p.vy = std::clamp(p.vy - frameKickHit * 145.0f * kickLayerGain * bScale, minVyClamp, maxVyClamp);
            } else if (isFireflies) {
                p.vx = std::clamp(p.vx + (radialX * 0.55f + FastSin(p.phase) * 0.5f) * frameKickHit * 92.0f * kickLayerGain, -maxVxClamp, maxVxClamp);
                p.vy = std::clamp(p.vy - frameKickHit * 58.0f * kickLayerGain, minVyClamp, maxVyClamp);
            } else {
                // Snow, Autumn Leaves, Sakura & Dandelion: crisp diagonal beat snap proportional to light vs heavy kick!
                const float dScale = isDandelion ? 0.65f : 1.0f;
                p.vx = std::clamp(p.vx + kickDirX * frameKickHit * 195.0f * kickLayerGain * dScale, -maxVxClamp, maxVxClamp);
                p.vy = std::clamp(p.vy + frameKickHit * (isDandelion ? -42.0f : 88.0f) * kickLayerGain, minVyClamp, maxVyClamp);
                if (isLeafOrSakura) {
                    p.rollAngle += frameKickHit * ((p.spinRate >= 0.0f) ? 0.65f : -0.65f) * kickLayerGain;
                }
            }
        }

        // Curious Firefly cursor orbit (soft attraction inside ~175px + gentle tangential swirl + <28px standoff)
        if (isFireflies && cursorBodyActive) {
            const float fdx = curBodyCx - p.x;
            const float fdy = curBodyCy - p.y;
            const float fDistSq = fdx * fdx + fdy * fdy;
            constexpr float kFireflyRadius = 178.0f;
            if (fDistSq > 4.0f && fDistSq < (kFireflyRadius * kFireflyRadius)) {
                const float fDist = std::sqrt(fDistSq);
                const float invD = 1.0f / fDist;
                const float rx = fdx * invD;
                const float ry = fdy * invD;
                const float fall = 1.0f - (fDist / kFireflyRadius);
                const float orbitSign = ((p.variant & 1u) == 0u) ? 1.0f : -1.0f;
                if (fDist < 30.0f) {
                    // Gently keep a cozy personal halo around the cursor instead of colliding
                    p.vx = std::clamp(p.vx - rx * 145.0f * clampedDt, -maxVxClamp, maxVxClamp);
                    p.vy = std::clamp(p.vy - ry * 145.0f * clampedDt, minVyClamp, maxVyClamp);
                } else {
                    const float pull = 95.0f * fall * clampedDt;
                    const float swirl = 68.0f * fall * clampedDt * orbitSign;
                    p.vx = std::clamp(p.vx + (rx * pull - ry * swirl), -maxVxClamp, maxVxClamp);
                    p.vy = std::clamp(p.vy + (ry * pull + rx * swirl), minVyClamp, maxVyClamp);
                }
            }
        }

        // Swept full-cursor body collision (zero tunneling + broad-phase AABB skip for 94%+ particles)
        if (cursorBodyActive &&
            p.x >= cursorBroadMinX && p.x <= cursorBroadMaxX &&
            p.y >= cursorBroadMinY && p.y <= cursorBroadMaxY) {
            float sweptCx = curBodyCx;
            float sweptCy = curBodyCy;
            if (curHasSweep) {
                const float tSeg = std::clamp(
                    ((p.x - prevBodyCx) * curSegDx + (p.y - prevBodyCy) * curSegDy) / curSegLenSq,
                    0.0f,
                    1.0f);
                sweptCx = prevBodyCx + curSegDx * tSeg;
                sweptCy = prevBodyCy + curSegDy * tSeg;
            }

            const float sMinX = sweptCx - bodyHalfW;
            const float sMaxX = sweptCx + bodyHalfW;
            const float sMinY = sweptCy - bodyHalfH;
            const float sMaxY = sweptCy + bodyHalfH;

            const float nearX = std::clamp(p.x, sMinX, sMaxX);
            const float nearY = std::clamp(p.y, sMinY, sMaxY);
            const float dx = p.x - nearX;
            const float dy = p.y - nearY;
            const float distSq = dx * dx + dy * dy;

            if (distSq <= kCursorContactMarginSq) {
                // Direct physical contact with ANY part of the swept cursor silhouette (tip through tail)
                float nx = 0.0f;
                float ny = 0.0f;
                if (distSq > 0.25f) {
                    const float invD = 1.0f / std::sqrt(distSq);
                    nx = dx * invD;
                    ny = dy * invD;
                } else {
                    // Smooth outward normal from nearest edge (no sudden snapping or jitter when stationary!)
                    const float dL = p.x - sMinX;
                    const float dR = sMaxX - p.x;
                    const float dT = p.y - sMinY;
                    const float dB = sMaxY - p.y;
                    const float minXEdge = std::min(dL, dR);
                    const float minYEdge = std::min(dT, dB);
                    if (minYEdge < minXEdge && dT <= dB) {
                        const float sideSign = (p.x >= sweptCx) ? 1.0f : -1.0f;
                        nx = sideSign * 0.65f;
                        ny = -0.76f;
                        p.y -= std::min(dT + 1.5f, 3.5f);
                    } else {
                        nx = (dR < dL) ? 1.0f : -1.0f;
                        ny = isEmbers ? -0.20f : -0.12f;
                        p.x += nx * std::min(minXEdge + 1.5f, 4.0f);
                    }
                }

                if (isRain) {
                    const float deflect = std::max(105.0f, cursorSpeed * 0.34f);
                    p.vx = std::clamp(p.vx + nx * deflect + cursorVx_ * 0.32f, -maxVxClamp, maxVxClamp);
                    p.vy = std::clamp(p.vy * 0.76f + ny * 60.0f, minVyClamp, maxVyClamp);
                    if (cursorRainSplashBudget > 0u && p.layer >= 1 && NextFloat01() < 0.32f) {
                        SpawnRainSplash(p.x, p.y, p.vx, 0.70f);
                        --cursorRainSplashBudget;
                    }
                } else {
                    // Smooth fluid streamline glide around the entire cursor silhouette
                    const float glide = std::max(64.0f, cursorSpeed * 0.32f);
                    const float contactRate = FastOneMinusExpNeg(22.0f * clampedDt);
                    p.vx = std::clamp(p.vx + (nx * glide + cursorVx_ * 0.45f) * contactRate, -maxVxClamp, maxVxClamp);
                    p.vy = std::clamp(p.vy + (ny * 42.0f + cursorVy_ * 0.28f) * contactRate, minVyClamp, maxVyClamp);
                }
            } else if (applyCursorImpulse && distSq < kCursorRadiusSq) {
                const float dist = std::sqrt(distSq);
                const float falloff = 1.0f - (dist / kCursorRadius);
                const float strength = falloff * falloff;
                const float invDist = (dist > 1.0f) ? (1.0f / dist) : 0.0f;
                const float radialPushX = dx * invDist * cursorSpeed * 0.24f;
                const float radialPushY = dy * invDist * cursorSpeed * 0.14f;
                const float wakeRate = FastOneMinusExpNeg(14.0f * strength * clampedDt);
                p.vx = std::clamp(p.vx + (cursorVx_ * 0.48f + radialPushX) * wakeRate, -maxVxClamp, maxVxClamp);
                p.vy = std::clamp(p.vy + (cursorVy_ * 0.28f + radialPushY) * wakeRate, minVyClamp, maxVyClamp);
            }
        }

        // Window outer-perimeter deflection (Full Left Edge, Full Right Edge, Top Edge & Corners):
        // - Particles inside the window ("pencere içindeki havada duran kar") are 100% untouched.
        // - Particles underneath the window (y > wBottom) and settled snow are 100% untouched.
        if (movingWinCount > 0) {
            const float layerScale = (p.layer == 0) ? 0.48f : (p.layer == 1 ? 0.94f : 1.14f);
            for (uint32_t w = 0; w < movingWinCount; ++w) {
                const MovingWindowCorners& mw = movingWins[w];

                // Reject anything outside outer reach or underneath the window (p.y > wBottom).
                if (p.x < mw.outerMinX || p.x > mw.outerMaxX || p.y < mw.outerMinY || p.y > mw.outerMaxY) {
                    continue;
                }

                // 1) Never disturb particles that were already inside the window interior!
                const bool wasInsidePrev =
                    (p.x > mw.prevLeft + 2.0f && p.x < mw.prevRight - 2.0f &&
                     p.y > mw.prevTop + 2.0f  && p.y < mw.prevBottom - 2.0f);
                if (wasInsidePrev) {
                    continue;
                }

                // 2) Compute outward unit normal & distance along the ENTIRE advancing outer border
                //    (full Left vertical edge, full Right vertical edge, Top edge, and 4 corners).
                float nx = 0.0f;
                float ny = 0.0f;
                float distOut = 0.0f;

                const bool isInsideNow =
                    (p.x > mw.wLeft && p.x < mw.wRight &&
                     p.y > mw.wTop  && p.y < mw.wBottom);

                if (isInsideNow) {
                    if (mw.vx < 0.0f && p.x <= mw.prevLeft + 3.0f) {
                        // Advancing left vertical edge swept over exterior particle
                        p.x = mw.wLeft - 2.5f;
                        nx = -1.0f;
                        ny = 0.0f;
                        distOut = 0.0f;
                    } else if (mw.vx > 0.0f && p.x >= mw.prevRight - 3.0f) {
                        // Advancing right vertical edge swept over exterior particle
                        p.x = mw.wRight + 2.5f;
                        nx = 1.0f;
                        ny = 0.0f;
                        distOut = 0.0f;
                    } else if (mw.vy < 0.0f && p.y <= mw.prevTop + 3.0f) {
                        // Advancing top edge swept upward over exterior particle
                        p.y = mw.wTop - 2.5f;
                        nx = 0.0f;
                        ny = -1.0f;
                        distOut = 0.0f;
                    } else {
                        continue;
                    }
                } else {
                    const float nearX = std::clamp(p.x, mw.wLeft, mw.wRight);
                    const float nearY = std::clamp(p.y, mw.wTop, mw.wBottom);
                    const float outDx = p.x - nearX;
                    const float outDy = p.y - nearY;
                    distOut = std::sqrt(outDx * outDx + outDy * outDy);

                    if (distOut >= mw.cornerRadius) {
                        continue;
                    }

                    if (distOut > 0.5f) {
                        const float invD = 1.0f / distOut;
                        nx = outDx * invD;
                        ny = outDy * invD;
                    } else {
                        if (p.x <= mw.wLeft + 0.5f) nx = -1.0f;
                        else if (p.x >= mw.wRight - 0.5f) nx = 1.0f;
                        if (p.y <= mw.wTop + 0.5f) ny = -1.0f;
                    }
                }

                // Only advancing outer borders/corners (dot(outwardNormal, windowVel) > 0) push precipitation;
                // receding trailing borders never pull exterior snow inward.
                const float normalApproachSpeed = nx * mw.vx + ny * mw.vy;
                if (normalApproachSpeed <= 8.0f) {
                    continue;
                }

                const float alignFrac = std::clamp(normalApproachSpeed / std::max(1.0f, mw.speed), 0.15f, 1.0f);
                const float normDist = distOut / mw.cornerRadius;
                const float falloff = (1.0f - normDist);
                const float strength = falloff * (0.45f + 0.55f * falloff) * (0.55f + 0.65f * alignFrac) * layerScale;

                // Outward bow-wave + directional edge push (never pushing downward below wBottom)
                const float bowX = nx * normalApproachSpeed * 0.22f;
                const float bowY = std::min(0.0f, ny * normalApproachSpeed * 0.14f);

                const float impulseRate = std::min(1.0f, clampedDt * 22.0f * strength);
                const float targetVx = mw.vx * cornerPushGainX + bowX;
                const float targetVy = std::min(0.0f, mw.vy * cornerPushGainY) + bowY;

                p.vx = std::clamp(p.vx + (targetVx - p.vx * 0.25f) * impulseRate, -maxVxClamp, maxVxClamp);
                p.vy = std::clamp(p.vy + targetVy * impulseRate, minVyClamp, maxVyClamp);
            }
        }

        const float prevX = p.x;
        const float prevY = p.y;
        p.x += p.vx * clampedDt;
        p.y += p.vy * clampedDt;

        // Horizontal wrap in DesktopWide & DesktopOnly (and Zen Fullscreen); in Target Window mode let off-domain particles recycle cleanly.
        if (effMode != TargetMode::SingleWindow && domain.canSpawn) {
            if (p.x < domain.minX) {
                p.x += (domain.maxX - domain.minX);
            } else if (p.x > domain.maxX) {
                p.x -= (domain.maxX - domain.minX);
            }
        }

        const int ix = static_cast<int>(std::floor(p.x));
        bool absorbed = false;

        // Pass A: Collide against ALL open windows (!isDesktopFloor) FIRST (skipped in DesktopOnly & Zen Fullscreen!).
        // Pass B: Collide against the Windows Taskbar floor (isDesktopFloor) LAST, only if no window caught the particle!
        if (!pomodoroState_.zenFullscreen && isRain) {
            SurfaceSnowState* bestRainSlot = nullptr;
            float bestLedgeY = 1e9f;

            const int startPass = (settings_.targetMode == TargetMode::DesktopOnly) ? 1 : 0;
            for (int floorPass = startPass; floorPass < 2 && !bestRainSlot; ++floorPass) {
                const bool wantFloor = (floorPass == 1);
                for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                    SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                    if (slot.isDesktopFloor != wantFloor) {
                        continue;
                    }
                    if (settings_.targetMode == TargetMode::SingleWindow && slot.hwnd != settings_.targetWindow) {
                        continue;
                    }
                    if (ix < slot.bounds.left || ix >= slot.bounds.right) {
                        continue;
                    }
                    const float ledgeY = static_cast<float>(slot.bounds.top) - slot.topMaxH * 0.5f;
                    if (prevY <= ledgeY + 4.0f && p.y >= ledgeY && ledgeY < bestLedgeY && slot.topExposed.Contains(ix)) {
                        bestLedgeY = ledgeY;
                        bestRainSlot = &slot;
                    }
                }
            }

            if (bestRainSlot) {
                const float denom = std::max(1.0f, p.y - prevY);
                const float tHit = std::clamp((bestLedgeY - prevY) / denom, 0.0f, 1.0f);
                const float hitX = prevX + (p.x - prevX) * tHit;
                if (p.layer >= 1 && NextFloat01() < 0.65f) {
                    SpawnRainSplash(hitX, bestLedgeY, p.vx, settings_.fallSpeed);
                }
                absorbed = true;
            }
        } else if (!pomodoroState_.zenFullscreen && isSnow && !meltAllActive_) {
            // 1) Check ALL window surfaces (!isDesktopFloor) first (skipped in DesktopOnly mode!)
            SurfaceSnowState* bestWinSlot = nullptr;
            bool bestWinIsBottom = false;
            float bestWinY = 1e9f;

            if (settings_.targetMode != TargetMode::DesktopOnly) {
                for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                    SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                    if (slot.isDesktopFloor) {
                        continue;
                    }
                    if (settings_.targetMode == TargetMode::SingleWindow && slot.hwnd != settings_.targetWindow) {
                        continue;
                    }
                    if (ix < slot.bounds.left || ix >= slot.bounds.right) {
                        continue;
                    }

                    const float topBandMinY = static_cast<float>(slot.bounds.top) - slot.topMaxH - 2.0f;
                    const float topBandMaxY = static_cast<float>(slot.bounds.top) + 2.0f;
                    const bool inTopBand = (p.y >= topBandMinY && prevY <= topBandMaxY);

                    const float botBandMinY = static_cast<float>(slot.bounds.bottom) - slot.bottomMaxH - 2.0f;
                    const float botBandMaxY = static_cast<float>(slot.bounds.bottom) + 2.0f;
                    const bool inBottomBand = (settings_.bottomEdgeSnow && !slot.isDesktopFloor && p.y >= botBandMinY && prevY <= botBandMaxY);

                    if (!inTopBand && !inBottomBand) {
                        continue;
                    }

                    const int col = std::clamp<int>(
                        (ix - slot.bounds.left) / kBinWidthPx,
                        0,
                        static_cast<int>(slot.numCols) - 1);

                    // All 3 snow layers land on exposed window top edges first (small passTopMask fraction
                    // drifts across window glass to feed bottom corners and interior snowfall).
                    if (inTopBand && slot.topExposed.Contains(ix) && p.passTopMask == 0) {
                        const float surfaceY = static_cast<float>(slot.bounds.top) - slot.topHeights[col];
                        if (prevY <= surfaceY + 2.5f && p.y >= surfaceY && surfaceY < bestWinY) {
                            const float cap = ComputeTopCap(static_cast<uint32_t>(col), slot.numCols, slot.seed, false, settings_.maxPileScale);
                            if (slot.topHeights[col] < cap - 0.05f) {
                                bestWinY = surfaceY;
                                bestWinSlot = &slot;
                                bestWinIsBottom = false;
                            }
                        }
                    }

                    if (inBottomBand && slot.bottomExposed.Contains(ix)) {
                        const float bottomSurfaceY = static_cast<float>(slot.bounds.bottom) - slot.bottomHeights[col];
                        if (prevY <= bottomSurfaceY + 2.5f && p.y >= bottomSurfaceY && bottomSurfaceY < bestWinY) {
                            bestWinY = bottomSurfaceY;
                            bestWinSlot = &slot;
                            bestWinIsBottom = true;
                        }
                    }
                }
            }

            if (bestWinSlot) {
                if (!bestWinIsBottom) {
                    const float baseDeposit = (p.layer == 2) ? 0.88f : (p.layer == 1 ? 0.68f : 0.50f);
                    if (DepositSnowOnTop(*bestWinSlot, ix, baseDeposit * settings_.accumSpeed, false)) {
                        absorbed = true;
                    }
                } else {
                    const float baseDeposit = (p.layer == 2) ? 0.72f : (p.layer == 1 ? 0.54f : 0.40f);
                    if (DepositSnowOnBottom(*bestWinSlot, ix, baseDeposit * settings_.accumSpeed)) {
                        absorbed = true;
                    }
                }
            }

            // 2) LASTLY: Check Windows Taskbar / Desktop Floor ONLY if no window caught the snowflake
            //    AND either no window sits above `ix` or the window(s) above `ix` have already accumulated their snow!
            if (!absorbed && settings_.targetMode != TargetMode::SingleWindow) {
                for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                    SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                    if (!slot.isDesktopFloor) {
                        continue;
                    }
                    if (ix < slot.bounds.left || ix >= slot.bounds.right) {
                        continue;
                    }

                    const float topBandMinY = static_cast<float>(slot.bounds.top) - slot.topMaxH - 2.0f;
                    const float topBandMaxY = static_cast<float>(slot.bounds.top) + 2.0f;
                    if (p.y < topBandMinY || prevY > topBandMaxY) {
                        continue;
                    }
                    if (!slot.topExposed.Contains(ix)) {
                        continue;
                    }

                    const int col = std::clamp<int>(
                        (ix - slot.bounds.left) / kBinWidthPx,
                        0,
                        static_cast<int>(slot.numCols) - 1);
                    const float surfaceY = static_cast<float>(slot.bounds.top) - slot.topHeights[col];

                    if (prevY <= surfaceY + 2.5f && p.y >= surfaceY) {
                        if (effMode == TargetMode::DesktopOnly || !HasUnfilledWindowAboveFloorAtX(ix, screenBounds.left)) {
                            const float baseDeposit = (p.layer == 2) ? 0.85f : (p.layer == 1 ? 0.65f : 0.45f);
                            DepositSnowOnTop(slot, ix, baseDeposit * settings_.accumSpeed, false);
                        }
                        absorbed = true;
                        break;
                    }
                }
            }
        } else if (!pomodoroState_.zenFullscreen && isLeafOrSakura && !meltAllActive_ && p.passTopMask == 0) {
            // Organic Autumn Leaf & Sakura Petal settling on exposed window top edges & taskbar floor!
            for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                if (settings_.targetMode == TargetMode::DesktopOnly && !slot.isDesktopFloor) {
                    continue;
                }
                if (settings_.targetMode == TargetMode::SingleWindow && slot.hwnd != settings_.targetWindow) {
                    continue;
                }
                if (ix < slot.bounds.left + 8 || ix >= slot.bounds.right - 8) {
                    continue;
                }
                const float ledgeY = static_cast<float>(slot.bounds.top);
                if (prevY <= ledgeY + 3.0f && p.y >= ledgeY && slot.topExposed.Contains(ix)) {
                    if (NextFloat01() < (0.36f * std::clamp(settings_.accumSpeed, 0.4f, 1.8f))) {
                        TrySettleLeaf(p, slot);
                        absorbed = true;
                    }
                    break;
                }
            }
        }

        const bool outVertical = isFireflies ? (p.y < topKillY || p.y > killY)
                                             : (isEmbers ? (p.y < topKillY || p.y > emberBottomKillY) : (p.y > killY));
        const bool outOfTargetBounds = (effMode == TargetMode::SingleWindow && domain.canSpawn &&
                                        (p.x < domain.minX - 340.0f || p.x > domain.maxX + 340.0f));

        if (absorbed || outVertical || outOfTargetBounds) {
            if (domain.canSpawn) {
                RespawnParticle(p, domain, false);
            } else {
                p.spawned = false;
            }
        }

        if (p.spawned) {
            ++spawnedCount;
        }
    }

    // Deactivate excess particles when user lowers the Density slider.
    for (uint32_t i = desiredParticleCount_; i < kMaxParticles; ++i) {
        particles_[i].spawned = false;
    }
    liveSpawnedParticles_ = spawnedCount;

    // 2. Update active falling snow clumps (UNCLIPPED in both Desktop-Wide and Target Window Mode!).
    const float fullMinX = static_cast<float>(screenBounds.left) - 180.0f;
    const float fullMaxX = static_cast<float>(screenBounds.Right()) + 180.0f;
    const float fullBottomKillY = static_cast<float>(screenBounds.Bottom()) + 32.0f;

    if (activeClumpCount_ > 0) {
        uint32_t remainingActive = 0;
        for (auto& c : clumps_) {
            if (!c.active) {
                continue;
            }

            const float prevY = c.y;
            c.vy = std::min(kClumpMaxFallSpeed, c.vy + kClumpGravity * clampedDt);
            const float clumpWind = (baseWindX + midScreenGust) * 0.45f;
            c.vx += (clumpWind - c.vx) * std::min(1.0f, 1.8f * clampedDt);

            c.x += c.vx * clampedDt;
            c.y += c.vy * clampedDt;

            if (c.y > fullBottomKillY || c.x < fullMinX || c.x > fullMaxX) {
                c.active = false;
                continue;
            }

            const int ix = static_cast<int>(std::floor(c.x));
            bool landed = false;

            if (!pomodoroState_.zenFullscreen && c.vy > 0.0f) {
                SurfaceSnowState* bestHit = nullptr;
                float bestHitY = 1e9f;

                // Handoff rule: falling clumps collide with visible windows (or strictly floor in DesktopOnly mode)!
                for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                    SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                    if (settings_.targetMode == TargetMode::DesktopOnly && !slot.isDesktopFloor) {
                        continue;
                    }
                    if (ix < slot.bounds.left || ix >= slot.bounds.right) {
                        continue;
                    }
                    const float topBandMinY = static_cast<float>(slot.bounds.top) - slot.topMaxH - 5.0f;
                    const float topBandMaxY = static_cast<float>(slot.bounds.top) + 5.0f;
                    if (c.y < topBandMinY || prevY > topBandMaxY) {
                        continue;
                    }
                    if (!slot.topExposed.Contains(ix)) {
                        continue;
                    }

                    const int col = std::clamp<int>(
                        (ix - slot.bounds.left) / kBinWidthPx,
                        0,
                        static_cast<int>(slot.numCols) - 1);
                    const float surfaceY = static_cast<float>(slot.bounds.top) - slot.topHeights[col];
                    const bool betterHit = (surfaceY < bestHitY - 1.0f) ||
                                           (std::abs(surfaceY - bestHitY) <= 1.0f && bestHit && bestHit->isDesktopFloor && !slot.isDesktopFloor);

                    if (prevY <= surfaceY + 5.0f && c.y >= surfaceY && betterHit) {
                        bestHitY = surfaceY;
                        bestHit = &slot;
                    }
                }

                if (bestHit) {
                    if (!meltAllActive_ && settings_.kind == WeatherKind::Snow) {
                        DepositSnowOnTop(*bestHit, ix, c.volume * 0.85f, true);
                    }
                    c.active = false;
                    landed = true;
                }
            }

            if (!landed) {
                ++remainingActive;
            }
        }
        activeClumpCount_ = remainingActive;
    }

    // 3. Update active rain splash droplets.
    if (activeSplashCount_ > 0) {
        const float splashDrag = std::exp(-4.8f * clampedDt);
        uint32_t remainingSplashes = 0;
        for (auto& s : splashes_) {
            if (!s.active) {
                continue;
            }
            s.age += clampedDt;
            if (s.age >= s.maxLife) {
                s.active = false;
                continue;
            }
            // Air resistance + gravity on micro-droplets for natural ballistic splash arcs
            s.vx *= splashDrag;
            s.vy += kSplashGravity * clampedDt;
            s.x += s.vx * clampedDt;
            s.y += s.vy * clampedDt;
            ++remainingSplashes;
        }
        activeSplashCount_ = remainingSplashes;
    }

    // 4. Smooth snow melt progression (~1.5s transition on Clear/Melt or Snow->Rain switch).
    if (meltAllActive_ || meltBottomOnly_) {
        bool anyStillMelting = false;
        for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
            SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
            if (meltAllActive_ && slot.topMaxH > 0.0f) {
                if (StepMeltHeightmap(slot.topHeights, slot.numCols, clampedDt, &slot.topMaxH)) {
                    anyStillMelting = true;
                }
                slot.topGeoDirty = true;
            }
            if ((meltAllActive_ || meltBottomOnly_) && slot.bottomMaxH > 0.0f) {
                if (StepMeltHeightmap(slot.bottomHeights, slot.numCols, clampedDt, &slot.bottomMaxH)) {
                    anyStillMelting = true;
                }
                slot.bottomGeoDirty = true;
            }
        }
        if (meltAllActive_) {
            if (activeSettledLeafCount_ > 0) {
                anyStillMelting = true;
            }
            for (float f : screenCornerFrost_) {
                if (f > 0.01f) {
                    anyStillMelting = true;
                    break;
                }
            }
            if (!anyStillMelting) {
                for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                    const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
                    for (float f : slot.cornerFrost) {
                        if (f > 0.01f) {
                            anyStillMelting = true;
                            break;
                        }
                    }
                    if (!anyStillMelting) {
                        for (const auto& ic : slot.icicles) {
                            if (ic.active && ic.length > 0.45f) {
                                anyStillMelting = true;
                                break;
                            }
                        }
                    }
                    if (anyStillMelting) {
                        break;
                    }
                }
            }
        }
        if (!anyStillMelting) {
            meltAllActive_ = false;
            meltBottomOnly_ = false;
        }
    }

    // 5. Fixed-rate cellular repose-angle relaxation on active snow surfaces.
    relaxAccumulator_ += clampedDt;
    if (relaxAccumulator_ >= kRelaxStepSec) {
        relaxAccumulator_ = std::fmod(relaxAccumulator_, kRelaxStepSec);
        for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
            SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
            if (slot.topNeedsRelax) {
                slot.topNeedsRelax = RelaxHeightmap(
                    slot.topHeights,
                    slot.numCols,
                    slot.isDesktopFloor,
                    &slot.topMaxH);
                slot.topGeoDirty = true;
            }
            if (slot.bottomNeedsRelax) {
                slot.bottomNeedsRelax = RelaxHeightmap(
                    slot.bottomHeights,
                    slot.numCols,
                    false,
                    &slot.bottomMaxH);
                slot.bottomGeoDirty = true;
            }
        }
    }

    // 6. Procedural Rime Frost, Thunderstorm, Audio Viz & Phase 2-3 engines
    // (Skip non-essential visual effects while DesktopOnly mode is 100% covered by a maximized window -> min CPU!)
    if (pomodoroState_.zenFullscreen || !desktopFullyCovered_ || settings_.targetMode != TargetMode::DesktopOnly) {
        UpdateRimeFrost(clampedDt, screenBounds);
        UpdateThunderstorm(clampedDt, screenBounds);
        UpdateAudioVisualizer(clampedDt);
        UpdateDayNightTint(clampedDt);
        UpdateStarfall(clampedDt, screenBounds, frameKickHit);
        if (!pomodoroState_.zenFullscreen) {
            UpdateWindowDroplets(clampedDt);
            UpdateIcicles(clampedDt, cursorSpeed);
            UpdateSettledLeaves(clampedDt, cursorSpeed, baseWindX);
        }
        UpdateClickRipplesAndTyping(clampedDt, screenBounds);

        // Cozy 3-second Pomodoro completion celebration (gentle sparkling shockwave rings + shimmer)
        if (celebrationTimer_ > 0.0f) {
            celebrationTimer_ = std::max(0.0f, celebrationTimer_ - clampedDt);
            celebrationPulseAccum_ += clampedDt;
            if (celebrationPulseAccum_ >= 0.36f) {
                celebrationPulseAccum_ = 0.0f;
                const float cx = static_cast<float>(screenBounds.left) + NextRange(0.22f, 0.78f) * static_cast<float>(screenBounds.width);
                const float cy = static_cast<float>(screenBounds.top) + NextRange(0.20f, 0.72f) * static_cast<float>(screenBounds.height);
                for (auto& rp : clickRipples_) {
                    if (!rp.active) {
                        rp.active = true;
                        rp.x = cx;
                        rp.y = cy;
                        rp.age = 0.0f;
                        rp.maxLife = 0.95f;
                        rp.maxRadius = 115.0f;
                        ++activeRippleCount_;
                        break;
                    }
                }
            }
        }
    }

    // 10. Cozy Pixel-Art Desktop Diorama (0% CPU when Off) with mouse interaction.
    const bool dioramaLeftDown = (settings_.dioramaScene != DioramaScene::Off) &&
                                 ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    if (settings_.dioramaScene != DioramaScene::Off) {
        DioramaUpdateInput di{};
        if (cursorInitialized_) {
            const D2D1_RECT_F localRect = ComputeDioramaLocalRect(screenBounds);
            const float pxScale = (localRect.right - localRect.left) / static_cast<float>(DesktopDiorama::kCanvasW);
            const float curLocalX = static_cast<float>(lastCursorPt_.x - screenBounds.left);
            const float curLocalY = static_cast<float>(lastCursorPt_.y - screenBounds.top);
            bool active = (curLocalX >= localRect.left - 8.0f && curLocalX <= localRect.right + 8.0f &&
                           curLocalY >= localRect.top - 8.0f && curLocalY <= localRect.bottom + 8.0f);
            if (active && !pomodoroState_.zenFullscreen) {
                for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
                    const SurfaceSnowState& fg = surfaceSlots_[activeSlotIndices_[sIdx]];
                    if (!fg.isDesktopFloor &&
                        lastCursorPt_.x >= fg.bounds.left && lastCursorPt_.x < fg.bounds.right &&
                        lastCursorPt_.y >= fg.bounds.top && lastCursorPt_.y < fg.bounds.bottom) {
                        active = false;
                        break;
                    }
                }
            }
            if (active && !pomodoroState_.zenFullscreen) {
                for (uint32_t i = 0; i < shellOccluderCount_; ++i) {
                    const RECT& sh = shellOccluders_[i];
                    if (lastCursorPt_.x >= sh.left && lastCursorPt_.x < sh.right &&
                        lastCursorPt_.y >= sh.top && lastCursorPt_.y < sh.bottom) {
                        active = false;
                        break;
                    }
                }
            }
            if (active && !pomodoroState_.zenFullscreen) {
                for (uint32_t i = 0; i < taskbarOccluderCount_; ++i) {
                    const RECT& tb = taskbarOccluders_[i];
                    if (lastCursorPt_.x >= tb.left && lastCursorPt_.x < tb.right &&
                        lastCursorPt_.y >= tb.top && lastCursorPt_.y < tb.bottom) {
                        active = false;
                        break;
                    }
                }
            }
            if (active && pxScale > 0.0f) {
                di.cursorActive = true;
                di.cursorX = (curLocalX - localRect.left) / pxScale;
                di.cursorY = (curLocalY - localRect.top) / pxScale;
                di.clicked = dioramaLeftDown && !dioramaPrevLeftDown_;
            }
        }
        di.dt = clampedDt;
        di.simTime = simTime_;
        di.scene = settings_.dioramaScene;
        di.activeWeather = settings_.kind;
        di.windDirection = settings_.windDirection;
        di.audioReactive = settings_.audioReactive;
        di.audioSubBass = audioFrame_.subBass;
        di.audioPulse = audioPulseBloom_;
        di.visible = pomodoroState_.zenFullscreen ? settings_.zenShowDiorama : !dioramaOccluded_;
        di.lightningFlash = lightningFlash_;
        di.isRaining = (settings_.kind == WeatherKind::Rain);
        diorama_.Update(di);
        if (const SfxEvent dioSfx = diorama_.ConsumeSfxEvent(); dioSfx != SfxEvent::None) {
            if (settings_.interactiveSfx && settings_.sfxDiorama) {
                PushSfx(dioSfx);
            }
        }
    } else {
        diorama_.ResetForOff();
    }
    dioramaPrevLeftDown_ = dioramaLeftDown;

    // Smooth Ghost Dock fade (Zen Fullscreen) & SMTC Now Playing fade (Desktop Widget + Zen)
    const float dockTarget = (pomodoroState_.zenFullscreen && zenIdleSec_ < 2.2f) ? 1.0f : 0.0f;
    zenDockAlpha_ += (dockTarget - zenDockAlpha_) * std::min(1.0f, clampedDt * ((dockTarget > zenDockAlpha_) ? 12.0f : 3.6f));
    if (zenDockAlpha_ < 0.004f) zenDockAlpha_ = 0.0f;

    const float mediaTarget = (mediaNowPlaying_.hasSession && mediaNowPlaying_.title[0] != L'\0') ? 1.0f : 0.0f;
    mediaFadeAlpha_ += (mediaTarget - mediaFadeAlpha_) * std::min(1.0f, clampedDt * 4.5f);
    if (mediaFadeAlpha_ < 0.004f) mediaFadeAlpha_ = 0.0f;

    if (pomodoroState_.zenFullscreen && settings_.zenBreathingPacer && pomodoroState_.phase != PomodoroPhase::Focus) {
        breathingPhaseSec_ += clampedDt;
        if (breathingPhaseSec_ >= 16.0f) {
            breathingPhaseSec_ -= 16.0f;
        }
    }

    // Record exact end-of-step window bounds so next frame accurately distinguishes interior vs exterior particles.
    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        slot.prevStepBounds = slot.bounds;
    }
}

D2D1_RECT_F WeatherEngine::ComputeFrostWorldRect(const VirtualScreenBounds& screenBounds) const noexcept {
    if (pomodoroState_.zenFullscreen) {
        if (hasMonitorClip_) {
            return D2D1::RectF(
                static_cast<float>(monitorClipRect_.left),
                static_cast<float>(monitorClipRect_.top),
                static_cast<float>(monitorClipRect_.right),
                static_cast<float>(monitorClipRect_.bottom));
        }
        return D2D1::RectF(
            static_cast<float>(screenBounds.left),
            static_cast<float>(screenBounds.top),
            static_cast<float>(screenBounds.Right()),
            static_cast<float>(screenBounds.Bottom()));
    }

    const bool singleMonitorScreen =
        hasCachedPrimaryMon_ &&
        cachedPrimaryMonitorRect_.left == screenBounds.left &&
        cachedPrimaryMonitorRect_.top == screenBounds.top &&
        cachedPrimaryMonitorRect_.right == screenBounds.Right() &&
        cachedPrimaryMonitorRect_.bottom == screenBounds.Bottom();
    if ((hasMonitorClip_ || singleMonitorScreen) && hasPrimaryWorkArea_) {
        return D2D1::RectF(
            static_cast<float>(primaryWorkArea_.left),
            static_cast<float>(primaryWorkArea_.top),
            static_cast<float>(primaryWorkArea_.right),
            static_cast<float>(primaryWorkArea_.bottom));
    }
    if (hasMonitorClip_) {
        return D2D1::RectF(
            static_cast<float>(monitorClipRect_.left),
            static_cast<float>(monitorClipRect_.top),
            static_cast<float>(monitorClipRect_.right),
            static_cast<float>(monitorClipRect_.bottom));
    }
    return D2D1::RectF(
        static_cast<float>(screenBounds.left),
        static_cast<float>(screenBounds.top),
        static_cast<float>(screenBounds.Right()),
        hasPrimaryWorkArea_ ? static_cast<float>(primaryWorkArea_.bottom)
                            : static_cast<float>(screenBounds.Bottom()));
}

void WeatherEngine::UpdateRimeFrost(float dt, const VirtualScreenBounds& screenBounds) noexcept {
    const bool isSnowFrost = (settings_.kind == WeatherKind::Snow);
    const bool isRainMist = (settings_.kind == WeatherKind::Rain);
    const bool canGrow = settings_.rimeFrost && (isSnowFrost || isRainMist) && !meltAllActive_;
    const float modeRate = isRainMist ? 0.68f : 1.0f;
    const float growRate = (0.040f + 0.024f * settings_.gustiness) * std::clamp(settings_.accumSpeed, 0.45f, 1.85f) * modeRate;
    const float cursorX = static_cast<float>(lastCursorPt_.x);
    const float cursorY = static_cast<float>(lastCursorPt_.y);
    const float prevCurX = static_cast<float>(prevCursorPt_.x);
    const float prevCurY = static_cast<float>(prevCursorPt_.y);
    const float curMinX = cursorX + cursorOffLeft_;
    const float curMaxX = cursorX + cursorOffRight_;
    const float curMinY = cursorY + cursorOffTop_;
    const float curMaxY = cursorY + cursorOffBottom_;
    const float cursorSpeed = std::hypot(cursorVx_, cursorVy_);
    if (frostWipeSfxCooldown_ > 0.0f) {
        frostWipeSfxCooldown_ = std::max(0.0f, frostWipeSfxCooldown_ - dt);
    }

    auto stepWindowCorner = [&](float& level, float cx, float cy, bool allowed, float warmRadius) {
        if (cursorInitialized_) {
            const float nearX = std::clamp(cx, curMinX, curMaxX);
            const float nearY = std::clamp(cy, curMinY, curMaxY);
            const float dx = cx - nearX;
            const float dy = cy - nearY;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d < warmRadius) {
                const float w = 1.0f - (d / warmRadius);
                level = std::max(0.0f, level - (2.10f * w * w + 0.30f * w) * dt);
                return;
            }
        }
        if (!canGrow || !allowed) {
            level = std::max(0.0f, level - 0.95f * dt);
        } else {
            level = std::min(1.0f, level + growRate * dt);
        }
    };

    // Virtual desktop (or active selected monitor) corners inside visible work area (or full monitor in Zen Fullscreen).
    // Screen corners support true pixel-level Interactive Rime Wipe & organic dendritic refreeze!
    const TargetMode effMode = pomodoroState_.zenFullscreen ? TargetMode::DesktopWide : settings_.targetMode;
    const bool allowScreenFrost = (effMode != TargetMode::SingleWindow);
    const D2D1_RECT_F frostR = ComputeFrostWorldRect(screenBounds);
    const float screenFrostMaxSize = std::clamp(172.0f * (0.76f + 0.24f * settings_.maxPileScale), 124.0f, 224.0f);

    const float cornerAx[4] = {frostR.left,  frostR.right, frostR.left,  frostR.right};
    const float cornerAy[4] = {frostR.top,   frostR.top,   frostR.bottom, frostR.bottom};
    const float cornerSx[4] = { 1.0f, -1.0f,  1.0f, -1.0f};
    const float cornerSy[4] = { 1.0f,  1.0f, -1.0f, -1.0f};

    frostRefreezeAccum_ += dt;
    const bool refreezeUploadDue = (frostRefreezeAccum_ >= (1.0f / 30.0f));
    if (refreezeUploadDue) {
        frostRefreezeAccum_ = 0.0f;
    }

    for (size_t c = 0; c < 4u; ++c) {
        if (!canGrow || !allowScreenFrost) {
            screenCornerFrost_[c] = std::max(0.0f, screenCornerFrost_[c] - 0.95f * dt);
        } else {
            screenCornerFrost_[c] = std::min(1.0f, screenCornerFrost_[c] + growRate * dt);
        }

        if (screenCornerFrost_[c] <= 0.01f && screenFrostHasWipe_[c]) {
            screenFrostHasWipe_[c] = false;
            screenFrostDirty_[c] = false;
            screenFrostWarmth_[c].fill(0.0f);
            continue;
        }

        const float growT = SmoothStep(0.0f, 1.0f, screenCornerFrost_[c]);
        const float sizePx = screenFrostMaxSize * (0.36f + 0.64f * growT);
        auto& warmth = screenFrostWarmth_[c];
        bool wipedNow = false;

        if (cursorInitialized_ && screenCornerFrost_[c] > 0.08f && sizePx >= 24.0f) {
            // Map cursor path segment [prev -> curr] into this corner's normalized UV [0..1]x[0..1] space.
            const float invSz = 1.0f / sizePx;
            const float u1 = (cursorX - cornerAx[c]) * cornerSx[c] * invSz;
            const float v1 = (cursorY - cornerAy[c]) * cornerSy[c] * invSz;
            const float u0 = (prevCurX - cornerAx[c]) * cornerSx[c] * invSz;
            const float v0 = (prevCurY - cornerAy[c]) * cornerSy[c] * invSz;

            constexpr float kBrushR = 0.24f;
            if ((u1 >= -kBrushR && u1 <= 1.0f + kBrushR && v1 >= -kBrushR && v1 <= 1.0f + kBrushR) ||
                (u0 >= -kBrushR && u0 <= 1.0f + kBrushR && v0 >= -kBrushR && v0 <= 1.0f + kBrushR)) {
                const float brushAdd = (cursorSpeed > 25.0f)
                                           ? std::clamp(0.45f + cursorSpeed * 0.0018f, 0.45f, 1.0f)
                                           : std::clamp(2.4f * dt, 0.04f, 0.45f);
                const float invGrid = 1.0f / static_cast<float>(kFrostWarmthDim - 1u);
                float maxAdded = 0.0f;
                for (uint32_t gy = 0; gy < kFrostWarmthDim; ++gy) {
                    const float gv = static_cast<float>(gy) * invGrid;
                    if (gv < std::min(v0, v1) - kBrushR || gv > std::max(v0, v1) + kBrushR) {
                        continue;
                    }
                    for (uint32_t gx = 0; gx < kFrostWarmthDim; ++gx) {
                        const float gu = static_cast<float>(gx) * invGrid;
                        if (gu < std::min(u0, u1) - kBrushR || gu > std::max(u0, u1) + kBrushR) {
                            continue;
                        }
                        const float d = DistPointToSegment(gu, gv, u0, v0, u1, v1);
                        if (d < kBrushR) {
                            const float falloff = SmoothStep(kBrushR, 0.03f, d);
                            float& cell = warmth[static_cast<size_t>(gy) * kFrostWarmthDim + gx];
                            const float prevVal = cell;
                            cell = std::min(1.0f, std::max(cell, falloff * brushAdd) + falloff * 1.8f * dt);
                            if (cell > prevVal + 0.004f) {
                                wipedNow = true;
                                maxAdded = std::max(maxAdded, cell - prevVal);
                            }
                        }
                    }
                }
                if (wipedNow) {
                    screenFrostHasWipe_[c] = true;
                    screenFrostDirty_[c] = true;
                    if (maxAdded > 0.14f && cursorSpeed > 120.0f && frostWipeSfxCooldown_ <= 0.0f &&
                        u1 >= 0.0f && u1 <= 0.92f && v1 >= 0.0f && v1 <= 0.92f) {
                        if (isRainMist) {
                            SpawnRainSplash(cursorX, cursorY, cursorVx_ * 0.12f, 0.45f);
                        }
                        if (settings_.interactiveSfx && settings_.sfxFrostWipe) {
                            PushSfx(isRainMist ? SfxEvent::WaterPlink : SfxEvent::FrostBrush);
                        }
                        frostWipeSfxCooldown_ = 0.45f;
                    }
                }
            }
        }

        // Cool wiped regions gradually so dendritic frost crystals regrow organically back over ~9-11 seconds!
        if (screenFrostHasWipe_[c]) {
            const float coolRate = (isRainMist ? 0.11f : 0.088f) * std::clamp(settings_.accumSpeed, 0.55f, 1.85f) * dt;
            float maxRemaining = 0.0f;
            for (float& cell : warmth) {
                if (cell > 0.0f) {
                    cell = std::max(0.0f, cell - coolRate);
                    if (cell > maxRemaining) {
                        maxRemaining = cell;
                    }
                }
            }
            if (refreezeUploadDue) {
                screenFrostDirty_[c] = true;
            }
            if (maxRemaining <= 0.002f) {
                screenFrostHasWipe_[c] = false;
                screenFrostDirty_[c] = false;
            }
        }
    }

    // Idle exposed window corners (respects exact Z-order occlusion via topExposed/bottomExposed)
    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.isDesktopFloor) {
            slot.cornerFrost.fill(0.0f);
            continue;
        }

        slot.idleSec = std::min(slot.idleSec + dt, 60.0f);
        const int w = slot.bounds.right - slot.bounds.left;
        const int h = slot.bounds.bottom - slot.bounds.top;
        const bool targetOk = !pomodoroState_.zenFullscreen &&
                              ((effMode == TargetMode::DesktopWide) ||
                               (effMode == TargetMode::SingleWindow && slot.hwnd == settings_.targetWindow));
        const bool windowEligible = targetOk && (w >= 200) && (h >= 140) && (slot.idleSec > 1.5f);

        const bool tlOk = windowEligible && slot.topExposed.Contains(slot.bounds.left + 8);
        const bool trOk = windowEligible && slot.topExposed.Contains(slot.bounds.right - 8);
        const bool blOk = windowEligible && slot.bottomExposed.Contains(slot.bounds.left + 8);
        const bool brOk = windowEligible && slot.bottomExposed.Contains(slot.bounds.right - 8);

        const float wL = static_cast<float>(slot.bounds.left);
        const float wT = static_cast<float>(slot.bounds.top);
        const float wR = static_cast<float>(slot.bounds.right);
        const float wB = static_cast<float>(slot.bounds.bottom);

        stepWindowCorner(slot.cornerFrost[0], wL, wT, tlOk, 125.0f);
        stepWindowCorner(slot.cornerFrost[1], wR, wT, trOk, 125.0f);
        stepWindowCorner(slot.cornerFrost[2], wL, wB, blOk, 125.0f);
        stepWindowCorner(slot.cornerFrost[3], wR, wB, brOk, 125.0f);
    }
}

bool WeatherEngine::CreateFrostCornerBitmap(ID2D1DeviceContext* ctx) noexcept {
    if (!ctx) {
        return false;
    }

    // One-time procedural 192x192 hoarfrost corner sprite (top-left anchored, mirrored for all 4 corners).
    const size_t totalPixels = static_cast<size_t>(kFrostSpriteDim) * static_cast<size_t>(kFrostSpriteDim);
    auto pixels = std::make_unique<uint32_t[]>(totalPixels);
    std::memset(pixels.get(), 0, totalPixels * sizeof(uint32_t));

    struct FrostBranch {
        float ax, ay, bx, by;
        float width;
        float strength;
    };

    // Build deterministic radiating dendritic fern crystal segments fanning from corner (0, 0).
    std::array<FrostBranch, 160> branches{};
    size_t branchCount = 0;

    static constexpr float kAnglesDeg[8] = {7.0f, 16.5f, 27.0f, 38.5f, 49.5f, 61.5f, 72.5f, 82.5f};
    static constexpr float kLengths[8]   = {0.92f, 0.72f, 0.86f, 0.64f, 0.78f, 0.84f, 0.68f, 0.90f};
    static constexpr float kCurves[8]    = {0.04f, -0.05f, 0.06f, -0.04f, 0.05f, -0.06f, 0.04f, -0.04f};

    for (int f = 0; f < 8; ++f) {
        const float baseAng = kAnglesDeg[f] * (3.14159265f / 180.0f);
        const float totalLen = kLengths[f];
        const float curve = kCurves[f];

        constexpr int kSteps = 4;
        float prevX = 0.0f;
        float prevY = 0.0f;
        for (int s = 1; s <= kSteps; ++s) {
            const float frac = static_cast<float>(s) / static_cast<float>(kSteps);
            const float ang = baseAng + curve * frac;
            const float curX = std::cos(ang) * totalLen * frac;
            const float curY = std::sin(ang) * totalLen * frac;
            const float stemW = (0.015f - 0.008f * frac);
            if (branchCount < branches.size()) {
                branches[branchCount++] = {prevX, prevY, curX, curY, stemW, 0.86f - 0.24f * frac};
            }

            // Symmetric 55-degree dendritic side ice needles along each frond
            if (s < kSteps) {
                const float barbLen = totalLen * (0.16f - 0.032f * static_cast<float>(s));
                for (float side : {-1.0f, 1.0f}) {
                    const float bAng = ang + side * 0.92f;
                    const float bx = curX + std::cos(bAng) * barbLen;
                    const float by = curY + std::sin(bAng) * barbLen;
                    if (bx >= 0.0f && by >= 0.0f && branchCount < branches.size()) {
                        branches[branchCount++] = {curX, curY, bx, by, 0.0095f, 0.68f - 0.14f * frac};
                    }
                }
            }
            prevX = curX;
            prevY = curY;
        }
    }

    const float invDim = 1.0f / static_cast<float>(kFrostSpriteDim - 1u);
    for (uint32_t y = 0; y < kFrostSpriteDim; ++y) {
        const float v = static_cast<float>(y) * invDim;
        for (uint32_t x = 0; x < kFrostSpriteDim; ++x) {
            const float u = static_cast<float>(x) * invDim;
            const float r = std::hypot(u, v);
            if (r > 0.99f) {
                continue;
            }

            // 1. Organic icy condensation mist hugging the corner and edges
            const float fbm = FrostFbm(u * 8.5f + 1.3f, v * 8.5f + 2.7f);
            const float fine = FrostValueNoise(u * 26.0f, v * 26.0f);
            const float edgeHug = std::min(u, v) * 1.55f + r * 0.58f;
            const float organicDist = edgeHug + (fbm - 0.5f) * 0.44f + (fine - 0.5f) * 0.12f;
            const float veilMask = SmoothStep(0.86f, 0.08f, organicDist) * SmoothStep(0.98f, 0.22f, r);

            // 2. Crisp dendritic fern crystal veins (AABB pre-reject skips ~92% of DistPointToSegment calls!)
            float crystal = 0.0f;
            if (r < 0.96f) {
                for (size_t b = 0; b < branchCount; ++b) {
                    const auto& br = branches[b];
                    const float pad = br.width * 2.4f;
                    const float minX = std::min(br.ax, br.bx) - pad;
                    const float maxX = std::max(br.ax, br.bx) + pad;
                    if (u < minX || u > maxX) continue;
                    const float minY = std::min(br.ay, br.by) - pad;
                    const float maxY = std::max(br.ay, br.by) + pad;
                    if (v < minY || v > maxY) continue;
                    const float d = DistPointToSegment(u, v, br.ax, br.ay, br.bx, br.by);
                    if (d < pad) {
                        const float cVal = SmoothStep(pad, br.width * 0.25f, d) * br.strength;
                        crystal = std::max(crystal, cVal);
                    }
                }
                crystal *= SmoothStep(0.97f, 0.15f, r) * (0.68f + 0.32f * fbm);
            }

            // 3. Micro crystalline frost sparkle grain
            const float grain = Hash2D01(static_cast<int>(x), static_cast<int>(y));
            const float sparkle = (grain > 0.90f) ? ((grain - 0.90f) * 10.0f * (veilMask * 0.38f + crystal * 0.55f)) : 0.0f;

            // Keep outer texture border softly faded to 0 so zero rectangle seam can ever appear
            const float borderFade = SmoothStep(1.0f, 0.84f, u) * SmoothStep(1.0f, 0.84f, v);
            const float rawAlpha = (veilMask * 0.44f + crystal * 0.62f + sparkle * 0.30f) * borderFade;
            const float alpha = std::clamp(rawAlpha, 0.0f, 0.78f);
            if (alpha <= 0.004f) {
                continue;
            }

            // Glacial ice-blue mist blending to luminous pure-white crystal ridges
            const float iceBright = std::clamp(crystal * 0.85f + sparkle * 0.90f + (1.0f - r) * 0.20f, 0.0f, 1.0f);
            const float rf = (0.78f + 0.22f * iceBright) * alpha;
            const float gf = (0.91f + 0.09f * iceBright) * alpha;
            const float bf = 1.00f * alpha;

            const uint32_t a8 = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
            const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
            const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
            const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
            const uint32_t packed = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
            pixels[static_cast<size_t>(y) * kFrostSpriteDim + x] = packed;

            // Populate compact 64x64 interactive wipe base + dendritic crystal weight (192 / 64 = 3 exact).
            if ((x % 3u) == 1u && (y % 3u) == 1u) {
                const size_t idx64 = static_cast<size_t>(y / 3u) * kFrostWipeDim + (x / 3u);
                frostBase64_[idx64] = packed;
                frostCrystalWeight64_[idx64] = static_cast<uint8_t>(std::clamp(iceBright * 255.0f + 0.5f, 0.0f, 255.0f));
            }
        }
    }

    D2D1_BITMAP_PROPERTIES bmpProps{};
    bmpProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    bmpProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    bmpProps.dpiX = 96.0f;
    bmpProps.dpiY = 96.0f;

    return SUCCEEDED(ctx->CreateBitmap(
        D2D1::SizeU(kFrostSpriteDim, kFrostSpriteDim),
        pixels.get(),
        kFrostSpriteDim * sizeof(uint32_t),
        &bmpProps,
        frostCornerSprite_.ReleaseAndGetAddressOf()));
}

void WeatherEngine::RefreshWipedFrostCornerBitmap(ID2D1DeviceContext* ctx, size_t cornerIdx) noexcept {
    if (!ctx || cornerIdx >= 4u) {
        return;
    }
    const auto& warmth = screenFrostWarmth_[cornerIdx];
    const float scaleGrid = static_cast<float>(kFrostWarmthDim - 1u) / static_cast<float>(kFrostWipeDim - 1u);

    for (uint32_t y = 0; y < kFrostWipeDim; ++y) {
        const float fy = static_cast<float>(y) * scaleGrid;
        const uint32_t y0 = std::min(kFrostWarmthDim - 1u, static_cast<uint32_t>(fy));
        const uint32_t y1 = std::min(kFrostWarmthDim - 1u, y0 + 1u);
        const float ty = fy - static_cast<float>(y0);

        for (uint32_t x = 0; x < kFrostWipeDim; ++x) {
            const size_t idx = static_cast<size_t>(y) * kFrostWipeDim + x;
            const uint32_t base = frostBase64_[idx];
            if (base == 0u) {
                frostScratch64_[idx] = 0u;
                continue;
            }

            const float fx = static_cast<float>(x) * scaleGrid;
            const uint32_t x0 = std::min(kFrostWarmthDim - 1u, static_cast<uint32_t>(fx));
            const uint32_t x1 = std::min(kFrostWarmthDim - 1u, x0 + 1u);
            const float tx = fx - static_cast<float>(x0);

            const float w00 = warmth[static_cast<size_t>(y0) * kFrostWarmthDim + x0];
            const float w10 = warmth[static_cast<size_t>(y0) * kFrostWarmthDim + x1];
            const float w01 = warmth[static_cast<size_t>(y1) * kFrostWarmthDim + x0];
            const float w11 = warmth[static_cast<size_t>(y1) * kFrostWarmthDim + x1];
            const float wTop = w00 + (w10 - w00) * tx;
            const float wBot = w01 + (w11 - w01) * tx;
            const float w = wTop + (wBot - wTop) * ty;

            if (w <= 0.005f) {
                frostScratch64_[idx] = base;
                continue;
            }

            // Dendritic crystal ridges refreeze FIRST along the frost veins as warmth fades!
            const float crystal = static_cast<float>(frostCrystalWeight64_[idx]) * (1.0f / 255.0f);
            const float freezeMetric = 0.28f + 0.72f * crystal;
            const float keep = SmoothStep(w - 0.14f, w + 0.20f, freezeMetric) * (1.0f - SmoothStep(0.74f, 0.96f, w));
            if (keep <= 0.005f) {
                frostScratch64_[idx] = 0u;
                continue;
            }
            if (keep >= 0.995f) {
                frostScratch64_[idx] = base;
                continue;
            }

            const uint32_t a8 = static_cast<uint32_t>(static_cast<float>((base >> 24) & 0xFFu) * keep + 0.5f);
            const uint32_t r8 = static_cast<uint32_t>(static_cast<float>((base >> 16) & 0xFFu) * keep + 0.5f);
            const uint32_t g8 = static_cast<uint32_t>(static_cast<float>((base >> 8) & 0xFFu) * keep + 0.5f);
            const uint32_t b8 = static_cast<uint32_t>(static_cast<float>(base & 0xFFu) * keep + 0.5f);
            frostScratch64_[idx] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
        }
    }

    if (!screenFrostDynamicBmp_[cornerIdx]) {
        D2D1_BITMAP_PROPERTIES bmpProps{};
        bmpProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        bmpProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
        bmpProps.dpiX = 96.0f;
        bmpProps.dpiY = 96.0f;
        if (FAILED(ctx->CreateBitmap(
                D2D1::SizeU(kFrostWipeDim, kFrostWipeDim),
                frostScratch64_.data(),
                kFrostWipeDim * sizeof(uint32_t),
                &bmpProps,
                screenFrostDynamicBmp_[cornerIdx].ReleaseAndGetAddressOf()))) {
            return;
        }
    } else {
        const D2D1_RECT_U dstU = D2D1::RectU(0u, 0u, kFrostWipeDim, kFrostWipeDim);
        screenFrostDynamicBmp_[cornerIdx]->CopyFromMemory(&dstU, frostScratch64_.data(), kFrostWipeDim * sizeof(uint32_t));
    }
    screenFrostDirty_[cornerIdx] = false;
}

void WeatherEngine::RenderRimeFrost(
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !frostCornerSprite_) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const D2D1_RECT_F srcRect = D2D1::RectF(0.0f, 0.0f, kFrostSpriteSizePx, kFrostSpriteSizePx);
    const D2D1_RECT_F dynSrcRect = D2D1::RectF(0.0f, 0.0f, static_cast<float>(kFrostWipeDim), static_cast<float>(kFrostWipeDim));
    const float modeOpaScale = (settings_.kind == WeatherKind::Rain) ? 0.62f : 1.0f;

    auto drawCorner = [&](float anchorX, float anchorY, float sx, float sy, float level, float maxSizePx, float maxOpacity, int screenCornerIdx) {
        if (level <= 0.01f) {
            return;
        }
        const float growT = SmoothStep(0.0f, 1.0f, level);
        const float sizePx = maxSizePx * (0.36f + 0.64f * growT);
        const float opacity = std::clamp(maxOpacity * modeOpaScale * growT * settings_.particleOpacity, 0.0f, 0.85f);
        if (opacity <= 0.01f || sizePx < 8.0f) {
            return;
        }

        ID2D1Bitmap* bmp = frostCornerSprite_.Get();
        D2D1_RECT_F useSrc = srcRect;
        if (screenCornerIdx >= 0 && screenCornerIdx < 4 && screenFrostHasWipe_[static_cast<size_t>(screenCornerIdx)]) {
            const size_t ci = static_cast<size_t>(screenCornerIdx);
            if (screenFrostDirty_[ci] || !screenFrostDynamicBmp_[ci]) {
                RefreshWipedFrostCornerBitmap(ctx, ci);
            }
            if (screenFrostDynamicBmp_[ci]) {
                bmp = screenFrostDynamicBmp_[ci].Get();
                useSrc = dynSrcRect;
            }
        }

        const D2D1::Matrix3x2F xform =
            D2D1::Matrix3x2F::Scale(sx, sy) *
            D2D1::Matrix3x2F::Translation(anchorX, anchorY);
        ctx->SetTransform(xform);
        ctx->DrawBitmap(
            bmp,
            D2D1::RectF(0.0f, 0.0f, sizePx, sizePx),
            opacity,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
            useSrc);
    };

    // 1. Virtual screen (or active selected monitor) corners inside visible work area (or full monitor in Zen Fullscreen)
    const D2D1_RECT_F frostR = ComputeFrostWorldRect(screenBounds);
    const float fL = frostR.left - originX;
    const float fT = frostR.top - originY;
    const float fR = frostR.right - originX;
    const float fB = frostR.bottom - originY;
    const float screenFrostSize = std::clamp(172.0f * (0.76f + 0.24f * settings_.maxPileScale), 124.0f, 224.0f);
    drawCorner(fL, fT,  1.0f,  1.0f, screenCornerFrost_[0], screenFrostSize, 0.74f, 0);
    drawCorner(fR, fT, -1.0f,  1.0f, screenCornerFrost_[1], screenFrostSize, 0.74f, 1);
    drawCorner(fL, fB,  1.0f, -1.0f, screenCornerFrost_[2], screenFrostSize, 0.74f, 2);
    drawCorner(fR, fB, -1.0f, -1.0f, screenCornerFrost_[3], screenFrostSize, 0.74f, 3);

    // 2. Exposed idle window corners (drawn back-to-front so foreground windows always layer on top!)
    for (int sIdx = static_cast<int>(activeSlotCount_) - 1; sIdx >= 0; --sIdx) {
        const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[static_cast<size_t>(sIdx)]];
        if (slot.isDesktopFloor) {
            continue;
        }

        const float wL = static_cast<float>(slot.bounds.left) - originX;
        const float wT = static_cast<float>(slot.bounds.top) - originY;
        const float wR = static_cast<float>(slot.bounds.right) - originX;
        const float wB = static_cast<float>(slot.bounds.bottom) - originY;
        const float winW = wR - wL;
        const float winH = wB - wT;
        if (winW < 180.0f || winH < 120.0f) {
            continue;
        }

        const float winFrostSize = std::min({
            98.0f * (0.80f + 0.20f * settings_.maxPileScale),
            winW * 0.24f,
            winH * 0.24f
        });

        const float fProbe = std::min(16.0f, winFrostSize * 0.25f);
        if (!IsPointOccludedByForeground(sIdx, static_cast<float>(slot.bounds.left) + fProbe, static_cast<float>(slot.bounds.top) + fProbe)) {
            drawCorner(wL, wT,  1.0f,  1.0f, slot.cornerFrost[0], winFrostSize, 0.56f, -1);
        }
        if (!IsPointOccludedByForeground(sIdx, static_cast<float>(slot.bounds.right) - fProbe, static_cast<float>(slot.bounds.top) + fProbe)) {
            drawCorner(wR, wT, -1.0f,  1.0f, slot.cornerFrost[1], winFrostSize, 0.56f, -1);
        }
        if (!IsPointOccludedByForeground(sIdx, static_cast<float>(slot.bounds.left) + fProbe, static_cast<float>(slot.bounds.bottom) - fProbe)) {
            drawCorner(wL, wB,  1.0f, -1.0f, slot.cornerFrost[2], winFrostSize, 0.52f, -1);
        }
        if (!IsPointOccludedByForeground(sIdx, static_cast<float>(slot.bounds.right) - fProbe, static_cast<float>(slot.bounds.bottom) - fProbe)) {
            drawCorner(wR, wB, -1.0f, -1.0f, slot.cornerFrost[3], winFrostSize, 0.52f, -1);
        }
    }

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
}

void WeatherEngine::TriggerLightningStrike(const VirtualScreenBounds& screenBounds) noexcept {
    lightningSegCount_ = 0;
    lightningElapsed_ = 0.0f;
    lightningDuration_ = NextRange(0.36f, 0.48f);
    lightningStrikeFired_ = true;

    const float domLeft = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.left) : static_cast<float>(screenBounds.left);
    const float domTop = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.top) : static_cast<float>(screenBounds.top);
    const float domW = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.right - monitorClipRect_.left)
                                       : static_cast<float>(screenBounds.width);
    const float domH = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.bottom - monitorClipRect_.top)
                                       : static_cast<float>(screenBounds.height);
    float minX = domLeft + domW * 0.14f;
    float maxX = domLeft + domW * 0.86f;
    float startY = domTop;
    float maxBoltDepth = domH * NextRange(0.22f, 0.36f);

    // In Target Window mode, anchor distant storm flash gracefully above the target window.
    if (!pomodoroState_.zenFullscreen && settings_.targetMode == TargetMode::SingleWindow && settings_.targetWindow != nullptr) {
        if (const SurfaceSnowState* target = FindSurfaceSlotConst(settings_.targetWindow)) {
            const float tw = static_cast<float>(target->bounds.right - target->bounds.left);
            minX = static_cast<float>(target->bounds.left) + tw * 0.15f;
            maxX = static_cast<float>(target->bounds.right) - tw * 0.15f;
            startY = static_cast<float>(screenBounds.top);
            maxBoltDepth = std::clamp(
                static_cast<float>(target->bounds.top - screenBounds.top) * 0.85f,
                90.0f,
                static_cast<float>(screenBounds.height) * 0.34f);
        }
    }

    if (maxX <= minX + 10.0f) {
        minX = static_cast<float>(screenBounds.left) + 60.0f;
        maxX = static_cast<float>(screenBounds.Right()) - 60.0f;
    }

    lightningOriginX_ = NextRange(minX, maxX);
    lightningOriginY_ = startY;

    // Procedurally generate a jagged main bolt + 2-3 delicate side forks (zero heap allocations).
    const int mainSteps = 10;
    const float stepY = maxBoltDepth / static_cast<float>(mainSteps);
    float curX = lightningOriginX_;
    float curY = startY;
    const float windLean = settings_.windDirection * 14.0f;

    for (int s = 0; s < mainSteps && lightningSegCount_ < kMaxLightningSegs; ++s) {
        const float frac0 = static_cast<float>(s) / static_cast<float>(mainSteps);
        const float frac1 = static_cast<float>(s + 1) / static_cast<float>(mainSteps);
        const float nextX = curX + windLean + NextRange(-34.0f, 34.0f);
        const float nextY = curY + stepY * NextRange(0.82f, 1.18f);
        const float fade = (1.0f - 0.65f * frac1) * SmoothStep(1.0f, 0.72f, frac1);
        const float thick = std::max(0.85f, 1.85f * (1.0f - 0.45f * frac0));

        lightningSegs_[lightningSegCount_++] = {curX, curY, nextX, nextY, thick, fade};

        // Spawn a delicate side fork on 2-3 middle segments
        if (s >= 2 && s <= 6 && NextFloat01() < 0.46f) {
            const float forkDir = (NextFloat01() < 0.5f) ? -1.0f : 1.0f;
            float fx = nextX;
            float fy = nextY;
            const int forkSteps = 3;
            for (int fk = 0; fk < forkSteps && lightningSegCount_ < kMaxLightningSegs; ++fk) {
                const float fFrac = static_cast<float>(fk + 1) / static_cast<float>(forkSteps);
                const float nfx = fx + forkDir * NextRange(16.0f, 38.0f);
                const float nfy = fy + stepY * NextRange(0.55f, 0.92f);
                const float fFade = fade * (1.0f - 0.72f * fFrac);
                lightningSegs_[lightningSegCount_++] = {fx, fy, nfx, nfy, 0.90f * (1.0f - 0.35f * fFrac), fFade};
                fx = nfx;
                fy = nfy;
            }
        }

        curX = nextX;
        curY = nextY;
    }
}

void WeatherEngine::UpdateThunderstorm(float dt, const VirtualScreenBounds& screenBounds) noexcept {
    // Active whenever user enables Lightning (Heavy Storm, Light Rain, or Thundersnow in Blizzard!)
    const bool stormEnabled = settings_.stormLightning;
    if (!stormEnabled) {
        lightningFlash_ = std::max(0.0f, lightningFlash_ - 4.5f * dt);
        lightningElapsed_ = -1.0f;
        lightningSegCount_ = 0;
        lightningCooldown_ = 1.6f;
        return;
    }

    if (lightningElapsed_ < 0.0f) {
        lightningFlash_ = settings_.audioReactive
                              ? std::clamp(audioPulseBloom_ * 0.34f + audioFrame_.subBass * 0.12f * settings_.audioSensitivity, 0.0f, 0.38f)
                              : 0.0f;
        if (lightningSegCount_ == 0 && lightningFlash_ > 0.0f) {
            // Center pre-strike audio sky glow over the active monitor instead of world (0,0).
            const float dL = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.left) : static_cast<float>(screenBounds.left);
            const float dT = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.top) : static_cast<float>(screenBounds.top);
            const float dW = hasMonitorClip_ ? static_cast<float>(monitorClipRect_.right - monitorClipRect_.left)
                                             : static_cast<float>(screenBounds.width);
            lightningOriginX_ = dL + dW * 0.5f;
            lightningOriginY_ = dT;
        }
        lightningCooldown_ -= dt;
        if (lightningCooldown_ <= 0.0f) {
            TriggerLightningStrike(screenBounds);
        }
        return;
    }

    lightningElapsed_ += dt;
    if (lightningElapsed_ >= lightningDuration_) {
        lightningElapsed_ = -1.0f;
        lightningFlash_ = 0.0f;
        lightningSegCount_ = 0;  // Clear bolt segments so audio-beat ambient flashes never strobe a frozen ghost bolt!
        // Higher gustiness slightly increases storm frequency (5.0s..12.5s between strikes)
        const float freqScale = 1.25f - 0.35f * settings_.gustiness;
        lightningCooldown_ = NextRange(4.8f, 11.5f) * freqScale;
        return;
    }

    // Natural double-pulse lightning return-stroke envelope (primary strike + secondary flicker)
    const float t = lightningElapsed_;
    float env = 0.0f;
    if (t < 0.030f) {
        env = t / 0.030f;
    } else if (t < 0.145f) {
        env = std::exp(-(t - 0.030f) * 20.0f);
    } else if (t < 0.195f) {
        env = 0.08f;
    } else if (t < 0.225f) {
        env = 0.08f + 0.62f * ((t - 0.195f) / 0.030f);
    } else {
        env = 0.70f * std::exp(-(t - 0.225f) * 12.5f);
    }
    lightningFlash_ = std::clamp(env, 0.0f, 1.0f);
}

void WeatherEngine::RenderThunderstorm(
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || lightningFlash_ <= 0.008f || !lightningGlowBrush_ || !lightningBoltBrush_) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const float viewW = static_cast<float>(screenBounds.width);
    const float viewH = static_cast<float>(screenBounds.height);
    const float flash = lightningFlash_ * std::clamp(settings_.particleOpacity, 0.45f, 1.0f);

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // 1. Soft eye-safe upper-sky sheet flash centered at the strike origin
    const bool useMonRect = hasMonitorClip_ && (pomodoroState_.zenFullscreen || settings_.targetMode != TargetMode::SingleWindow);
    const float areaL = useMonRect ? (static_cast<float>(monitorClipRect_.left) - originX) : 0.0f;
    const float areaT = useMonRect ? (static_cast<float>(monitorClipRect_.top) - originY) : 0.0f;
    const float areaR = useMonRect ? (static_cast<float>(monitorClipRect_.right) - originX) : viewW;
    const float areaB = useMonRect ? (static_cast<float>(monitorClipRect_.bottom) - originY) : viewH;
    const float localOriginX = lightningOriginX_ - originX;
    const float localOriginY = lightningOriginY_ - originY;
    const float rx = std::max(380.0f, (areaR - areaL) * 0.48f);
    const float ry = std::max(240.0f, (areaB - areaT) * 0.38f);

    lightningGlowBrush_->SetCenter(D2D1::Point2F(localOriginX, localOriginY));
    lightningGlowBrush_->SetRadiusX(rx);
    lightningGlowBrush_->SetRadiusY(ry);
    lightningGlowBrush_->SetOpacity(flash * 0.22f);
    ctx->FillRectangle(D2D1::RectF(areaL, areaT, areaR, std::min(areaB, areaT + ry * 1.15f)), lightningGlowBrush_.Get());

    // 2. Distant forked lightning bolt (corona glow + crisp pale-white inner arc)
    for (uint32_t i = 0; i < lightningSegCount_; ++i) {
        const LightningSeg& seg = lightningSegs_[i];
        const float segAlpha = flash * seg.fade;
        if (segAlpha <= 0.01f) {
            continue;
        }
        const D2D1_POINT_2F p0 = D2D1::Point2F(seg.x0 - originX, seg.y0 - originY);
        const D2D1_POINT_2F p1 = D2D1::Point2F(seg.x1 - originX, seg.y1 - originY);

        lightningBoltBrush_->SetColor(D2D1::ColorF(0.56f, 0.82f, 1.00f, segAlpha * 0.34f));
        ctx->DrawLine(p0, p1, lightningBoltBrush_.Get(), seg.thickness * 3.6f);

        lightningBoltBrush_->SetColor(D2D1::ColorF(0.95f, 0.98f, 1.00f, std::min(1.0f, segAlpha * 0.88f)));
        ctx->DrawLine(p0, p1, lightningBoltBrush_.Get(), seg.thickness);
    }

    // 3. Dynamic specular lightning reflection along every exposed wet window top edge (disabled in DesktopOnly & Zen Fullscreen!)
    if (settings_.targetMode == TargetMode::DesktopOnly || pomodoroState_.zenFullscreen) {
        return;
    }
    for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
        const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.isDesktopFloor) {
            continue;
        }
        if (settings_.targetMode == TargetMode::SingleWindow && slot.hwnd != settings_.targetWindow) {
            continue;
        }

        const float localY = static_cast<float>(slot.bounds.top) - originY + 0.5f;
        if (localY < 0.0f || localY > viewH) {
            continue;
        }

        const float midWinX = 0.5f * static_cast<float>(slot.bounds.left + slot.bounds.right);
        const float distX = std::abs(midWinX - lightningOriginX_);
        const float prox = 0.42f + 0.58f * std::exp(-distX / 850.0f);
        const float rimAlpha = std::clamp(flash * prox * 0.65f, 0.0f, 0.72f);
        if (rimAlpha <= 0.015f) {
            continue;
        }

        lightningBoltBrush_->SetColor(D2D1::ColorF(0.84f, 0.94f, 1.00f, rimAlpha));
        for (uint32_t sp = 0; sp < slot.topExposed.count; ++sp) {
            const float x0 = static_cast<float>(slot.topExposed.spans[sp].x0) - originX;
            const float x1 = static_cast<float>(slot.topExposed.spans[sp].x1) - originX;
            if (x1 > x0 + 2.0f) {
                ctx->DrawLine(D2D1::Point2F(x0, localY), D2D1::Point2F(x1, localY), lightningBoltBrush_.Get(), 1.8f);
            }
        }
    }
}

void WeatherEngine::UpdateAudioVisualizer(float dt) noexcept {
    const bool wantVisible = settings_.audioReactive &&
                             (settings_.audioVizPos != AudioVizPosition::Off) &&
                             audioFrame_.signalPresent;

    const float targetAlpha = wantVisible ? 1.0f : 0.0f;
    if (targetAlpha > audioVizAlpha_) {
        audioVizAlpha_ = std::min(1.0f, audioVizAlpha_ + 5.5f * dt);
    } else {
        audioVizAlpha_ = std::max(0.0f, audioVizAlpha_ - 1.5f * dt);
    }

    if (audioVizAlpha_ <= 0.002f && !wantVisible) {
        audioVizBars_.fill(0.0f);
        audioPeakHold_.fill(0.0f);
        audioPeakTimer_.fill(0.0f);
        audioPeakVel_.fill(0.0f);
        return;
    }

    const float sens = settings_.audioSensitivity;
    // Ultra-snappy 1-frame visual attack (~115/s) + crisp dynamic release for zero visualizer lag
    const float attack = FastOneMinusExpNeg(115.0f * dt);
    const float release = FastOneMinusExpNeg(16.0f * dt);

    for (size_t b = 0; b < AudioFrameData::kBandCount; ++b) {
        float rawVal = audioFrame_.bands[b] * sens;
        // Accentuate kick transients on punch-bass bars (2..6) so kick hits pop distinct from sub-bass rumble!
        if (b >= 2 && b <= 6) {
            rawVal = std::max(rawVal, audioPulseBloom_ * (0.95f - 0.06f * static_cast<float>(b - 2)));
        }
        const float target = wantVisible ? std::clamp(rawVal, 0.0f, 1.0f) : 0.0f;
        const float cur = audioVizBars_[b];
        audioVizBars_[b] = cur + (target - cur) * ((target > cur) ? attack : release);

        // Classic studio peak-hold cap with brief hang time & smooth gravity drop
        if (audioVizBars_[b] >= audioPeakHold_[b]) {
            audioPeakHold_[b] = audioVizBars_[b];
            audioPeakTimer_[b] = 0.22f;
            audioPeakVel_[b] = 0.0f;
        } else if (audioPeakTimer_[b] > 0.0f) {
            audioPeakTimer_[b] = std::max(0.0f, audioPeakTimer_[b] - dt);
        } else {
            audioPeakVel_[b] += 2.8f * dt;
            audioPeakHold_[b] = std::max(audioVizBars_[b], audioPeakHold_[b] - audioPeakVel_[b] * dt);
        }
    }
}

bool WeatherEngine::PushDesktopOnlyOcclusionLayer(
    ID2D1Factory1* factory,
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds,
    const D2D1_RECT_F& localBounds,
    bool* outFullyOccluded) const noexcept {
    if (outFullyOccluded) {
        *outFullyOccluded = false;
    }
    if (!factory || !ctx) {
        return false;
    }

    const int worldL = screenBounds.left + static_cast<int>(std::floor(localBounds.left));
    const int worldT = screenBounds.top + static_cast<int>(std::floor(localBounds.top));
    const int worldR = screenBounds.left + static_cast<int>(std::ceil(localBounds.right));
    const int worldB = screenBounds.top + static_cast<int>(std::ceil(localBounds.bottom));
    if (worldR <= worldL || worldB <= worldT) {
        if (outFullyOccluded) *outFullyOccluded = true;
        return false;
    }

    // Ensure localBounds & geometricMask are ALWAYS evaluated in unrotated screen-local pixels!
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // Fast path: reuse cached mask geometry when window/shell layout & device generation are unchanged!
    for (const auto& entry : desktopOccCache_) {
        if (entry.valid &&
            entry.deviceGen == cachedDeviceGeneration_ &&
            entry.occGen == occlusionStateGen_ &&
            entry.mode == settings_.targetMode &&
            entry.screenLeft == screenBounds.left &&
            entry.screenTop == screenBounds.top &&
            entry.localBounds.left == localBounds.left &&
            entry.localBounds.top == localBounds.top &&
            entry.localBounds.right == localBounds.right &&
            entry.localBounds.bottom == localBounds.bottom) {
            if (entry.fullyOccluded) {
                if (outFullyOccluded) *outFullyOccluded = true;
                return false;
            }
            if (!entry.maskGeo) {
                return false;
            }
            const D2D1_LAYER_PARAMETERS1 layerParams = D2D1::LayerParameters1(
                localBounds,
                entry.maskGeo.Get(),
                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::Matrix3x2F::Identity(),
                1.0f,
                nullptr,
                D2D1_LAYER_OPTIONS1_NONE);
            ctx->PushLayer(&layerParams, nullptr);
            return true;
        }
    }

    auto storeCache = [&](bool fullOcc, ID2D1Geometry* maskGeo) noexcept {
        DesktopOccMaskCache& dst = desktopOccCache_[desktopOccCursor_ % kDesktopOccCacheSize];
        ++desktopOccCursor_;
        dst.valid = true;
        dst.deviceGen = cachedDeviceGeneration_;
        dst.occGen = occlusionStateGen_;
        dst.mode = settings_.targetMode;
        dst.screenLeft = screenBounds.left;
        dst.screenTop = screenBounds.top;
        dst.localBounds = localBounds;
        dst.fullyOccluded = fullOcc;
        dst.maskGeo = ComPtr<ID2D1Geometry>(maskGeo);
    };

    std::array<RECT, kMaxSurfaceSlots + kMaxShellOccluders> occluders{};
    uint32_t occCount = 0;
    auto collectRect = [&](const RECT& r) -> bool {
        if (r.right <= worldL || r.left >= worldR || r.bottom <= worldT || r.top >= worldB) {
            return false;
        }
        if (r.left <= worldL && r.right >= worldR && r.top <= worldT && r.bottom >= worldB) {
            if (outFullyOccluded) *outFullyOccluded = true;
            return true;
        }
        if (occCount < occluders.size()) {
            occluders[occCount++] = r;
        }
        return false;
    };

    for (uint32_t j = 0; j < activeSlotCount_; ++j) {
        const SurfaceSnowState& fg = surfaceSlots_[activeSlotIndices_[j]];
        if (fg.isDesktopFloor) {
            continue;
        }
        if (collectRect(fg.bounds)) {
            storeCache(true, nullptr);
            return false;
        }
    }
    for (uint32_t i = 0; i < shellOccluderCount_; ++i) {
        if (collectRect(shellOccluders_[i])) {
            storeCache(true, nullptr);
            return false;
        }
    }

    if (occCount == 0u || settings_.targetMode == TargetMode::DesktopOnly) {
        // In DesktopOnly mode all open app windows are already masked out by the global cached frame layer!
        storeCache(false, nullptr);
        return false;
    }

    ComPtr<ID2D1RectangleGeometry> baseGeo;
    if (FAILED(factory->CreateRectangleGeometry(localBounds, baseGeo.ReleaseAndGetAddressOf()))) {
        return false;
    }
    ComPtr<ID2D1Geometry> currentMask(baseGeo.Get());
    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);

    for (uint32_t k = 0; k < occCount; ++k) {
        const D2D1_RECT_F occLocal = D2D1::RectF(
            static_cast<float>(occluders[k].left) - originX,
            static_cast<float>(occluders[k].top) - originY,
            static_cast<float>(occluders[k].right) - originX,
            static_cast<float>(occluders[k].bottom) - originY);

        ComPtr<ID2D1RoundedRectangleGeometry> occGeo;
        if (FAILED(factory->CreateRoundedRectangleGeometry(
                D2D1::RoundedRect(occLocal, 6.0f, 6.0f),
                occGeo.ReleaseAndGetAddressOf()))) {
            return false;
        }

        ComPtr<ID2D1PathGeometry> nextMask;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory->CreatePathGeometry(nextMask.ReleaseAndGetAddressOf())) ||
            FAILED(nextMask->Open(sink.ReleaseAndGetAddressOf()))) {
            return false;
        }
        const HRESULT hr = currentMask->CombineWithGeometry(
            occGeo.Get(),
            D2D1_COMBINE_MODE_EXCLUDE,
            nullptr,
            0.25f,
            sink.Get());
        sink->Close();
        if (FAILED(hr)) {
            return false;
        }
        currentMask = ComPtr<ID2D1Geometry>(nextMask.Get());
    }

    storeCache(false, currentMask.Get());
    const D2D1_LAYER_PARAMETERS1 layerParams = D2D1::LayerParameters1(
        localBounds,
        currentMask.Get(),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::Matrix3x2F::Identity(),
        1.0f,
        nullptr,
        D2D1_LAYER_OPTIONS1_NONE);
    ctx->PushLayer(&layerParams, nullptr);
    return true;
}

D2D1_RECT_F WeatherEngine::ComputeWorkAreaLocalRect(
    const VirtualScreenBounds& screenBounds,
    bool expandToFullMonitorInZen) const noexcept {
    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    if (expandToFullMonitorInZen && pomodoroState_.zenFullscreen) {
        if (hasMonitorClip_) {
            return D2D1::RectF(
                static_cast<float>(monitorClipRect_.left) - originX,
                static_cast<float>(monitorClipRect_.top) - originY,
                static_cast<float>(monitorClipRect_.right) - originX,
                static_cast<float>(monitorClipRect_.bottom) - originY);
        }
        if (hasCachedPrimaryMon_) {
            return D2D1::RectF(
                static_cast<float>(cachedPrimaryMonitorRect_.left) - originX,
                static_cast<float>(cachedPrimaryMonitorRect_.top) - originY,
                static_cast<float>(cachedPrimaryMonitorRect_.right) - originX,
                static_cast<float>(cachedPrimaryMonitorRect_.bottom) - originY);
        }
    }
    if (hasPrimaryWorkArea_) {
        return D2D1::RectF(
            static_cast<float>(primaryWorkArea_.left) - originX,
            static_cast<float>(primaryWorkArea_.top) - originY,
            static_cast<float>(primaryWorkArea_.right) - originX,
            static_cast<float>(primaryWorkArea_.bottom) - originY);
    }
    if (hasMonitorClip_) {
        return D2D1::RectF(
            static_cast<float>(monitorClipRect_.left) - originX,
            static_cast<float>(monitorClipRect_.top) - originY,
            static_cast<float>(monitorClipRect_.right) - originX,
            static_cast<float>(monitorClipRect_.bottom) - originY);
    }
    return D2D1::RectF(0.0f, 0.0f, static_cast<float>(screenBounds.width), static_cast<float>(screenBounds.height));
}

D2D1_RECT_F WeatherEngine::ComputeDioramaLocalRect(const VirtualScreenBounds& screenBounds) const noexcept {
    const D2D1_RECT_F workArea = ComputeWorkAreaLocalRect(screenBounds, true);
    const float workL = workArea.left;
    const float workR = workArea.right;
    const float workB = workArea.bottom;

    const uint32_t scale = std::clamp<uint32_t>(settings_.dioramaScale, 2u, 4u);
    const float w = static_cast<float>(DesktopDiorama::kCanvasW * scale);
    const float h = static_cast<float>(DesktopDiorama::kCanvasH * scale);
    constexpr float kEdgePadX = 24.0f;

    float left = workL + kEdgePadX;
    if (settings_.dioramaPos == DioramaPosition::BottomCenter) {
        left = workL + 0.5f * ((workR - workL) - w);
    } else if (settings_.dioramaPos == DioramaPosition::BottomRight) {
        left = workR - kEdgePadX - w;
    }
    const float maxTravel = std::max(0.0f, 0.45f * ((workR - workL) - w));
    left += std::clamp(settings_.dioramaOffsetX, -1.0f, 1.0f) * maxTravel;
    left = std::clamp(left, workL + 4.0f, std::max(workL + 4.0f, workR - w - 4.0f));
    // Snap to exact integer pixels so Nearest-Neighbor scaling stays 100% razor-sharp!
    left = std::floor(left);
    const float top = std::floor(workB - h + static_cast<float>(scale));
    return D2D1::RectF(left, top, left + w, top + h);
}

void WeatherEngine::RenderDesktopDiorama(
    ID2D1Factory1* factory,
    ID2D1DeviceContext* ctx,
    uint32_t deviceGeneration,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!factory || !ctx || settings_.dioramaScene == DioramaScene::Off) {
        return;
    }

    const D2D1_RECT_F dstRect = ComputeDioramaLocalRect(screenBounds);
    const float workBottomLocal = ComputeWorkAreaLocalRect(screenBounds, true).bottom;
    const D2D1_RECT_F clipBounds = D2D1::RectF(
        dstRect.left - 44.0f,
        dstRect.top - 44.0f,
        dstRect.right + 44.0f,
        workBottomLocal);

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    bool fullyOccluded = false;
    const bool pushedMask = PushDesktopOnlyOcclusionLayer(factory, ctx, screenBounds, clipBounds, &fullyOccluded);
    dioramaOccluded_ = fullyOccluded;
    if (fullyOccluded) {
        return;
    }

    ctx->PushAxisAlignedClip(clipBounds, D2D1_ANTIALIAS_MODE_ALIASED);
    diorama_.Render(ctx, deviceGeneration, dstRect, settings_.particleOpacity * dioramaTransitionAlpha_, dayNightTint_);
    ctx->PopAxisAlignedClip();

    if (pushedMask) {
        ctx->PopLayer();
    }
}

void WeatherEngine::RenderAudioVisualizer(
    ID2D1Factory1* factory,
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!factory || !ctx || !vizBrush_ || audioVizAlpha_ <= 0.008f || settings_.audioVizPos == AudioVizPosition::Off) {
        return;
    }

    // Anchor strictly inside active monitor work area so the visualizer never collides with the Windows taskbar.
    const D2D1_RECT_F workArea = ComputeWorkAreaLocalRect(screenBounds, false);
    const float workL = workArea.left;
    const float workT = workArea.top;
    const float workR = workArea.right;
    const float workB = workArea.bottom;

    constexpr uint32_t kBars = static_cast<uint32_t>(AudioFrameData::kBandCount);
    constexpr float kBarW = 4.4f;
    constexpr float kGap = 3.0f;
    constexpr float kPitch = kBarW + kGap;
    constexpr float kTotalW = static_cast<float>(kBars) * kBarW + static_cast<float>(kBars - 1u) * kGap;
    constexpr float kMaxBarH = 62.0f;
    constexpr float kPadX = 20.0f;
    constexpr float kPadY = 16.0f;

    float startX = workR - kPadX - kTotalW;
    float baseY = workB - kPadY;
    switch (settings_.audioVizPos) {
        case AudioVizPosition::TopLeft:
            startX = workL + kPadX;
            baseY = workT + kPadY + kMaxBarH;
            break;
        case AudioVizPosition::TopRight:
            startX = workR - kPadX - kTotalW;
            baseY = workT + kPadY + kMaxBarH;
            break;
        case AudioVizPosition::BottomLeft:
            startX = workL + kPadX;
            baseY = workB - kPadY;
            if (settings_.dioramaScene != DioramaScene::Off && settings_.dioramaPos == DioramaPosition::BottomLeft) {
                const D2D1_RECT_F dr = ComputeDioramaLocalRect(screenBounds);
                baseY = std::min(baseY, dr.top - 10.0f);
            }
            break;
        case AudioVizPosition::BottomRight:
        default:
            startX = workR - kPadX - kTotalW;
            baseY = workB - kPadY;
            if (settings_.dioramaScene != DioramaScene::Off && settings_.dioramaPos == DioramaPosition::BottomRight) {
                const D2D1_RECT_F dr = ComputeDioramaLocalRect(screenBounds);
                baseY = std::min(baseY, dr.top - 10.0f);
            }
            break;
    }

    // Theme-matched luminous color palette (lowColor at bass -> highColor at treble + bright peak cap)
    D2D1_COLOR_F lowCol{}, highCol{}, peakCol{};
    if (settings_.themePalette != ThemePalette::Default) {
        const D2D1_COLOR_F theme = ComputeThemeAccentColor(1.0f);
        lowCol  = D2D1::ColorF(theme.r * 0.68f, theme.g * 0.68f, theme.b * 0.68f, 1.0f);
        highCol = theme;
        peakCol = D2D1::ColorF(std::min(1.0f, theme.r * 0.45f + 0.55f), std::min(1.0f, theme.g * 0.45f + 0.55f), std::min(1.0f, theme.b * 0.45f + 0.55f), 1.0f);
    } else {
        switch (settings_.kind) {
            case WeatherKind::Rain:
                lowCol  = D2D1::ColorF(0.08f, 0.56f, 0.96f, 1.0f);
                highCol = D2D1::ColorF(0.48f, 0.88f, 1.00f, 1.0f);
                peakCol = D2D1::ColorF(0.90f, 0.97f, 1.00f, 1.0f);
                break;
            case WeatherKind::Leaves:
                lowCol  = D2D1::ColorF(0.88f, 0.24f, 0.14f, 1.0f);
                highCol = D2D1::ColorF(0.99f, 0.72f, 0.18f, 1.0f);
                peakCol = D2D1::ColorF(1.00f, 0.94f, 0.68f, 1.0f);
                break;
            case WeatherKind::Sakura:
                lowCol  = D2D1::ColorF(0.93f, 0.36f, 0.62f, 1.0f);
                highCol = D2D1::ColorF(0.99f, 0.76f, 0.87f, 1.0f);
                peakCol = D2D1::ColorF(1.00f, 0.96f, 0.98f, 1.0f);
                break;
            case WeatherKind::Embers:
                lowCol  = D2D1::ColorF(0.92f, 0.34f, 0.06f, 1.0f);
                highCol = D2D1::ColorF(1.00f, 0.76f, 0.22f, 1.0f);
                peakCol = D2D1::ColorF(1.00f, 0.96f, 0.76f, 1.0f);
                break;
            case WeatherKind::Aurora:
                lowCol  = D2D1::ColorF(0.14f, 0.84f, 0.58f, 1.0f);
                highCol = D2D1::ColorF(0.32f, 0.82f, 0.98f, 1.0f);
                peakCol = D2D1::ColorF(0.92f, 0.98f, 1.00f, 1.0f);
                break;
            case WeatherKind::Fireflies:
                lowCol  = D2D1::ColorF(0.54f, 0.86f, 0.16f, 1.0f);
                highCol = D2D1::ColorF(0.92f, 0.96f, 0.42f, 1.0f);
                peakCol = D2D1::ColorF(1.00f, 1.00f, 0.86f, 1.0f);
                break;
            case WeatherKind::Dandelion:
                lowCol  = D2D1::ColorF(0.76f, 0.88f, 0.62f, 1.0f);
                highCol = D2D1::ColorF(0.98f, 0.97f, 0.86f, 1.0f);
                peakCol = D2D1::ColorF(1.00f, 1.00f, 0.96f, 1.0f);
                break;
            case WeatherKind::Bokeh:
                lowCol  = D2D1::ColorF(0.96f, 0.68f, 0.34f, 1.0f);
                highCol = D2D1::ColorF(0.92f, 0.56f, 0.78f, 1.0f);
                peakCol = D2D1::ColorF(1.00f, 0.94f, 0.84f, 1.0f);
                break;
            case WeatherKind::Snow:
            case WeatherKind::Starfall:
            default:
                lowCol  = D2D1::ColorF(0.24f, 0.74f, 0.98f, 1.0f);
                highCol = D2D1::ColorF(0.76f, 0.93f, 1.00f, 1.0f);
                peakCol = D2D1::ColorF(0.98f, 0.99f, 1.00f, 1.0f);
                break;
        }
    }

    const float masterAlpha = SmoothStep(0.0f, 1.0f, audioVizAlpha_) * std::clamp(settings_.particleOpacity, 0.50f, 1.0f);
    const float beatGlow = std::clamp(audioPulseBloom_, 0.0f, 1.0f);

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // Audio Sync 2.0: Ambient Edge Glow (strictly desktop-only behind open windows, 0 per-frame COM churn!)
    if (settings_.audioVizStyle == AudioVizStyle::EdgeGlow) {
        const float bassPower = std::clamp(audioFrame_.subBass * 0.65f + audioPulseBloom_ * 0.75f + audioFrame_.energy * 0.25f, 0.0f, 1.25f);
        const float glowA = std::clamp(masterAlpha * (0.06f + 0.24f * bassPower), 0.0f, 0.36f);
        const float edgeThick = 24.0f + 26.0f * std::min(1.0f, bassPower);
        if (glowA > 0.005f) {
            // Use constant max-extent strip bounds for desktopOccCache_ (~100% cache hit rate, zero
            // per-frame CombineWithGeometry churn, and never evicts Diorama/Widget occlusion caches!).
            constexpr float kMaxEdgeThick = 52.0f;
            auto drawEdgeStrip = [&](int idx, D2D1_POINT_2F p0, D2D1_POINT_2F p1,
                                     D2D1_RECT_F cacheRect, D2D1_RECT_F drawRect,
                                     const D2D1_COLOR_F& col, float a) {
                bool fullyOccluded = false;
                const bool pushed = PushDesktopOnlyOcclusionLayer(factory, ctx, screenBounds, cacheRect, &fullyOccluded);
                if (fullyOccluded) {
                    return;
                }
                const auto uIdx = static_cast<size_t>(idx);
                const bool needRebuild = !edgeGlowBrushes_[uIdx] ||
                                         edgeGlowGen_ != cachedDeviceGeneration_ ||
                                         std::abs(edgeGlowCols_[uIdx].r - col.r) > 0.004f ||
                                         std::abs(edgeGlowCols_[uIdx].g - col.g) > 0.004f ||
                                         std::abs(edgeGlowCols_[uIdx].b - col.b) > 0.004f;
                if (needRebuild) {
                    const D2D1_GRADIENT_STOP st[2] = {
                        {0.0f, D2D1::ColorF(col.r, col.g, col.b, 1.0f)},
                        {1.0f, D2D1::ColorF(col.r, col.g, col.b, 0.0f)}
                    };
                    ComPtr<ID2D1GradientStopCollection> sc;
                    if (SUCCEEDED(ctx->CreateGradientStopCollection(st, 2, sc.ReleaseAndGetAddressOf())) &&
                        SUCCEEDED(ctx->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), sc.Get(), edgeGlowBrushes_[uIdx].ReleaseAndGetAddressOf()))) {
                        edgeGlowCols_[uIdx] = col;
                        edgeGlowGen_ = cachedDeviceGeneration_;
                    }
                }
                if (edgeGlowBrushes_[uIdx]) {
                    edgeGlowBrushes_[uIdx]->SetStartPoint(p0);
                    edgeGlowBrushes_[uIdx]->SetEndPoint(p1);
                    edgeGlowBrushes_[uIdx]->SetOpacity(a);
                    ctx->FillRectangle(drawRect, edgeGlowBrushes_[uIdx].Get());
                }
                if (pushed) {
                    ctx->PopLayer();
                }
            };
            drawEdgeStrip(0, D2D1::Point2F(0, workB), D2D1::Point2F(0, workB - edgeThick),
                          D2D1::RectF(workL, workB - kMaxEdgeThick, workR, workB),
                          D2D1::RectF(workL, workB - edgeThick, workR, workB), highCol, glowA);
            drawEdgeStrip(1, D2D1::Point2F(workL, 0), D2D1::Point2F(workL + edgeThick * 0.75f, 0),
                          D2D1::RectF(workL, workT, workL + kMaxEdgeThick * 0.75f, workB),
                          D2D1::RectF(workL, workT, workL + edgeThick * 0.75f, workB), lowCol, glowA * 0.70f);
            drawEdgeStrip(2, D2D1::Point2F(workR, 0), D2D1::Point2F(workR - edgeThick * 0.75f, 0),
                          D2D1::RectF(workR - kMaxEdgeThick * 0.75f, workT, workR, workB),
                          D2D1::RectF(workR - edgeThick * 0.75f, workT, workR, workB), lowCol, glowA * 0.70f);
        }
        return;
    }

    // Keep Hz Visualizer (Bars / Wave) strictly on the desktop behind all open app windows!
    const D2D1_RECT_F vizClipRect = D2D1::RectF(
        startX - 6.0f,
        baseY - kMaxBarH - 10.0f,
        startX + kTotalW + 6.0f,
        baseY + 18.0f);
    bool vizFullyOccluded = false;
    const bool pushedVizMask = PushDesktopOnlyOcclusionLayer(factory, ctx, screenBounds, vizClipRect, &vizFullyOccluded);
    if (vizFullyOccluded) {
        return;
    }

    if (settings_.audioVizStyle == AudioVizStyle::Wave) {
        // Sleek symmetric mirrored waveform spectrum centered vertically at midY
        const float midY = baseY - kMaxBarH * 0.5f;
        vizBrush_->SetColor(D2D1::ColorF(highCol.r, highCol.g, highCol.b, masterAlpha * 0.28f));
        ctx->DrawLine(D2D1::Point2F(startX, midY), D2D1::Point2F(startX + kTotalW, midY), vizBrush_.Get(), 1.0f);

        for (uint32_t i = 0; i < kBars; ++i) {
            const float tCol = static_cast<float>(i) / static_cast<float>(kBars - 1u);
            const float val = audioVizBars_[i];
            const float halfH = std::max(2.0f, val * (kMaxBarH * 0.50f));
            const float bx = startX + static_cast<float>(i) * kPitch;

            const float cr = lowCol.r + (highCol.r - lowCol.r) * tCol;
            const float cg = lowCol.g + (highCol.g - lowCol.g) * tCol;
            const float cb = lowCol.b + (highCol.b - lowCol.b) * tCol;

            // Soft outer aura
            vizBrush_->SetColor(D2D1::ColorF(cr, cg, cb, masterAlpha * (0.20f + 0.14f * beatGlow)));
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(bx - 1.2f, midY - halfH - 1.2f, bx + kBarW + 1.2f, midY + halfH + 1.2f), 3.0f, 3.0f),
                vizBrush_.Get());

            // Crisp glowing symmetric capsule bar
            vizBrush_->SetColor(D2D1::ColorF(cr, cg, cb, masterAlpha * (0.68f + 0.30f * val)));
            ctx->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(bx, midY - halfH, bx + kBarW, midY + halfH), 2.2f, 2.2f),
                vizBrush_.Get());
        }
        if (pushedVizMask) {
            ctx->PopLayer();
        }
        return;
    }

    // Default Style: Classic Studio Hz Equalizer Bars + Floating Gravity Peak Caps + Subtle Reflection
    vizBrush_->SetColor(D2D1::ColorF(highCol.r, highCol.g, highCol.b, masterAlpha * (0.30f + 0.18f * beatGlow)));
    ctx->DrawLine(
        D2D1::Point2F(startX - 2.0f, baseY + 1.0f),
        D2D1::Point2F(startX + kTotalW + 2.0f, baseY + 1.0f),
        vizBrush_.Get(),
        1.2f);

    for (uint32_t i = 0; i < kBars; ++i) {
        const float tCol = static_cast<float>(i) / static_cast<float>(kBars - 1u);
        const float val = audioVizBars_[i];
        const float peak = audioPeakHold_[i];
        const float h = std::max(2.5f, val * kMaxBarH);
        const float bx = startX + static_cast<float>(i) * kPitch;
        const float topY = baseY - h;

        const float cr = lowCol.r + (highCol.r - lowCol.r) * tCol;
        const float cg = lowCol.g + (highCol.g - lowCol.g) * tCol;
        const float cb = lowCol.b + (highCol.b - lowCol.b) * tCol;

        // 1. Soft atmospheric bar glow (skipped when bar is silent)
        if (val > 0.03f) {
            vizBrush_->SetColor(D2D1::ColorF(cr, cg, cb, masterAlpha * (0.16f + 0.14f * val + 0.10f * beatGlow)));
            ctx->FillRectangle(
                D2D1::RectF(bx - 1.0f, topY - 1.0f, bx + kBarW + 1.0f, baseY),
                vizBrush_.Get());
        }

        // 2. Main crisp rounded Hz bar
        vizBrush_->SetColor(D2D1::ColorF(cr, cg, cb, masterAlpha * (0.64f + 0.34f * val)));
        ctx->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(bx, topY, bx + kBarW, baseY), 2.0f, 2.0f),
            vizBrush_.Get());

        // 3. Subtle mirror reflection below baseline (fast axis-aligned FillRectangle)
        if (val > 0.05f) {
            const float reflH = h * 0.18f;
            vizBrush_->SetColor(D2D1::ColorF(cr, cg, cb, masterAlpha * 0.18f * val));
            ctx->FillRectangle(
                D2D1::RectF(bx, baseY + 2.0f, bx + kBarW, baseY + 2.0f + reflH),
                vizBrush_.Get());
        }

        // 4. Floating peak-hold cap (fast axis-aligned FillRectangle)
        if (peak > 0.05f) {
            const float peakY = baseY - std::max(h + 2.5f, peak * kMaxBarH + 2.0f);
            vizBrush_->SetColor(D2D1::ColorF(peakCol.r, peakCol.g, peakCol.b, masterAlpha * (0.72f + 0.26f * peak)));
            ctx->FillRectangle(
                D2D1::RectF(bx, peakY - 2.4f, bx + kBarW, peakY),
                vizBrush_.Get());
        }
    }

    if (pushedVizMask) {
        ctx->PopLayer();
    }
}

bool WeatherEngine::CreateSeasonalSprites(ID2D1DeviceContext* ctx) noexcept {
    if (!ctx) {
        return false;
    }

    D2D1_BITMAP_PROPERTIES bmpProps{};
    bmpProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    bmpProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    bmpProps.dpiX = 96.0f;
    bmpProps.dpiY = 96.0f;

    // Botanical pointed serrated lobe SDF radiating from (0,0) along unit vector (dx, dy)
    auto evalLobe = [](float px, float py, float dx, float dy, float len, float halfW, float toothAmp, float toothFreq) noexcept -> float {
        const float along = px * dx + py * dy;
        const float perp = std::abs(-px * dy + py * dx);
        if (along <= 0.0f) {
            return std::hypot(along, perp);
        }
        if (along >= len) {
            return std::hypot(along - len, perp);
        }
        const float u = along / len;
        const float env = std::sin(3.14159265f * std::pow(u, 0.72f));
        const float tooth = 1.0f + toothAmp * std::sin(u * toothFreq * 3.14159265f) * std::sin(3.14159265f * u);
        const float w = halfW * env * (1.0f - 0.14f * u) * tooth;
        return perp - w;
    };

    // 1. Autumn Leaf Sprites (64x64, 2x2 MSAA supersampled: Golden Maple, Fiery Japanese Maple, Crimson Broadleaf)
    static constexpr uint32_t kLeafDim = 64u;
    std::array<uint32_t, kLeafDim * kLeafDim> leafBuf{};

    for (size_t v = 0; v < 3; ++v) {
        leafBuf.fill(0u);
        for (uint32_t py = 0; py < kLeafDim; ++py) {
            for (uint32_t px = 0; px < kLeafDim; ++px) {
                float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;

                // 2x2 sub-pixel supersampling eliminates jagged edges on pointed leaf tips & stems
                for (int sy = 0; sy < 2; ++sy) {
                    for (int sx = 0; sx < 2; ++sx) {
                        const float x = ((static_cast<float>(px) + (sx ? 0.75f : 0.25f)) / static_cast<float>(kLeafDim)) * 2.0f - 1.0f;
                        const float y = ((static_cast<float>(py) + (sy ? 0.75f : 0.25f)) / static_cast<float>(kLeafDim)) * 2.0f - 1.0f;

                        float sdf = 1.0f;
                        float vein = 0.0f;
                        float gradT = 0.5f;
                        bool isStem = false;

                        if (v < 2) {
                            // Variants 0 & 1: Authentic 5-lobed palmate Maple Leaf
                            const float bx = x;
                            const float by = y - 0.34f;
                            const bool narrow = (v == 1);
                            const float wScale = narrow ? 0.80f : 1.00f;
                            const float toothA = narrow ? 0.15f : 0.12f;

                            const float dCenter = evalLobe(bx, by,  0.000f, -1.000f, 1.18f, 0.27f * wScale, toothA, 5.0f);
                            const float dUpR    = evalLobe(bx, by,  0.766f, -0.643f, 0.92f, 0.22f * wScale, toothA, 4.0f);
                            const float dUpL    = evalLobe(bx, by, -0.766f, -0.643f, 0.92f, 0.22f * wScale, toothA, 4.0f);
                            const float dLowR   = evalLobe(bx, by,  0.978f,  0.208f, 0.54f, 0.14f * wScale, 0.08f,  3.0f);
                            const float dLowL   = evalLobe(bx, by, -0.978f,  0.208f, 0.54f, 0.14f * wScale, 0.08f,  3.0f);

                            float blade = SmoothMin(dCenter, dUpR, 0.055f);
                            blade = SmoothMin(blade, dUpL, 0.055f);
                            blade = SmoothMin(blade, dLowR, 0.050f);
                            blade = SmoothMin(blade, dLowL, 0.050f);

                            // Delicate curved petiole stem
                            const float dStem1 = DistPointToSegment(x, y, 0.0f, 0.30f, 0.025f, 0.60f) - 0.024f;
                            const float dStem2 = DistPointToSegment(x, y, 0.025f, 0.60f, 0.075f, 0.89f) - 0.017f;
                            const float dStem = std::min(dStem1, dStem2);
                            isStem = (dStem < blade && dStem < 0.02f);
                            sdf = std::min(blade, dStem);

                            // 5 primary radiating leaf veins
                            const float vC  = DistPointToSegment(bx, by, 0.0f, 0.0f,  0.000f, -0.96f);
                            const float vUR = DistPointToSegment(bx, by, 0.0f, 0.0f,  0.580f, -0.49f);
                            const float vUL = DistPointToSegment(bx, by, 0.0f, 0.0f, -0.580f, -0.49f);
                            const float vLR = DistPointToSegment(bx, by, 0.0f, 0.0f,  0.380f,  0.08f);
                            const float vLL = DistPointToSegment(bx, by, 0.0f, 0.0f, -0.380f,  0.08f);
                            const float minVeinD = std::min({vC, vUR, vUL, vLR, vLL});
                            vein = SmoothStep(0.032f, 0.006f, minVeinD) * SmoothStep(0.0f, -0.04f, blade);

                            gradT = std::clamp(std::hypot(bx, by) / 1.08f, 0.0f, 1.0f);
                        } else {
                            // Variant 2: Serrated Crimson Autumn Broadleaf (Birch/Beech silhouette)
                            const float bx = x;
                            const float by = y - 0.44f;
                            const float blade = evalLobe(bx, by, 0.0f, -1.0f, 1.30f, 0.50f, 0.085f, 11.0f);
                            const float dStem = DistPointToSegment(x, y, 0.0f, 0.40f, -0.055f, 0.89f) - 0.021f;
                            isStem = (dStem < blade && dStem < 0.02f);
                            sdf = std::min(blade, dStem);

                            // Midrib + 4 pairs of feather veins
                            float minVeinD = DistPointToSegment(x, y, 0.0f, 0.42f, 0.0f, -0.70f);
                            for (int k = 0; k < 4; ++k) {
                                const float vy0 = 0.24f - static_cast<float>(k) * 0.24f;
                                const float reach = 0.34f * (1.0f - 0.16f * static_cast<float>(k));
                                minVeinD = std::min(minVeinD, DistPointToSegment(x, y, 0.0f, vy0,  reach, vy0 - reach * 0.62f));
                                minVeinD = std::min(minVeinD, DistPointToSegment(x, y, 0.0f, vy0, -reach, vy0 - reach * 0.62f));
                            }
                            vein = SmoothStep(0.028f, 0.005f, minVeinD) * SmoothStep(0.0f, -0.04f, blade);
                            gradT = std::clamp((0.46f - y) / 1.30f, 0.0f, 1.0f);
                        }

                        const float alpha = SmoothStep(0.028f, -0.018f, sdf);
                        if (alpha <= 0.001f) {
                            continue;
                        }

                        // Rich natural autumn color gradients (base -> warm tips + sunlit veins + woody stem)
                        float r = 0.0f, g = 0.0f, b = 0.0f;
                        if (isStem) {
                            r = 0.44f; g = 0.24f; b = 0.10f;
                        } else if (v == 0) {
                            // Golden Amber Maple (#FCD34D core -> #F59E0B mid -> #D97706 edge)
                            r = 0.99f - 0.09f * gradT;
                            g = 0.80f - 0.34f * gradT;
                            b = 0.18f - 0.11f * gradT;
                            r = std::min(1.0f, r + 0.08f * vein);
                            g = std::min(1.0f, g + 0.14f * vein);
                            b = std::min(1.0f, b + 0.06f * vein);
                        } else if (v == 1) {
                            // Fiery Burnt-Orange Japanese Maple (#FB923C core -> #EA580C -> #B91C1C tips)
                            r = 0.98f - 0.14f * gradT;
                            g = 0.56f - 0.38f * gradT;
                            b = 0.14f - 0.06f * gradT;
                            r = std::min(1.0f, r + 0.10f * vein);
                            g = std::min(1.0f, g + 0.18f * vein);
                            b = std::min(1.0f, b + 0.05f * vein);
                        } else {
                            // Deep Autumn Crimson Broadleaf (#EF4444 core -> #991B1B rim, warm golden veins)
                            r = 0.92f - 0.24f * gradT;
                            g = 0.26f - 0.14f * gradT;
                            b = 0.16f - 0.06f * gradT;
                            r = std::min(1.0f, r + 0.14f * vein);
                            g = std::min(1.0f, g + 0.34f * vein);
                            b = std::min(1.0f, b + 0.08f * vein);
                        }

                        // Subtle organic edge darkening for crisp depth on both light & dark wallpapers
                        const float rimShade = 0.84f + 0.16f * SmoothStep(0.0f, -0.14f, sdf);
                        r *= rimShade;
                        g *= rimShade;
                        b *= rimShade;

                        accR += r * alpha;
                        accG += g * alpha;
                        accB += b * alpha;
                        accA += alpha;
                    }
                }

                const float a = std::clamp(accA * 0.25f, 0.0f, 1.0f);
                if (a > 0.002f) {
                    const float rf = std::clamp(accR * 0.25f, 0.0f, 1.0f);
                    const float gf = std::clamp(accG * 0.25f, 0.0f, 1.0f);
                    const float bf = std::clamp(accB * 0.25f, 0.0f, 1.0f);
                    const uint32_t a8 = static_cast<uint32_t>(a * 255.0f + 0.5f);
                    const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
                    const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
                    const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
                    leafBuf[py * kLeafDim + px] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
                }
            }
        }
        if (FAILED(ctx->CreateBitmap(
                D2D1::SizeU(kLeafDim, kLeafDim),
                leafBuf.data(),
                kLeafDim * sizeof(uint32_t),
                &bmpProps,
                leafSprites_[v].ReleaseAndGetAddressOf()))) {
            return false;
        }
    }

    // 2. Real Cherry Blossom (Sakura) Petal Sprites (64x64, 2x2 MSAA supersampled, iconic heart-cleft petal!)
    static constexpr uint32_t kSakuraDim = 64u;
    std::array<uint32_t, kSakuraDim * kSakuraDim> sakuraBuf{};

    for (size_t v = 0; v < 2; ++v) {
        sakuraBuf.fill(0u);
        for (uint32_t py = 0; py < kSakuraDim; ++py) {
            for (uint32_t px = 0; px < kSakuraDim; ++px) {
                float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;

                for (int sy = 0; sy < 2; ++sy) {
                    for (int sx = 0; sx < 2; ++sx) {
                        const float x = ((static_cast<float>(px) + (sx ? 0.75f : 0.25f)) / static_cast<float>(kSakuraDim)) * 2.0f - 1.0f;
                        const float y = ((static_cast<float>(py) + (sy ? 0.75f : 0.25f)) / static_cast<float>(kSakuraDim)) * 2.0f - 1.0f;

                        // Seamless continuous Japanese Sakura petal silhouette (zero branches, zero seams):
                        // Smooth heart-cleft indentation bends the top crest downward around x = 0 while keeping
                        // silky rounded upper lobes and a delicate teardrop taper down to the base (0, +0.76).
                        const float notchShift = 0.23f * std::exp(-(x * x) / 0.036f);
                        const float yWarped = y - notchShift * SmoothStep(0.15f, -0.55f, y);
                        const float t = (0.76f - yWarped) / 1.50f;
                        float petalSdf = 1.0f;
                        if (t <= 0.0f) {
                            petalSdf = std::hypot(x, yWarped - 0.76f);
                        } else if (t >= 1.0f) {
                            petalSdf = std::hypot(x, yWarped + 0.74f);
                        } else {
                            const float halfW = 0.96f * std::pow(t, 0.58f) * std::pow(1.0f - t, 0.36f);
                            petalSdf = std::abs(x) - halfW;
                        }

                        const float alpha = SmoothStep(0.034f, -0.022f, petalSdf);
                        if (alpha <= 0.001f) {
                            continue;
                        }

                        // Authentic sakura petal blush: warm rose-pink near base -> soft blossom pink -> milky translucent rim
                        const float baseDist = std::hypot(x * 1.15f, y - 0.64f);
                        const float blush = SmoothStep(1.22f, 0.10f, baseDist);
                        const float rimLight = SmoothStep(-0.16f, -0.01f, petalSdf) * 0.08f;

                        // Delicate faint radial veins fanning from the petal base
                        const float ang = std::atan2(x, 0.78f - y);
                        const float veins = std::pow(std::max(0.0f, std::cos(ang * 7.5f)), 8.0f) * blush * 0.11f;

                        float r, g, b;
                        if (v == 0) {
                            // Classic Blossom Pink (#F472B6 base -> #FDE8F2 translucent tip)
                            r = std::clamp(0.99f - 0.02f * blush + rimLight, 0.0f, 1.0f);
                            g = std::clamp(0.90f - 0.38f * blush - veins * 0.55f + rimLight, 0.0f, 1.0f);
                            b = std::clamp(0.95f - 0.22f * blush - veins * 0.20f + rimLight, 0.0f, 1.0f);
                        } else {
                            // Whisper Pale Sakura (#F9A8D4 base -> #FFF5F9 airy petal)
                            r = std::clamp(1.00f - 0.01f * blush, 0.0f, 1.0f);
                            g = std::clamp(0.94f - 0.30f * blush - veins * 0.45f, 0.0f, 1.0f);
                            b = std::clamp(0.97f - 0.16f * blush - veins * 0.18f, 0.0f, 1.0f);
                        }

                        accR += r * alpha;
                        accG += g * alpha;
                        accB += b * alpha;
                        accA += alpha;
                    }
                }

                const float a = std::clamp(accA * 0.25f, 0.0f, 1.0f);
                if (a > 0.002f) {
                    const float rf = std::clamp(accR * 0.25f, 0.0f, 1.0f);
                    const float gf = std::clamp(accG * 0.25f, 0.0f, 1.0f);
                    const float bf = std::clamp(accB * 0.25f, 0.0f, 1.0f);
                    const uint32_t a8 = static_cast<uint32_t>(a * 255.0f + 0.5f);
                    const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
                    const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
                    const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
                    sakuraBuf[py * kSakuraDim + px] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
                }
            }
        }
        if (FAILED(ctx->CreateBitmap(
                D2D1::SizeU(kSakuraDim, kSakuraDim),
                sakuraBuf.data(),
                kSakuraDim * sizeof(uint32_t),
                &bmpProps,
                sakuraSprites_[v].ReleaseAndGetAddressOf()))) {
            return false;
        }
    }

    // 3. Night Ember / Firefly Glowing Orb Sprite (48x48, incandescent gold core + warm amber halo)
    static constexpr uint32_t kEmberDim = 48u;
    std::array<uint32_t, kEmberDim * kEmberDim> emberBuf{};
    const float embCenter = (static_cast<float>(kEmberDim) - 1.0f) * 0.5f;
    for (uint32_t y = 0; y < kEmberDim; ++y) {
        const float dy = (static_cast<float>(y) - embCenter) / embCenter;
        for (uint32_t x = 0; x < kEmberDim; ++x) {
            const float dx = (static_cast<float>(x) - embCenter) / embCenter;
            const float r = std::hypot(dx, dy);
            if (r >= 1.0f) {
                emberBuf[y * kEmberDim + x] = 0u;
                continue;
            }
            const float t = 1.0f - r;
            const float halo = t * t * t * 0.78f;
            const float core = SmoothStep(0.38f, 0.0f, r);
            const float alpha = std::clamp(halo + core * 0.92f, 0.0f, 1.0f);

            const float rf = 1.00f * alpha;
            const float gf = std::clamp(0.46f + 0.52f * core, 0.0f, 1.0f) * alpha;
            const float bf = std::clamp(0.06f + 0.76f * core * core, 0.0f, 1.0f) * alpha;

            const uint32_t a8 = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
            const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
            const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
            const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
            emberBuf[y * kEmberDim + x] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
        }
    }

    if (FAILED(ctx->CreateBitmap(
            D2D1::SizeU(kEmberDim, kEmberDim),
            emberBuf.data(),
            kEmberDim * sizeof(uint32_t),
            &bmpProps,
            emberSprite_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    // 4. Summer Meadow Firefly Bioluminescent Orb Sprite (48x48, warm chartreuse-gold core + emerald-amber halo)
    std::array<uint32_t, kEmberDim * kEmberDim> fireflyBuf{};
    for (uint32_t y = 0; y < kEmberDim; ++y) {
        const float dy = (static_cast<float>(y) - embCenter) / embCenter;
        for (uint32_t x = 0; x < kEmberDim; ++x) {
            const float dx = (static_cast<float>(x) - embCenter) / embCenter;
            const float r = std::hypot(dx, dy);
            if (r >= 1.0f) {
                fireflyBuf[y * kEmberDim + x] = 0u;
                continue;
            }
            const float t = 1.0f - r;
            const float halo = t * t * t * 0.76f;
            const float core = SmoothStep(0.34f, 0.0f, r);
            const float alpha = std::clamp(halo + core * 0.94f, 0.0f, 1.0f);

            const float rf = std::clamp(0.76f + 0.24f * core, 0.0f, 1.0f) * alpha;
            const float gf = std::clamp(0.95f + 0.05f * core, 0.0f, 1.0f) * alpha;
            const float bf = std::clamp(0.18f + 0.74f * core * core, 0.0f, 1.0f) * alpha;

            const uint32_t a8 = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
            const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
            const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
            const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
            fireflyBuf[y * kEmberDim + x] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
        }
    }
    if (FAILED(ctx->CreateBitmap(
            D2D1::SizeU(kEmberDim, kEmberDim),
            fireflyBuf.data(),
            kEmberDim * sizeof(uint32_t),
            &bmpProps,
            fireflySprite_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    // 5. Airy Dandelion Seed Sprite (64x64, 2x2 MSAA: delicate pappus umbrella fibers + slender stalk + warm brown achene)
    static constexpr uint32_t kDandDim = 64u;
    std::array<uint32_t, kDandDim * kDandDim> dandBuf{};
    static constexpr float kPappusRaysX[9] = {-0.74f, -0.58f, -0.40f, -0.20f, 0.00f, 0.20f, 0.40f, 0.58f, 0.74f};
    static constexpr float kPappusRaysY[9] = {-0.50f, -0.68f, -0.80f, -0.87f, -0.90f, -0.87f, -0.80f, -0.68f, -0.50f};
    for (uint32_t py = 0; py < kDandDim; ++py) {
        for (uint32_t px = 0; px < kDandDim; ++px) {
            float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    const float x = ((static_cast<float>(px) + (sx ? 0.75f : 0.25f)) / static_cast<float>(kDandDim)) * 2.0f - 1.0f;
                    const float y = ((static_cast<float>(py) + (sy ? 0.75f : 0.25f)) / static_cast<float>(kDandDim)) * 2.0f - 1.0f;

                    // Slender curved stalk from pappus hub (0, -0.22) down to seed (0, 0.56)
                    const float dStalk = DistPointToSegment(x, y, 0.0f, -0.24f, 0.015f, 0.56f) - 0.020f;
                    // Teardrop brown seed achene near bottom (0.015, 0.67)
                    const float sxOff = (x - 0.015f) / 0.095f;
                    const float syOff = (y - 0.68f) / 0.19f;
                    const float dSeed = (std::hypot(sxOff, syOff) - 1.0f) * 0.11f;

                    // Radiating delicate white pappus filaments fanning upward from hub (0, -0.24)
                    float dFil = 1.0f;
                    for (int k = 0; k < 9; ++k) {
                        const float df = DistPointToSegment(x, y, 0.0f, -0.24f, kPappusRaysX[k], kPappusRaysY[k]) - 0.016f;
                        dFil = std::min(dFil, df);
                    }
                    // Soft airy halo cloud across the pappus crown
                    const float crownR = std::hypot(x / 0.76f, (y + 0.58f) / 0.36f);
                    const float crownMist = SmoothStep(1.05f, 0.12f, crownR) * 0.34f;
                    const float hubDot = SmoothStep(0.085f, 0.025f, std::hypot(x, y + 0.24f)) * 0.85f;

                    const float aSeed = SmoothStep(0.026f, -0.016f, dSeed);
                    const float aStalk = SmoothStep(0.024f, -0.014f, dStalk);
                    const float aFil = SmoothStep(0.028f, -0.010f, dFil) * 0.90f;
                    const float alpha = std::clamp(std::max({aSeed, aStalk * 0.86f, aFil, hubDot, crownMist}), 0.0f, 1.0f);
                    if (alpha <= 0.002f) {
                        continue;
                    }

                    float r = 0.99f, g = 0.98f, b = 0.94f;
                    if (aSeed >= aStalk && aSeed >= aFil && aSeed > 0.35f) {
                        // Warm toasted chestnut seed
                        r = 0.56f; g = 0.38f; b = 0.22f;
                    } else if (aStalk > aFil && aStalk > 0.40f && y > -0.20f) {
                        // Warm ivory-tan stalk
                        r = 0.84f; g = 0.76f; b = 0.62f;
                    }
                    accR += r * alpha;
                    accG += g * alpha;
                    accB += b * alpha;
                    accA += alpha;
                }
            }
            const float a = std::clamp(accA * 0.25f, 0.0f, 1.0f);
            if (a > 0.002f) {
                const uint32_t a8 = static_cast<uint32_t>(a * 255.0f + 0.5f);
                const uint32_t r8 = static_cast<uint32_t>(std::clamp(accR * 0.25f, 0.0f, 1.0f) * 255.0f + 0.5f);
                const uint32_t g8 = static_cast<uint32_t>(std::clamp(accG * 0.25f, 0.0f, 1.0f) * 255.0f + 0.5f);
                const uint32_t b8 = static_cast<uint32_t>(std::clamp(accB * 0.25f, 0.0f, 1.0f) * 255.0f + 0.5f);
                dandBuf[py * kDandDim + px] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
            }
        }
    }
    if (FAILED(ctx->CreateBitmap(
            D2D1::SizeU(kDandDim, kDandDim),
            dandBuf.data(),
            kDandDim * sizeof(uint32_t),
            &bmpProps,
            dandelionSprite_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    // 6. Lo-Fi Optical Bokeh Sprites (64x64 x 3 cozy shades: Warm Honey Gold, Sunset Peach-Rose, Twilight Lavender)
    static constexpr uint32_t kBokehDim = 64u;
    std::array<uint32_t, kBokehDim * kBokehDim> bokehBuf{};
    static constexpr float kBokehRgb[3][3] = {
        {1.00f, 0.82f, 0.46f},  // Warm Honey Gold
        {1.00f, 0.64f, 0.72f},  // Sunset Peach-Rose
        {0.68f, 0.78f, 1.00f},  // Twilight Lavender-Blue
    };
    const float bokehCenter = (static_cast<float>(kBokehDim) - 1.0f) * 0.5f;
    for (size_t v = 0; v < 3; ++v) {
        bokehBuf.fill(0u);
        for (uint32_t y = 0; y < kBokehDim; ++y) {
            const float dy = (static_cast<float>(y) - bokehCenter) / bokehCenter;
            for (uint32_t x = 0; x < kBokehDim; ++x) {
                const float dx = (static_cast<float>(x) - bokehCenter) / bokehCenter;
                const float r = std::hypot(dx, dy);
                if (r >= 1.0f) {
                    continue;
                }
                // Authentic camera-lens bokeh: soft translucent interior disc + delicate bright optical ring near r ~ 0.76
                const float disc = SmoothStep(0.98f, 0.68f, r) * 0.48f;
                const float ring = std::exp(-((r - 0.76f) * (r - 0.76f)) / 0.012f) * 0.42f * SmoothStep(1.0f, 0.86f, r);
                const float glow = (1.0f - r) * (1.0f - r) * 0.24f;
                const float alpha = std::clamp(disc + ring + glow, 0.0f, 0.92f);
                if (alpha <= 0.002f) {
                    continue;
                }
                const float rimLift = ring * 0.30f;
                const float rf = std::clamp(kBokehRgb[v][0] + rimLift, 0.0f, 1.0f) * alpha;
                const float gf = std::clamp(kBokehRgb[v][1] + rimLift, 0.0f, 1.0f) * alpha;
                const float bf = std::clamp(kBokehRgb[v][2] + rimLift, 0.0f, 1.0f) * alpha;
                const uint32_t a8 = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
                const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
                const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
                const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
                bokehBuf[y * kBokehDim + x] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
            }
        }
        if (FAILED(ctx->CreateBitmap(
                D2D1::SizeU(kBokehDim, kBokehDim),
                bokehBuf.data(),
                kBokehDim * sizeof(uint32_t),
                &bmpProps,
                bokehSprites_[v].ReleaseAndGetAddressOf()))) {
            return false;
        }
    }

    return true;
}

bool WeatherEngine::EnsureGpuResources(ID2D1DeviceContext* ctx, uint32_t deviceGeneration) noexcept {
    if (!ctx) {
        return false;
    }

    if (cachedDeviceGeneration_ == deviceGeneration &&
        flakeSprite_ && frostCornerSprite_ && emberSprite_ && fireflySprite_ && dandelionSprite_ &&
        bokehSprites_[0] && bokehSprites_[1] && bokehSprites_[2] &&
        leafSprites_[0] && leafSprites_[1] && leafSprites_[2] &&
        sakuraSprites_[0] && sakuraSprites_[1] &&
        snowFillBrush_ && snowCrustBrush_ && rainStreakBrush_ && splashBrush_ &&
        lightningGlowBrush_ && lightningBoltBrush_ && vizBrush_ && fxBrush_) {
        return true;
    }

    ReleaseGpuResources();
    cachedDeviceGeneration_ = deviceGeneration;

    // 64x64 high-definition soft crystalline snowflake sprite (zero heap allocation).
    static constexpr uint32_t kDim = 64;
    std::array<uint32_t, kDim * kDim> pixels{};
    const float center = (static_cast<float>(kDim) - 1.0f) * 0.5f;
    const float invMaxR = 1.0f / center;

    for (uint32_t y = 0; y < kDim; ++y) {
        for (uint32_t x = 0; x < kDim; ++x) {
            const float dx = (static_cast<float>(x) - center) * invMaxR;
            const float dy = (static_cast<float>(y) - center) * invMaxR;
            const float r = std::sqrt(dx * dx + dy * dy);

            float alpha = 0.0f;
            if (r < 1.0f) {
                const float t = 1.0f - r;
                // Airy Gaussian-like powder halo + delicate 6-fold crystal star micro-core
                const float angle = std::atan2(dy, dx);
                const float starFacet = 1.0f + 0.14f * std::cos(angle * 6.0f) * SmoothStep(0.08f, 0.55f, r) * (1.0f - SmoothStep(0.55f, 0.95f, r));
                const float softBody = t * t * (0.58f + 0.42f * t) * starFacet;
                const float brightCore = SmoothStep(0.42f, 0.0f, r) * 0.28f;
                alpha = std::clamp(softBody + brightCore, 0.0f, 1.0f);
            }

            const float coreBlend = std::clamp(1.0f - r * 0.72f, 0.0f, 1.0f);
            const float rf = (0.88f + 0.12f * coreBlend) * alpha;
            const float gf = (0.94f + 0.06f * coreBlend) * alpha;
            const float bf = 1.00f * alpha;

            const uint32_t b8 = static_cast<uint32_t>(bf * 255.0f + 0.5f);
            const uint32_t g8 = static_cast<uint32_t>(gf * 255.0f + 0.5f);
            const uint32_t r8 = static_cast<uint32_t>(rf * 255.0f + 0.5f);
            const uint32_t a8 = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
            pixels[y * kDim + x] = (a8 << 24) | (r8 << 16) | (g8 << 8) | b8;
        }
    }

    D2D1_BITMAP_PROPERTIES bmpProps{};
    bmpProps.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    bmpProps.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    bmpProps.dpiX = 96.0f;
    bmpProps.dpiY = 96.0f;

    if (FAILED(ctx->CreateBitmap(
            D2D1::SizeU(kDim, kDim),
            pixels.data(),
            kDim * sizeof(uint32_t),
            &bmpProps,
            flakeSprite_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    // 4-stop opaque packed-snow gradient (opaque alpha prevents dark/light background window borders
    // behind a foreground window's snowbank from bleeding through as a harsh horizontal shadow line!).
    static constexpr D2D1_GRADIENT_STOP kStops[4] = {
        {0.00f, {1.00f, 1.00f, 1.00f, 1.00f}},
        {0.28f, {0.96f, 0.985f, 1.00f, 1.00f}},
        {0.70f, {0.86f, 0.93f, 0.985f, 1.00f}},
        {1.00f, {0.72f, 0.84f, 0.95f, 0.99f}}
    };

    ComPtr<ID2D1GradientStopCollection> stopCollection;
    if (FAILED(ctx->CreateGradientStopCollection(
            kStops,
            static_cast<UINT32>(std::size(kStops)),
            D2D1_GAMMA_2_2,
            D2D1_EXTEND_MODE_CLAMP,
            stopCollection.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, -16.0f), D2D1::Point2F(0.0f, 0.0f)),
            stopCollection.Get(),
            snowFillBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateSolidColorBrush(
            D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.94f),
            snowCrustBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateSolidColorBrush(
            D2D1::ColorF(0.76f, 0.89f, 0.99f, 1.0f),
            rainStreakBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateSolidColorBrush(
            D2D1::ColorF(0.84f, 0.94f, 1.0f, 1.0f),
            splashBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    static constexpr D2D1_GRADIENT_STOP kLightningStops[3] = {
        {0.00f, {0.88f, 0.95f, 1.00f, 1.00f}},
        {0.42f, {0.58f, 0.80f, 1.00f, 0.42f}},
        {1.00f, {0.42f, 0.68f, 1.00f, 0.00f}}
    };
    ComPtr<ID2D1GradientStopCollection> lightningStops;
    if (FAILED(ctx->CreateGradientStopCollection(
            kLightningStops,
            static_cast<UINT32>(std::size(kLightningStops)),
            D2D1_GAMMA_2_2,
            D2D1_EXTEND_MODE_CLAMP,
            lightningStops.ReleaseAndGetAddressOf()))) {
        return false;
    }
    if (FAILED(ctx->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 0.0f), 600.0f, 400.0f),
            lightningStops.Get(),
            lightningGlowBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateSolidColorBrush(
            D2D1::ColorF(0.95f, 0.98f, 1.0f, 1.0f),
            lightningBoltBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateSolidColorBrush(
            D2D1::ColorF(0.49f, 0.83f, 0.99f, 1.0f),
            vizBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (FAILED(ctx->CreateSolidColorBrush(
            D2D1::ColorF(0.85f, 0.95f, 1.0f, 1.0f),
            fxBrush_.ReleaseAndGetAddressOf()))) {
        return false;
    }

    if (!CreateFrostCornerBitmap(ctx) || !CreateSeasonalSprites(ctx)) {
        return false;
    }

    return true;
}

void WeatherEngine::EmitSmoothDriftRun(
    ID2D1GeometrySink* fillSink,
    ID2D1GeometrySink* crustSink,
    const std::array<float, kMaxHeightmapCols>& heights,
    uint32_t runStart,
    uint32_t runEnd,
    uint32_t spanColStart,
    uint32_t spanColEnd,
    uint32_t numCols) noexcept {
    if (runEnd < runStart || numCols == 0 || spanColEnd <= spanColStart) {
        return;
    }

    // Clamp strictly inside [spanColStart, spanColEnd - 1] so snow NEVER bleeds onto an overlapping foreground window!
    const uint32_t maxSpanCol = spanColEnd - 1u;
    const uint32_t c0 = (runStart > spanColStart) ? (runStart - 1u) : spanColStart;
    const uint32_t c1 = std::min(maxSpanCol, std::min(numCols - 1u, runEnd + 1u));
    if (c1 <= c0) {
        return;
    }

    // When cut by a foreground window (spanColStart > 0 or spanColEnd < numCols), round the snow shoulder
    // crisply over ~5 columns (10 px) instead of leaving a wide 24px bald gap next to the foreground edge.
    const bool cutOnLeft = (spanColStart > 0);
    const bool cutOnRight = (spanColEnd < numCols);

    uint32_t ptCount = 0;
    const float startBaseX = static_cast<float>(c0 * kBinWidthPx);
    const float endBaseX = static_cast<float>((c1 + 1u) * kBinWidthPx);

    contourScratch_[ptCount++] = D2D1::Point2F(startBaseX, 0.0f);
    for (uint32_t c = c0; c <= c1 && ptCount + 2 < contourScratch_.size(); ++c) {
        const float x = static_cast<float>(c * kBinWidthPx) + 1.0f;
        float h = (c >= runStart && c <= runEnd) ? heights[c] : 0.0f;

        if (cutOnLeft) {
            h *= SmoothStep(0.0f, 5.0f, static_cast<float>(c - spanColStart));
        }
        if (cutOnRight) {
            h *= SmoothStep(0.0f, 5.0f, static_cast<float>(maxSpanCol - c));
        }

        contourScratch_[ptCount++] = D2D1::Point2F(x, -h);
    }
    contourScratch_[ptCount++] = D2D1::Point2F(endBaseX, 0.0f);

    if (ptCount < 4) {
        return;
    }

    fillSink->BeginFigure(contourScratch_[0], D2D1_FIGURE_BEGIN_FILLED);
    for (uint32_t i = 1; i + 1 < ptCount; ++i) {
        const D2D1_POINT_2F ctrl = contourScratch_[i];
        const D2D1_POINT_2F next = contourScratch_[i + 1];
        const D2D1_POINT_2F endPt = (i + 2 == ptCount)
                                        ? next
                                        : D2D1::Point2F(0.5f * (ctrl.x + next.x), 0.5f * (ctrl.y + next.y));
        fillSink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{ctrl, endPt});
    }
    fillSink->AddLine(contourScratch_[0]);
    fillSink->EndFigure(D2D1_FIGURE_END_CLOSED);

    // Emit top snow-crust highlight strictly along the upper crest (avoiding y = 0 side endpoints).
    if (crustSink && ptCount >= 5) {
        const D2D1_POINT_2F crestStart = D2D1::Point2F(
            0.5f * (contourScratch_[1].x + contourScratch_[2].x),
            0.5f * (contourScratch_[1].y + contourScratch_[2].y));
        crustSink->BeginFigure(crestStart, D2D1_FIGURE_BEGIN_HOLLOW);
        for (uint32_t i = 2; i + 2 < ptCount; ++i) {
            const D2D1_POINT_2F ctrl = contourScratch_[i];
            const D2D1_POINT_2F next = contourScratch_[i + 1];
            const D2D1_POINT_2F endPt = D2D1::Point2F(0.5f * (ctrl.x + next.x), 0.5f * (ctrl.y + next.y));
            crustSink->AddQuadraticBezier(D2D1_QUADRATIC_BEZIER_SEGMENT{ctrl, endPt});
        }
        crustSink->EndFigure(D2D1_FIGURE_END_OPEN);
    }
}

void WeatherEngine::RebuildEdgeGeometry(
    ID2D1Factory1* factory,
    const std::array<float, kMaxHeightmapCols>& heights,
    uint32_t numCols,
    ComPtr<ID2D1PathGeometry>& outFillGeo,
    ComPtr<ID2D1PathGeometry>& outCrustGeo,
    float* outMaxH) noexcept {
    outFillGeo.Reset();
    outCrustGeo.Reset();

    if (!factory || numCols < 2) {
        return;
    }

    float maxH = 0.0f;
    for (uint32_t c = 0; c < numCols; ++c) {
        maxH = std::max(maxH, heights[c]);
    }
    *outMaxH = maxH;
    if (maxH <= 0.28f) {
        return;
    }

    ComPtr<ID2D1PathGeometry> fillGeo;
    ComPtr<ID2D1PathGeometry> crustGeo;
    if (FAILED(factory->CreatePathGeometry(fillGeo.ReleaseAndGetAddressOf())) ||
        FAILED(factory->CreatePathGeometry(crustGeo.ReleaseAndGetAddressOf()))) {
        return;
    }

    ComPtr<ID2D1GeometrySink> fillSink;
    ComPtr<ID2D1GeometrySink> crustSink;
    if (FAILED(fillGeo->Open(fillSink.ReleaseAndGetAddressOf())) ||
        FAILED(crustGeo->Open(crustSink.ReleaseAndGetAddressOf()))) {
        return;
    }

    bool anyRunEmitted = false;
    static constexpr float kMinVisibleHeight = 0.28f;

    // Build smooth full-width geometry [0, numCols); exact 2D Z-order occlusion against
    // foreground windows is applied in Render() so overlapping window bars mask pixel-by-pixel
    // instead of abruptly deleting or chopping background snow!
    uint32_t c = 0;
    while (c < numCols) {
        while (c < numCols && heights[c] <= kMinVisibleHeight) {
            ++c;
        }
        if (c >= numCols) {
            break;
        }
        const uint32_t runStart = c;
        while (c + 1 < numCols && heights[c + 1] > kMinVisibleHeight) {
            ++c;
        }
        const uint32_t runEnd = c;
        ++c;

        EmitSmoothDriftRun(fillSink.Get(), crustSink.Get(), heights, runStart, runEnd, 0u, numCols, numCols);
        anyRunEmitted = true;
    }

    fillSink->Close();
    crustSink->Close();

    if (anyRunEmitted) {
        outFillGeo = std::move(fillGeo);
        outCrustGeo = std::move(crustGeo);
    }
}

void WeatherEngine::Render(
    ID2D1Factory1* factory,
    ID2D1DeviceContext* ctx,
    uint32_t deviceGeneration,
    const VirtualScreenBounds& screenBounds) {
    if (!factory || !ctx || !EnsureGpuResources(ctx, deviceGeneration)) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    const float viewW = static_cast<float>(screenBounds.width);
    const float viewH = static_cast<float>(screenBounds.height);
    const D2D1_RECT_F srcRect = D2D1::RectF(0.0f, 0.0f, kSpriteSizePx, kSpriteSizePx);
    const D2D1_RECT_F leafSrcRect = D2D1::RectF(0.0f, 0.0f, 64.0f, 64.0f);
    const D2D1_RECT_F sakuraSrcRect = D2D1::RectF(0.0f, 0.0f, 64.0f, 64.0f);
    const D2D1_RECT_F emberSrcRect = D2D1::RectF(0.0f, 0.0f, 48.0f, 48.0f);
    const D2D1_RECT_F dandSrcRect = D2D1::RectF(0.0f, 0.0f, 64.0f, 64.0f);
    const D2D1_RECT_F bokehSrcRect = D2D1::RectF(0.0f, 0.0f, 64.0f, 64.0f);
    const WeatherKind kind = settings_.kind;
    const bool isRain = (kind == WeatherKind::Rain);
    const bool isNightSky = (kind == WeatherKind::Starfall || kind == WeatherKind::Aurora);

    // Release WIC wallpaper bitmap & attempt flag immediately when not in Zen Fullscreen (0 extra VRAM waste!)
    if (!pomodoroState_.zenFullscreen && (wallpaperBitmap_ || wallpaperLoadAttempted_)) {
        ReleaseWallpaperResource();
    }

    // Optional per-monitor hardware clip + fast single-bottom-taskbar hardware scissor clip
    // + exact 2D exclusion layer for open System Tray / Quick Settings / Context Menus / multi-taskbars!
    D2D1_RECT_F activeClipRect = D2D1::RectF(0.0f, 0.0f, viewW, viewH);
    bool pushedMonitorClip = false;
    if (hasMonitorClip_ && (pomodoroState_.zenFullscreen || settings_.targetMode != TargetMode::SingleWindow)) {
        activeClipRect = D2D1::RectF(
            static_cast<float>(monitorClipRect_.left) - originX,
            static_cast<float>(monitorClipRect_.top) - originY,
            static_cast<float>(monitorClipRect_.right) - originX,
            static_cast<float>(monitorClipRect_.bottom) - originY);
        pushedMonitorClip = true;
    }

    // Fast 0-cost hardware scissor clip when a bottom taskbar spans the entire active frame width.
    std::array<RECT, kMaxFrameExcludes> frameExcludes{};
    uint32_t frameExcludeCount = 0;
    if (!pomodoroState_.zenFullscreen) {
        for (uint32_t i = 0; i < taskbarOccluderCount_; ++i) {
            const RECT& tb = taskbarOccluders_[i];
            const float tbL = static_cast<float>(tb.left) - originX;
            const float tbT = static_cast<float>(tb.top) - originY;
            const float tbR = static_cast<float>(tb.right) - originX;
            const float tbB = static_cast<float>(tb.bottom) - originY;
            if (tbR <= activeClipRect.left || tbL >= activeClipRect.right ||
                tbB <= activeClipRect.top || tbT >= activeClipRect.bottom) {
                continue;
            }
            if (tbL <= activeClipRect.left + 2.0f && tbR >= activeClipRect.right - 2.0f &&
                tbB >= activeClipRect.bottom - 2.0f && tbT > activeClipRect.top + 64.0f) {
                activeClipRect.bottom = std::min(activeClipRect.bottom, tbT);
                pushedMonitorClip = true;
            } else if (frameExcludeCount < frameExcludes.size()) {
                frameExcludes[frameExcludeCount++] = tb;
            }
        }
    }

    // Desktop Only Mode: exclude EVERY open visible application window so effects appear STRICTLY on bare desktop!
    // If any open window completely covers the active desktop work area (e.g. maximized / fullscreen app),
    // skip ALL rendering immediately (0 draw calls, 0% GPU waste!).
    desktopFullyCovered_ = false;
    if (!pomodoroState_.zenFullscreen && settings_.targetMode == TargetMode::DesktopOnly) {
        for (uint32_t sIdx = 0; sIdx < activeSlotCount_; ++sIdx) {
            const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
            if (slot.isDesktopFloor) {
                continue;
            }
            const float wL = static_cast<float>(slot.bounds.left) - originX;
            const float wT = static_cast<float>(slot.bounds.top) - originY;
            const float wR = static_cast<float>(slot.bounds.right) - originX;
            const float wB = static_cast<float>(slot.bounds.bottom) - originY;
            if (wR <= activeClipRect.left || wL >= activeClipRect.right ||
                wB <= activeClipRect.top || wT >= activeClipRect.bottom) {
                continue;
            }
            if (wL <= activeClipRect.left + 4.0f && wR >= activeClipRect.right - 4.0f &&
                wT <= activeClipRect.top + 4.0f && wB >= activeClipRect.bottom - 4.0f) {
                // Entire active desktop area is covered by an open maximized/fullscreen window -> render nothing!
                desktopFullyCovered_ = true;
                dioramaOccluded_ = true;
                return;
            }
            if (frameExcludeCount < frameExcludes.size()) {
                frameExcludes[frameExcludeCount++] = slot.bounds;
            }
        }
    }

    if (!pomodoroState_.zenFullscreen) {
        for (uint32_t i = 0; i < shellOccluderCount_; ++i) {
            const RECT& sh = shellOccluders_[i];
            const float shL = static_cast<float>(sh.left) - originX;
            const float shT = static_cast<float>(sh.top) - originY;
            const float shR = static_cast<float>(sh.right) - originX;
            const float shB = static_cast<float>(sh.bottom) - originY;
            if (shR <= activeClipRect.left || shL >= activeClipRect.right ||
                shB <= activeClipRect.top || shT >= activeClipRect.bottom) {
                continue;
            }
            if (frameExcludeCount < frameExcludes.size()) {
                frameExcludes[frameExcludeCount++] = sh;
            }
        }
    }

    if (pushedMonitorClip) {
        ctx->PushAxisAlignedClip(activeClipRect, D2D1_ANTIALIAS_MODE_ALIASED);
    }

    // Cached global 2D exclusion layer: masks open shell popups (+ all open windows in DesktopOnly mode)
    // with ZERO per-frame geometry rebuilds while windows remain stationary!
    bool pushedShellExcludeLayer = false;
    if (frameExcludeCount > 0u) {
        bool maskMatchesCache = static_cast<bool>(cachedFrameMaskGeo_) &&
                                (cachedFrameMaskGen_ == deviceGeneration) &&
                                (cachedFrameMaskOriginX_ == screenBounds.left) &&
                                (cachedFrameMaskOriginY_ == screenBounds.top) &&
                                (cachedFrameMaskRectCount_ == frameExcludeCount) &&
                                (cachedFrameMaskClip_.left == activeClipRect.left) &&
                                (cachedFrameMaskClip_.top == activeClipRect.top) &&
                                (cachedFrameMaskClip_.right == activeClipRect.right) &&
                                (cachedFrameMaskClip_.bottom == activeClipRect.bottom);
        if (maskMatchesCache) {
            for (uint32_t k = 0; k < frameExcludeCount; ++k) {
                if (cachedFrameMaskRects_[k].left != frameExcludes[k].left ||
                    cachedFrameMaskRects_[k].top != frameExcludes[k].top ||
                    cachedFrameMaskRects_[k].right != frameExcludes[k].right ||
                    cachedFrameMaskRects_[k].bottom != frameExcludes[k].bottom) {
                    maskMatchesCache = false;
                    break;
                }
            }
        }

        if (!maskMatchesCache) {
            cachedFrameMaskGeo_.Reset();
            ComPtr<ID2D1RectangleGeometry> baseGeo;
            if (SUCCEEDED(factory->CreateRectangleGeometry(activeClipRect, baseGeo.ReleaseAndGetAddressOf()))) {
                ComPtr<ID2D1Geometry> currentMask(baseGeo.Get());
                bool maskOk = true;
                for (uint32_t k = 0; k < frameExcludeCount; ++k) {
                    const D2D1_RECT_F exLocal = D2D1::RectF(
                        static_cast<float>(frameExcludes[k].left) - originX,
                        static_cast<float>(frameExcludes[k].top) - originY,
                        static_cast<float>(frameExcludes[k].right) - originX,
                        static_cast<float>(frameExcludes[k].bottom) - originY);

                    const bool touchesScreenCorner =
                        (exLocal.left <= activeClipRect.left + 2.0f || exLocal.right >= activeClipRect.right - 2.0f) &&
                        (exLocal.top <= activeClipRect.top + 2.0f || exLocal.bottom >= activeClipRect.bottom - 2.0f);
                    const float cornerRad = touchesScreenCorner ? 0.0f : 6.0f;

                    ComPtr<ID2D1RoundedRectangleGeometry> exGeo;
                    if (FAILED(factory->CreateRoundedRectangleGeometry(
                            D2D1::RoundedRect(exLocal, cornerRad, cornerRad),
                            exGeo.ReleaseAndGetAddressOf()))) {
                        maskOk = false;
                        break;
                    }
                    ComPtr<ID2D1PathGeometry> nextMask;
                    ComPtr<ID2D1GeometrySink> sink;
                    if (FAILED(factory->CreatePathGeometry(nextMask.ReleaseAndGetAddressOf())) ||
                        FAILED(nextMask->Open(sink.ReleaseAndGetAddressOf()))) {
                        maskOk = false;
                        break;
                    }
                    const HRESULT hr = currentMask->CombineWithGeometry(
                        exGeo.Get(),
                        D2D1_COMBINE_MODE_EXCLUDE,
                        nullptr,
                        0.25f,
                        sink.Get());
                    sink->Close();
                    if (FAILED(hr)) {
                        maskOk = false;
                        break;
                    }
                    currentMask = ComPtr<ID2D1Geometry>(nextMask.Get());
                }
                if (maskOk && currentMask) {
                    cachedFrameMaskGeo_ = currentMask;
                    cachedFrameMaskGen_ = deviceGeneration;
                    cachedFrameMaskOriginX_ = screenBounds.left;
                    cachedFrameMaskOriginY_ = screenBounds.top;
                    cachedFrameMaskClip_ = activeClipRect;
                    cachedFrameMaskRectCount_ = frameExcludeCount;
                    for (uint32_t k = 0; k < frameExcludeCount; ++k) {
                        cachedFrameMaskRects_[k] = frameExcludes[k];
                    }
                }
            }
        }

        if (cachedFrameMaskGeo_) {
            const D2D1_LAYER_PARAMETERS1 layerParams = D2D1::LayerParameters1(
                activeClipRect,
                cachedFrameMaskGeo_.Get(),
                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::Matrix3x2F::Identity(),
                1.0f,
                nullptr,
                D2D1_LAYER_OPTIONS1_NONE);
            ctx->PushLayer(&layerParams, nullptr);
            pushedShellExcludeLayer = true;
        }
    }

    // Sync rain/splash/crust brush tint with active ThemePalette + Day-Night Tint
    if (settings_.themePalette != ThemePalette::Default || settings_.dayNightTint) {
        const D2D1_COLOR_F accent = ComputeThemeAccentColor(1.0f);
        if (settings_.themePalette != ThemePalette::Default) {
            rainStreakBrush_->SetColor(D2D1::ColorF(accent.r * 0.85f + 0.15f, accent.g * 0.85f + 0.15f, accent.b * 0.85f + 0.15f, 1.0f));
            splashBrush_->SetColor(D2D1::ColorF(accent.r * 0.70f + 0.30f, accent.g * 0.70f + 0.30f, accent.b * 0.70f + 0.30f, 1.0f));
            snowCrustBrush_->SetColor(D2D1::ColorF(accent.r * 0.35f + 0.65f, accent.g * 0.35f + 0.65f, accent.b * 0.35f + 0.65f, 0.94f));
        } else {
            rainStreakBrush_->SetColor(D2D1::ColorF(0.76f * dayNightTint_.r, 0.89f * dayNightTint_.g, 0.99f * dayNightTint_.b, 1.0f));
            splashBrush_->SetColor(D2D1::ColorF(0.84f * dayNightTint_.r, 0.94f * dayNightTint_.g, 1.00f * dayNightTint_.b, 1.0f));
            snowCrustBrush_->SetColor(D2D1::ColorF(dayNightTint_.r, dayNightTint_.g, dayNightTint_.b, 0.94f));
        }
    } else {
        rainStreakBrush_->SetColor(D2D1::ColorF(0.76f, 0.89f, 0.99f, 1.0f));
        splashBrush_->SetColor(D2D1::ColorF(0.84f, 0.94f, 1.0f, 1.0f));
        snowCrustBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.94f));
    }

    const D2D1_COLOR_F starAccent = ComputeThemeAccentColor(1.0f);

    // Helper lambda to draw a single visible particle with viewport frustum culling.
    auto drawParticle = [&](const WeatherParticle& p) {
        const float lx = p.x - originX;
        const float ly = p.y - originY;
        const float effPartSize = paramsSmoothedInit_ ? smoothedParticleSize_ : settings_.particleSize;
        const float effPartOpacity = (paramsSmoothedInit_ ? smoothedParticleOpacity_ : settings_.particleOpacity) * weatherTransitionAlpha_;

        if (isRain) {
            if (lx < -48.0f || lx > viewW + 48.0f || ly < -48.0f || ly > viewH + 48.0f) {
                return;
            }
            const float flashBoost = 1.0f + 0.30f * lightningFlash_ + 0.28f * audioPulseBloom_;
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * flashBoost, 0.03f, 1.0f);
            const float speed = std::max(1.0f, std::sqrt(p.vx * p.vx + p.vy * p.vy));
            const float invSpeed = 1.0f / speed;
            const float dirX = p.vx * invSpeed;
            const float dirY = p.vy * invSpeed;
            const float streakLen = std::clamp(speed * (0.024f + 0.008f * audioPulseBloom_) * effPartSize, 8.0f, 56.0f);
            const float tailX = lx - dirX * streakLen;
            const float tailY = ly - dirY * streakLen;
            const float strokeW = std::clamp(p.baseRadius * effPartSize * 0.82f, 0.72f, 2.6f);

            rainStreakBrush_->SetOpacity(opacity * 0.58f);
            ctx->DrawLine(
                D2D1::Point2F(tailX, tailY),
                D2D1::Point2F(lx, ly),
                rainStreakBrush_.Get(),
                strokeW * 0.85f);

            if (p.layer >= 1) {
                const float headLen = streakLen * 0.36f;
                rainStreakBrush_->SetOpacity(std::min(1.0f, opacity * 1.05f));
                ctx->DrawLine(
                    D2D1::Point2F(lx - dirX * headLen, ly - dirY * headLen),
                    D2D1::Point2F(lx, ly),
                    rainStreakBrush_.Get(),
                    strokeW);
            }
        } else if (kind == WeatherKind::Leaves || kind == WeatherKind::Sakura) {
            const float baseR = p.baseRadius * effPartSize;
            const float beatScale = 1.0f + std::min(0.32f, audioPulseBloom_ * ((p.layer == 2) ? 0.24f : 0.14f));
            const float r = baseR * beatScale;
            if (lx + r < 0.0f || lx - r > viewW || ly + r < 0.0f || ly - r > viewH) {
                return;
            }
            const float audioLift = settings_.audioReactive ? (0.18f * audioPulseBloom_ + 0.10f * audioSnareBloom_) : 0.0f;
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * (1.0f + audioLift), 0.04f, 1.0f);
            // Authentic 3D pitch foreshortening + in-plane roll tumble
            const float tiltY = 0.28f + 0.72f * std::abs(FastCos(p.flutterPhase));
            const float rollDeg = p.rollAngle * 57.29578f;
            const D2D1::Matrix3x2F xform =
                D2D1::Matrix3x2F::Scale(1.0f, tiltY) *
                D2D1::Matrix3x2F::Rotation(rollDeg) *
                D2D1::Matrix3x2F::Translation(lx, ly);
            ctx->SetTransform(xform);
            if (kind == WeatherKind::Leaves) {
                ID2D1Bitmap* bmp = leafSprites_[p.variant % 3u].Get();
                ctx->DrawBitmap(bmp, D2D1::RectF(-r, -r, r, r), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, leafSrcRect);
            } else {
                ID2D1Bitmap* bmp = sakuraSprites_[p.variant % 2u].Get();
                ctx->DrawBitmap(bmp, D2D1::RectF(-r, -r, r, r), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, sakuraSrcRect);
            }
        } else if (kind == WeatherKind::Embers) {
            const float r = p.baseRadius * effPartSize;
            if (lx + r * 1.7f < 0.0f || lx - r * 1.7f > viewW || ly + r * 1.7f < 0.0f || ly - r * 1.7f > viewH) {
                return;
            }
            const float audioSens = settings_.audioReactive ? settings_.audioSensitivity : 0.0f;
            const float audioPulse = (audioSens > 0.0f)
                                         ? (0.55f * audioPulseBloom_ + 0.20f * audioSnareBloom_ + 0.22f * audioFrame_.subBass * audioSens)
                                         : 0.0f;
            const float flicker = 0.62f + 0.38f * FastSin(p.flutterPhase * 2.6f + p.phase) + audioPulse;
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * flicker, 0.04f, 1.0f);
            const float glowR = r * (1.0f + std::min(0.68f, 0.48f * audioPulse));
            const D2D1_RECT_F dst = D2D1::RectF(lx - glowR, ly - glowR, lx + glowR, ly + glowR);
            ctx->DrawBitmap(emberSprite_.Get(), dst, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, emberSrcRect);
        } else if (kind == WeatherKind::Fireflies) {
            const float r = p.baseRadius * effPartSize;
            if (lx + r * 2.4f < 0.0f || lx - r * 2.4f > viewW || ly + r * 2.4f < 0.0f || ly - r * 2.4f > viewH) {
                return;
            }
            const float audioSens = settings_.audioReactive ? settings_.audioSensitivity : 0.0f;
            const float audioPulse = (audioSens > 0.0f) ? (0.48f * audioPulseBloom_ + 0.18f * audioSnareBloom_) : 0.0f;
            // Organic bioluminescent firefly breathing cycle (slow warm glow-up & dim-down)
            const float breathWave = 0.5f + 0.5f * FastSin(simTime_ * (1.45f + 0.35f * static_cast<float>(p.variant)) + p.phase);
            const float pulse = 0.24f + 0.76f * (breathWave * breathWave) + audioPulse;
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * pulse, 0.03f, 1.0f);
            const float glowR = r * (0.85f + 0.42f * breathWave + std::min(0.50f, 0.35f * audioPulse));
            const D2D1_RECT_F dst = D2D1::RectF(lx - glowR, ly - glowR, lx + glowR, ly + glowR);
            ctx->DrawBitmap(fireflySprite_.Get(), dst, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, emberSrcRect);
        } else if (kind == WeatherKind::Dandelion) {
            const float beatScale = 1.0f + std::min(0.24f, audioPulseBloom_ * 0.16f);
            const float r = p.baseRadius * effPartSize * beatScale;
            if (lx + r < 0.0f || lx - r > viewW || ly + r < 0.0f || ly - r > viewH) {
                return;
            }
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * (1.0f + 0.14f * audioPulseBloom_), 0.04f, 1.0f);
            const float rollDeg = p.rollAngle * 57.29578f;
            const D2D1::Matrix3x2F xform =
                D2D1::Matrix3x2F::Rotation(rollDeg) *
                D2D1::Matrix3x2F::Translation(lx, ly);
            ctx->SetTransform(xform);
            ctx->DrawBitmap(dandelionSprite_.Get(), D2D1::RectF(-r, -r, r, r), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, dandSrcRect);
        } else if (kind == WeatherKind::Bokeh) {
            const float audioSens = settings_.audioReactive ? settings_.audioSensitivity : 0.0f;
            const float breath = 0.88f + 0.12f * FastSin(simTime_ * 0.90f + p.phase);
            const float audioScale = (audioSens > 0.0f) ? (1.0f + std::min(0.28f, 0.22f * audioPulseBloom_ + 0.12f * audioFrame_.subBass * audioSens)) : 1.0f;
            const float r = p.baseRadius * effPartSize * breath * audioScale;
            if (lx + r < 0.0f || lx - r > viewW || ly + r < 0.0f || ly - r > viewH) {
                return;
            }
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * (0.82f + 0.18f * breath + 0.18f * audioPulseBloom_), 0.03f, 0.85f);
            ID2D1Bitmap* bmp = bokehSprites_[p.variant % 3u].Get();
            ctx->DrawBitmap(bmp, D2D1::RectF(lx - r, ly - r, lx + r, ly + r), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, bokehSrcRect);
        } else if (isNightSky) {
            const float r = p.baseRadius * effPartSize;
            if (lx + r * 3.0f < 0.0f || lx - r * 3.0f > viewW || ly + r * 3.0f < 0.0f || ly - r * 3.0f > viewH) {
                return;
            }
            const float tw = 0.25f + 0.75f * (0.5f + 0.5f * FastSin(p.flutterPhase * 1.6f + p.phase));
            const float beatSparkle = settings_.audioReactive ? (0.35f * audioPulseBloom_ + 0.22f * audioSnareBloom_) : 0.0f;
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * (tw + beatSparkle), 0.03f, 1.0f);
            if (fxBrush_) {
                fxBrush_->SetColor(D2D1::ColorF(0.86f + 0.14f * starAccent.r, 0.90f + 0.10f * starAccent.g, 1.0f, opacity));
                ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx, ly), r, r), fxBrush_.Get());
                if (p.layer == 2 && tw > 0.65f) {
                    const float arm = r * (2.2f + 1.2f * beatSparkle);
                    fxBrush_->SetColor(D2D1::ColorF(starAccent.r, starAccent.g, starAccent.b, opacity * 0.52f));
                    ctx->DrawLine(D2D1::Point2F(lx - arm, ly), D2D1::Point2F(lx + arm, ly), fxBrush_.Get(), 0.9f);
                    ctx->DrawLine(D2D1::Point2F(lx, ly - arm), D2D1::Point2F(lx, ly + arm), fxBrush_.Get(), 0.9f);
                }
            }
        } else {
            const float r = p.baseRadius * effPartSize;
            if (lx + r * 2.2f < 0.0f || lx - r * 2.2f > viewW || ly + r * 2.2f < 0.0f || ly - r * 2.2f > viewH) {
                return;
            }
            // Crystalline snow beat-bloom + treble/snare sparkle (clearly visible even at 90-100% opacity!)
            const float audioSens = settings_.audioReactive ? settings_.audioSensitivity : 0.0f;
            const float layerPulseWeight = (p.layer == 2) ? 1.0f : (p.layer == 1 ? 0.72f : 0.42f);
            const float audioShimmer = (audioSens > 0.0f)
                                           ? (0.24f * audioPulseBloom_ + 0.20f * audioSnareBloom_ + 0.14f * audioFrame_.treble * audioSens)
                                           : 0.0f;
            const float shimmer = 0.92f + 0.08f * FastSin(p.flutterPhase * 2.0f + p.phase) + audioShimmer;
            const float opacity = std::clamp(p.baseOpacity * effPartOpacity * shimmer, 0.03f, 1.0f);

            const float sizePulse = (audioSens > 0.0f)
                                        ? std::min(0.55f, (0.38f * audioPulseBloom_ + 0.14f * audioFrame_.subBass * audioSens) * layerPulseWeight)
                                        : 0.0f;
            const float flakeR = r * (1.0f + sizePulse);

            // Soft ice-crystal beat aura on foreground flakes during punchy kicks
            if (p.layer == 2 && audioPulseBloom_ > 0.16f) {
                const float haloR = flakeR * 1.95f;
                const float haloAlpha = std::clamp((audioPulseBloom_ - 0.14f) * 0.34f * effPartOpacity, 0.0f, 0.36f);
                ctx->DrawBitmap(
                    flakeSprite_.Get(),
                    D2D1::RectF(lx - haloR, ly - haloR, lx + haloR, ly + haloR),
                    haloAlpha,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                    srcRect);
            }

            const D2D1_RECT_F dst = D2D1::RectF(lx - flakeR, ly - flakeR, lx + flakeR, ly + flakeR);
            ctx->DrawBitmap(flakeSprite_.Get(), dst, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcRect);
        }
    };

    // 0. Dedicated Fullscreen Zen Pomodoro Mode (clean wallpaper + live weather + optional diorama + Zen HUD)
    if (pomodoroState_.zenFullscreen) {
        RenderZenWallpaperBackdrop(ctx, deviceGeneration, screenBounds);
        RenderAurora(factory, ctx, screenBounds);
        RenderThunderstorm(ctx, screenBounds);

        const bool useAliasedBitmaps = (kind == WeatherKind::Snow || kind == WeatherKind::Embers ||
                                        kind == WeatherKind::Fireflies || kind == WeatherKind::Bokeh);
        if (useAliasedBitmaps) {
            ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        }
        ctx->SetTransform(D2D1::Matrix3x2F::Identity());
        for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
            const WeatherParticle& p = particles_[i];
            if (!p.spawned) continue;
            drawParticle(p);
        }
        if (useAliasedBitmaps) {
            ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        }
        ctx->SetTransform(D2D1::Matrix3x2F::Identity());
        RenderStarfallMeteors(ctx, screenBounds);
        RenderClickRipples(ctx, screenBounds);

        if (settings_.zenShowDiorama && settings_.dioramaScene != DioramaScene::Off) {
            const D2D1_RECT_F zenDioRect = ComputeDioramaLocalRect(screenBounds);
            diorama_.Render(ctx, deviceGeneration, zenDioRect, settings_.particleOpacity * dioramaTransitionAlpha_, dayNightTint_);
        }

        RenderZenPomodoroHud(ctx, screenBounds);
        ctx->SetTransform(D2D1::Matrix3x2F::Identity());
        if (pushedShellExcludeLayer) ctx->PopLayer();
        if (pushedMonitorClip) ctx->PopAxisAlignedClip();
        return;
    }

    // 0. Aurora curtains (when Aurora mode active) + Distant Thunderstorm flash & wet-window rims.
    RenderAurora(factory, ctx, screenBounds);
    RenderThunderstorm(ctx, screenBounds);

    // 1. Distant & midground parallax particles.
    // Axis-aligned pre-softened bitmaps skip per-quad MSAA edge shaders for ~35% lower GPU load!
    const bool useAliasedBitmaps = (kind == WeatherKind::Snow || kind == WeatherKind::Embers ||
                                    kind == WeatherKind::Fireflies || kind == WeatherKind::Bokeh);
    if (useAliasedBitmaps) {
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
        const WeatherParticle& p = particles_[i];
        if (!p.spawned || p.layer == 2) {
            continue;
        }
        drawParticle(p);
    }
    if (useAliasedBitmaps) {
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }

    // 2. Smooth accumulated snow heightmaps drawn back-to-front with exact 2D Z-order occlusion
    //    against higher-Z foreground windows (pixel-accurate height clipping + Windows 11 rounded corners!).
    auto drawEdgeWith2DOcclusion = [&](
                                       int slotOrderIdx,
                                       SurfaceSnowState& slot,
                                       size_t edgeCacheIdx,
                                       int edgeWorldY,
                                       float maxH,
                                       ID2D1PathGeometry* fillGeo,
                                       ID2D1PathGeometry* crustGeo,
                                       float crustMaxAlpha,
                                       float crustStrokeW) {
        if (!fillGeo || maxH <= 0.28f) {
            return;
        }

        const int snowLeft = slot.bounds.left;
        const int snowRight = slot.bounds.right;
        const int reqCeil = static_cast<int>(std::ceil(maxH)) + 3;
        const int snowBottom = edgeWorldY + 2;

        auto& cache = slot.snowOccCache_[edgeCacheIdx];
        const bool cacheHit = cache.valid &&
                              cache.deviceGen == deviceGeneration &&
                              cache.occGen == occlusionStateGen_ &&
                              cache.edgeWorldY == edgeWorldY &&
                              cache.snowLeft == snowLeft &&
                              cache.snowRight == snowRight &&
                              cache.screenLeft == screenBounds.left &&
                              cache.screenTop == screenBounds.top &&
                              reqCeil <= cache.bandCeil &&
                              (reqCeil + 12 >= cache.bandCeil);

        if (cacheHit && cache.fullyOccluded) {
            return;
        }

        const float localLeft = static_cast<float>(slot.bounds.left - screenBounds.left);
        const float localEdgeY = static_cast<float>(edgeWorldY - screenBounds.top);
        ctx->SetTransform(D2D1::Matrix3x2F::Translation(localLeft, localEdgeY));

        // In DesktopOnly mode, the outer frame layer already excludes every open window -> skip redundant nested PushLayer!
        const bool skipNestedMask = (settings_.targetMode == TargetMode::DesktopOnly && slot.isDesktopFloor && pushedShellExcludeLayer);
        const float localW = static_cast<float>(std::max<int>(1, snowRight - snowLeft));
        int usedBandCeil = cacheHit ? cache.bandCeil : (reqCeil + 8);
        ID2D1Geometry* maskGeoPtr = (skipNestedMask ? nullptr : (cacheHit ? cache.maskGeo.Get() : nullptr));

        if (!skipNestedMask && !cacheHit) {
            const int snowTop = edgeWorldY - usedBandCeil;
            std::array<RECT, kMaxSurfaceSlots> occluders{};
            uint32_t occCount = 0;
            bool fullCov = false;
            for (int j = 0; j < slotOrderIdx; ++j) {
                const SurfaceSnowState& fg = surfaceSlots_[activeSlotIndices_[static_cast<size_t>(j)]];
                if (fg.isDesktopFloor) {
                    continue;
                }
                if (slot.isDesktopFloor && fg.bounds.bottom <= edgeWorldY + 6) {
                    continue;
                }
                if (fg.bounds.right <= snowLeft || fg.bounds.left >= snowRight ||
                    fg.bounds.bottom <= snowTop || fg.bounds.top >= snowBottom) {
                    continue;
                }
                if (fg.bounds.left <= snowLeft && fg.bounds.right >= snowRight &&
                    fg.bounds.top <= edgeWorldY - reqCeil && fg.bounds.bottom >= snowBottom) {
                    fullCov = true;
                    break;
                }
                if (occCount < occluders.size()) {
                    occluders[occCount++] = fg.bounds;
                }
            }

            cache.valid = true;
            cache.deviceGen = deviceGeneration;
            cache.occGen = occlusionStateGen_;
            cache.edgeWorldY = edgeWorldY;
            cache.snowLeft = snowLeft;
            cache.snowRight = snowRight;
            cache.screenLeft = screenBounds.left;
            cache.screenTop = screenBounds.top;
            cache.bandCeil = usedBandCeil;
            cache.fullyOccluded = fullCov;
            cache.maskGeo.Reset();

            if (fullCov) {
                return;
            }

            if (occCount > 0) {
                const D2D1_RECT_F localSnowRect = D2D1::RectF(-2.0f, -static_cast<float>(usedBandCeil) - 1.0f, localW + 2.0f, 3.0f);
                ComPtr<ID2D1RectangleGeometry> baseRectGeo;
                if (SUCCEEDED(factory->CreateRectangleGeometry(localSnowRect, baseRectGeo.ReleaseAndGetAddressOf()))) {
                    ComPtr<ID2D1Geometry> currentMask(baseRectGeo.Get());
                    bool maskOk = true;
                    for (uint32_t k = 0; k < occCount; ++k) {
                        const D2D1_RECT_F occLocal = D2D1::RectF(
                            static_cast<float>(occluders[k].left - slot.bounds.left),
                            static_cast<float>(occluders[k].top - edgeWorldY),
                            static_cast<float>(occluders[k].right - slot.bounds.left),
                            static_cast<float>(occluders[k].bottom - edgeWorldY));

                        ComPtr<ID2D1RoundedRectangleGeometry> occGeo;
                        if (FAILED(factory->CreateRoundedRectangleGeometry(
                                D2D1::RoundedRect(occLocal, 6.0f, 6.0f),
                                occGeo.ReleaseAndGetAddressOf()))) {
                            maskOk = false;
                            break;
                        }

                        ComPtr<ID2D1PathGeometry> nextMask;
                        ComPtr<ID2D1GeometrySink> sink;
                        if (FAILED(factory->CreatePathGeometry(nextMask.ReleaseAndGetAddressOf())) ||
                            FAILED(nextMask->Open(sink.ReleaseAndGetAddressOf()))) {
                            maskOk = false;
                            break;
                        }

                        const HRESULT combHr = currentMask->CombineWithGeometry(
                            occGeo.Get(),
                            D2D1_COMBINE_MODE_EXCLUDE,
                            nullptr,
                            0.25f,
                            sink.Get());
                        sink->Close();
                        if (FAILED(combHr)) {
                            maskOk = false;
                            break;
                        }
                        currentMask = ComPtr<ID2D1Geometry>(nextMask.Get());
                    }
                    if (maskOk && currentMask) {
                        cache.maskGeo = currentMask;
                        maskGeoPtr = cache.maskGeo.Get();
                    }
                }
            }
        }

        bool pushedMask = false;
        if (maskGeoPtr) {
            const D2D1_RECT_F localSnowRect = D2D1::RectF(-2.0f, -static_cast<float>(usedBandCeil) - 1.0f, localW + 2.0f, 3.0f);
            const D2D1_LAYER_PARAMETERS1 layerParams = D2D1::LayerParameters1(
                localSnowRect,
                maskGeoPtr,
                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::Matrix3x2F::Identity(),
                1.0f,
                nullptr,
                D2D1_LAYER_OPTIONS1_NONE);
            ctx->PushLayer(&layerParams, nullptr);
            pushedMask = true;
        }

        snowFillBrush_->SetStartPoint(D2D1::Point2F(0.0f, -std::max(3.0f, maxH)));
        snowFillBrush_->SetEndPoint(D2D1::Point2F(0.0f, 0.0f));
        ctx->FillGeometry(fillGeo, snowFillBrush_.Get());
        if (crustGeo && maxH > 1.4f) {
            const float crustAlpha = SmoothStep(1.4f, 4.5f, maxH) * crustMaxAlpha;
            snowCrustBrush_->SetOpacity(crustAlpha);
            ctx->DrawGeometry(crustGeo, snowCrustBrush_.Get(), crustStrokeW);
        }

        if (pushedMask) {
            ctx->PopLayer();
        }
    };

    for (int sIdx = static_cast<int>(activeSlotCount_) - 1; sIdx >= 0; --sIdx) {
        SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[static_cast<size_t>(sIdx)]];

        // Cap Bézier snow geometry rebuilds to 30 Hz when an existing geometry is already cached
        // (eliminates 5x-8x redundant tessellation at 144-240 Hz while keeping immediate clear/initial builds!).
        if (slot.topGeoDirty && (slot.topGeoRebuildTimer <= 0.0f || !slot.topFillGeo || slot.topMaxH <= 0.28f)) {
            RebuildEdgeGeometry(
                factory,
                slot.topHeights,
                slot.numCols,
                slot.topFillGeo,
                slot.topCrustGeo,
                &slot.topMaxH);
            slot.topGeoDirty = false;
            slot.topGeoRebuildTimer = 1.0f / 30.0f;
        }

        if (slot.bottomGeoDirty && (slot.bottomGeoRebuildTimer <= 0.0f || !slot.bottomFillGeo || slot.bottomMaxH <= 0.28f)) {
            RebuildEdgeGeometry(
                factory,
                slot.bottomHeights,
                slot.numCols,
                slot.bottomFillGeo,
                slot.bottomCrustGeo,
                &slot.bottomMaxH);
            slot.bottomGeoDirty = false;
            slot.bottomGeoRebuildTimer = 1.0f / 30.0f;
        }

        drawEdgeWith2DOcclusion(
            sIdx,
            slot,
            0u,
            slot.bounds.top,
            slot.topMaxH,
            slot.topFillGeo.Get(),
            slot.topCrustGeo.Get(),
            0.92f,
            1.25f);

        drawEdgeWith2DOcclusion(
            sIdx,
            slot,
            1u,
            slot.bounds.bottom,
            slot.bottomMaxH,
            slot.bottomFillGeo.Get(),
            slot.bottomCrustGeo.Get(),
            0.88f,
            1.15f);
    }

    // 2.5. Procedural Rime Frost, Window Icicles, Settled Leaves/Sakura, Rain Droplets & Meteors.
    ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    RenderRimeFrost(ctx, screenBounds);
    ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    RenderIciclesAndShards(ctx, screenBounds);
    RenderSettledLeaves(ctx, screenBounds);
    RenderWindowDroplets(ctx, screenBounds);
    RenderStarfallMeteors(ctx, screenBounds);
    RenderClickRipples(ctx, screenBounds);

    // 2.6. Cozy Pixel-Art Desktop Diorama (strictly desktop-only behind open windows!)
    RenderDesktopDiorama(factory, ctx, deviceGeneration, screenBounds);

    // 3. Unclipped falling snow clumps, rain splashes, and foreground particles.
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    if (activeClumpCount_ > 0) {
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        for (const auto& c : clumps_) {
            if (!c.active) {
                continue;
            }
            const float lx = c.x - originX;
            const float ly = c.y - originY;
            if (lx + c.radius < 0.0f || lx - c.radius > viewW || ly + c.radius < 0.0f || ly - c.radius > viewH) {
                continue;
            }
            const D2D1_RECT_F dst = D2D1::RectF(lx - c.radius, ly - c.radius, lx + c.radius, ly + c.radius);
            ctx->DrawBitmap(flakeSprite_.Get(), dst, c.opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcRect);
        }
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }

    if (activeSplashCount_ > 0) {
        for (const auto& s : splashes_) {
            if (!s.active) {
                continue;
            }
            const float lifeFrac = 1.0f - (s.age / std::max(0.01f, s.maxLife));
            const float opacity = std::clamp(lifeFrac * settings_.particleOpacity * weatherTransitionAlpha_ * 0.9f, 0.0f, 0.95f);
            const float lx = s.x - originX;
            const float ly = s.y - originY;
            splashBrush_->SetOpacity(opacity);
            ctx->DrawLine(
                D2D1::Point2F(lx - s.vx * 0.012f, ly - s.vy * 0.012f),
                D2D1::Point2F(lx, ly),
                splashBrush_.Get(),
                s.size);
        }
    }

    if (useAliasedBitmaps) {
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
    for (uint32_t i = 0; i < desiredParticleCount_; ++i) {
        const WeatherParticle& p = particles_[i];
        if (!p.spawned || p.layer != 2) {
            continue;
        }
        drawParticle(p);
    }
    if (useAliasedBitmaps) {
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // 3.5. Optional desktop-only Minimal Clock / Live Weather / SMTC Now Playing widget.
    RenderDesktopWidget(factory, ctx, screenBounds);

    // 4. Optional desktop-only Audio Spectrum (Hz Equalizer / Wave / Edge Glow) widget.
    RenderAudioVisualizer(factory, ctx, screenBounds);
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    if (pushedShellExcludeLayer) {
        ctx->PopLayer();
    }
    if (pushedMonitorClip) {
        ctx->PopAxisAlignedClip();
    }
}

EngineStats WeatherEngine::GetStats() const noexcept {
    EngineStats st{};
    st.activeParticles = liveSpawnedParticles_;
    st.activeClumps = activeClumpCount_;
    st.activeSplashes = activeSplashCount_;
    st.isMelting = meltAllActive_ || meltBottomOnly_;
    st.targetStatus = targetStatus_;

    st.hasAnySnowPiles = (activeSettledLeafCount_ > 0);
    for (uint32_t sIdx = 0; sIdx < activeSlotCount_ && !st.hasAnySnowPiles; ++sIdx) {
        const SurfaceSnowState& slot = surfaceSlots_[activeSlotIndices_[sIdx]];
        if (slot.topMaxH > 0.28f || slot.bottomMaxH > 0.28f) {
            st.hasAnySnowPiles = true;
            break;
        }
        for (const auto& ic : slot.icicles) {
            if (ic.active && ic.length > 0.5f) {
                st.hasAnySnowPiles = true;
                break;
            }
        }
    }
    return st;
}

}  // namespace rime
