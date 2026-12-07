#pragma once

#include "types.h"

#include <d2d1_1.h>
#include <array>

namespace rime {

class WeatherEngine {
public:
    static constexpr size_t kMaxParticles = 1500;
    static constexpr size_t kMaxClumps = 1500;
    static constexpr size_t kMaxSplashes = 512;
    static constexpr size_t kMaxSurfaceSlots = 32;
    static constexpr int kBinWidthPx = 2;
    static constexpr size_t kMaxHeightmapCols = 2560;  // Up to 5120 px surface width
    static constexpr int kFloorMaskBinPx = 4;
    static constexpr size_t kMaxFloorMaskBins = 2048;  // Up to 8192 px virtual screen width

    WeatherEngine() noexcept;
    ~WeatherEngine() noexcept = default;

    WeatherEngine(const WeatherEngine&) = delete;
    WeatherEngine& operator=(const WeatherEngine&) = delete;

    void Initialize(const VirtualScreenBounds& screenBounds) noexcept;
    void ReleaseGpuResources() noexcept;

    // Applies live settings; triggers smooth snow melt automatically when switching Snow -> Rain
    // or disabling bottom-edge snow.
    void ApplySettings(const AppSettings& settings) noexcept;
    const AppSettings& GetSettings() const noexcept { return settings_; }

    // Smoothly melts all accumulated snow heightmaps to zero over ~1.5 seconds.
    void TriggerSmoothMelt() noexcept;
    void ClearSnowImmediate() noexcept;

    // Synchronizes tracked window surfaces and processes Moved / Resized / Vanished physics diffs.
    void SyncSurfaces(
        const TrackedSurface* surfaces,
        uint32_t surfaceCount,
        const WindowEventDiff* diffs,
        uint32_t diffCount,
        float dt) noexcept;

    // Feeds real-time 28-band WASAPI FFT spectrum & musical rhythm metrics.
    void SetAudioFrame(const AudioFrameData& frame) noexcept {
        audioFrame_ = frame;
    }

    // Sets primary monitor work area (excludes Windows taskbar) for clean visualizer corner anchoring.
    void SetPrimaryWorkArea(const RECT& workArea) noexcept {
        primaryWorkArea_ = workArea;
        hasPrimaryWorkArea_ = (workArea.right > workArea.left && workArea.bottom > workArea.top);
    }

    // Advances particle simulation, cursor wind, gusts, splashes, melt, and repose relaxation.
    // Zero heap allocations per frame.
    void Update(float dt, const VirtualScreenBounds& screenBounds) noexcept;

    // Renders weather particles, smooth snowdrifts, rain splashes, and falling snow clumps.
    void Render(
        ID2D1Factory1* factory,
        ID2D1DeviceContext* ctx,
        uint32_t deviceGeneration,
        const VirtualScreenBounds& screenBounds);

    EngineStats GetStats() const noexcept;

private:
    struct WeatherParticle {
        bool spawned = false;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;           // Persistent physical horizontal velocity (px/s)
        float vy = 60.0f;          // Persistent physical vertical velocity (px/s)
        float dragRate = 4.5f;     // Aerodynamic drag relaxation rate (1/s)
        float baseRadius = 2.2f;   // Base flake radius or rain streak thickness factor
        float baseFallSpeed = 60.0f;
        float swayAmp = 15.0f;
        float swayFreq = 1.2f;
        float flutterPhase = 0.0f; // Integrated crystal/leaf 3D oscillation phase
        float phase = 0.0f;        // Secondary harmonic phase offset
        float rollAngle = 0.0f;    // In-plane rotation angle (radians) for Leaves/Sakura
        float spinRate = 0.0f;     // Natural rotational tumble speed (rad/s)
        float baseOpacity = 0.75f;
        uint8_t layer = 0;         // 0 = distant, 1 = mid, 2 = foreground
        uint8_t passTopMask = 0;   // Allows a fraction of flakes to drift across window glass to bottom rim
        uint8_t kindTag = 0;       // WeatherKind tag
        uint8_t variant = 0;       // Color/shape variant for Leaves/Sakura
    };

    struct SnowClump {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float volume = 1.0f;       // Conserved heightmap snow units
        float radius = 2.8f;
        float opacity = 0.9f;
    };

    struct SplashDroplet {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float age = 0.0f;
        float maxLife = 0.20f;
        float size = 1.5f;
    };

    struct LightningSeg {
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = 0.0f;
        float y1 = 0.0f;
        float thickness = 1.4f;
        float fade = 1.0f;
    };

    struct SurfaceSnowState {
        bool active = false;
        bool seenInSync = false;
        bool isDesktopFloor = false;
        HWND hwnd = nullptr;
        RECT bounds{0, 0, 0, 0};
        RECT prevStepBounds{0, 0, 0, 0};
        uint32_t numCols = 0;
        uint32_t seed = 0;

        SpanList topExposed{};
        SpanList bottomExposed{};
        SpanList localTopExposed{};
        SpanList localBottomExposed{};

        std::array<float, kMaxHeightmapCols> topHeights{};
        std::array<float, kMaxHeightmapCols> bottomHeights{};

        float topMaxH = 0.0f;
        float bottomMaxH = 0.0f;
        float velX = 0.0f;         // Smoothed window drag velocity X (px/s)
        float velY = 0.0f;         // Smoothed window drag velocity Y (px/s)
        float idleSec = 0.0f;      // Time since last move/resize (drives corner Rime Frost)
        std::array<float, 4> cornerFrost{};  // 0=TL, 1=TR, 2=BL, 3=BR frost level [0..1]
        bool topNeedsRelax = false;
        bool bottomNeedsRelax = false;
        bool topGeoDirty = false;
        bool bottomGeoDirty = false;

        ComPtr<ID2D1PathGeometry> topFillGeo;
        ComPtr<ID2D1PathGeometry> topCrustGeo;
        ComPtr<ID2D1PathGeometry> bottomFillGeo;
        ComPtr<ID2D1PathGeometry> bottomCrustGeo;

        void ResetSlot() noexcept {
            active = false;
            seenInSync = false;
            isDesktopFloor = false;
            hwnd = nullptr;
            bounds = {0, 0, 0, 0};
            prevStepBounds = {0, 0, 0, 0};
            numCols = 0;
            topExposed.Clear();
            bottomExposed.Clear();
            localTopExposed.Clear();
            localBottomExposed.Clear();
            topMaxH = 0.0f;
            bottomMaxH = 0.0f;
            velX = 0.0f;
            velY = 0.0f;
            idleSec = 0.0f;
            cornerFrost.fill(0.0f);
            topNeedsRelax = false;
            bottomNeedsRelax = false;
            topGeoDirty = false;
            bottomGeoDirty = false;
            topFillGeo.Reset();
            topCrustGeo.Reset();
            bottomFillGeo.Reset();
            bottomCrustGeo.Reset();
        }
    };

    struct SpawnDomain {
        bool canSpawn = true;
        float minX = 0.0f;
        float maxX = 1920.0f;
        float topY = 0.0f;
        float bottomKillY = 1100.0f;
    };

    uint32_t NextRandomU32() noexcept;
    float NextFloat01() noexcept;
    float NextRange(float minVal, float maxVal) noexcept;

    float ComputeGustOffset(float timeSec, float yCoord) const noexcept;
    void SampleTurbulenceField(float x, float y, float timeSec, float baseWindX, float* outUx, float* outUy) const noexcept;
    SpawnDomain ComputeSpawnDomain(const VirtualScreenBounds& screenBounds, float ambientWindX) noexcept;
    void ConfigureParticleProfile(WeatherParticle& p, WeatherKind kind) noexcept;
    void RespawnParticle(
        WeatherParticle& p,
        const SpawnDomain& domain,
        bool randomY) noexcept;

    void UpdateCursorVelocity(float dt) noexcept;
    void UpdateCursorShapeBounds(float dt) noexcept;
    void CarveSnowdriftsWithCursor(float cursorSpeed) noexcept;
    void UpdateRimeFrost(float dt, const VirtualScreenBounds& screenBounds) noexcept;
    bool CreateFrostCornerBitmap(ID2D1DeviceContext* ctx) noexcept;
    bool CreateSeasonalSprites(ID2D1DeviceContext* ctx) noexcept;
    void RenderRimeFrost(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;

    void TriggerLightningStrike(const VirtualScreenBounds& screenBounds) noexcept;
    void UpdateThunderstorm(float dt, const VirtualScreenBounds& screenBounds) noexcept;
    void RenderThunderstorm(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;

    void UpdateAudioVisualizer(float dt) noexcept;
    void RenderAudioVisualizer(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;

    SurfaceSnowState* FindSurfaceSlot(HWND hwnd) noexcept;
    const SurfaceSnowState* FindSurfaceSlotConst(HWND hwnd) const noexcept;
    SurfaceSnowState* AllocateSurfaceSlot(const TrackedSurface& surf) noexcept;

    void HandleWindowMoved(SurfaceSnowState& state, const WindowEventDiff& diff, float dt) noexcept;
    void HandleWindowResized(SurfaceSnowState& state, const WindowEventDiff& diff, float dt) noexcept;
    void HandleWindowVanished(SurfaceSnowState& state, const RECT& oldBounds) noexcept;

    void SpawnClump(float x, float y, float vx, float vy, float volume) noexcept;
    void SpawnRainSplash(float x, float y, float incomingVx, float intensityScale) noexcept;

    void ShedEdgeToClumps(
        std::array<float, kMaxHeightmapCols>& heights,
        uint32_t startCol,
        uint32_t endCol,
        int leftScreenX,
        int baseScreenY,
        float fraction,
        float baseVx,
        float baseVy,
        bool shedAll) noexcept;

    static float ComputeTopCap(
        uint32_t col,
        uint32_t numCols,
        uint32_t seed,
        bool isFloor,
        float maxPileScale) noexcept;
    static float ComputeBottomCap(
        uint32_t col,
        uint32_t numCols,
        uint32_t seed,
        float maxPileScale) noexcept;

    bool DepositSnowOnTop(SurfaceSnowState& state, int worldX, float amount, bool allowOverflow) noexcept;
    bool DepositSnowOnBottom(SurfaceSnowState& state, int worldX, float amount) noexcept;
    void RebuildUnfilledFloorMask(const VirtualScreenBounds& screenBounds) noexcept;
    bool HasUnfilledWindowAboveFloorAtX(int worldX, int screenLeft) const noexcept;

    bool StepMeltHeightmap(
        std::array<float, kMaxHeightmapCols>& heights,
        uint32_t numCols,
        float dt,
        float* outMaxH) noexcept;

    bool RelaxHeightmap(
        std::array<float, kMaxHeightmapCols>& heights,
        uint32_t numCols,
        bool isFloor,
        float* outMaxH) noexcept;

    bool EnsureGpuResources(ID2D1DeviceContext* ctx, uint32_t deviceGeneration) noexcept;
    void RebuildEdgeGeometry(
        ID2D1Factory1* factory,
        const std::array<float, kMaxHeightmapCols>& heights,
        uint32_t numCols,
        int surfaceLeftX,
        const SpanList& exposedSpans,
        ComPtr<ID2D1PathGeometry>& outFillGeo,
        ComPtr<ID2D1PathGeometry>& outCrustGeo,
        float* outMaxH) noexcept;

    void EmitSmoothDriftRun(
        ID2D1GeometrySink* fillSink,
        ID2D1GeometrySink* crustSink,
        const std::array<float, kMaxHeightmapCols>& heights,
        uint32_t runStart,
        uint32_t runEnd,
        uint32_t spanColStart,
        uint32_t spanColEnd,
        uint32_t numCols) noexcept;

    AppSettings settings_{};
    uint32_t rngState_ = 0x9E3779B9u;
    float simTime_ = 0.0f;
    float relaxAccumulator_ = 0.0f;

    VirtualScreenBounds lastBounds_{};
    bool initialized_ = false;

    bool meltAllActive_ = false;
    bool meltBottomOnly_ = false;

    struct CursorBoundsEntry {
        HCURSOR handle = nullptr;
        float offL = 0.0f;
        float offT = 0.0f;
        float offR = 16.0f;
        float offB = 24.0f;
    };

    // Cursor tracking for full-cursor body collision, wind wake, carving & frost warmth
    bool cursorInitialized_ = false;
    POINT prevCursorPt_{0, 0};
    POINT lastCursorPt_{0, 0};
    float cursorVx_ = 0.0f;
    float cursorVy_ = 0.0f;
    HCURSOR cachedCursorHandle_ = nullptr;
    float cursorShapePollAccum_ = 1.0f;
    float cursorOffLeft_ = 0.0f;
    float cursorOffTop_ = 0.0f;
    float cursorOffRight_ = 16.0f;
    float cursorOffBottom_ = 24.0f;
    std::array<CursorBoundsEntry, 16> cursorBoundsCache_{};
    uint32_t cursorCacheNextIdx_ = 0;

    TargetWindowStatus targetStatus_ = TargetWindowStatus::NoneSelected;
    uint32_t liveSpawnedParticles_ = 0;

    std::array<WeatherParticle, kMaxParticles> particles_{};
    uint32_t desiredParticleCount_ = 850;

    std::array<SnowClump, kMaxClumps> clumps_{};
    uint32_t clumpCursor_ = 0;
    uint32_t activeClumpCount_ = 0;

    std::array<SplashDroplet, kMaxSplashes> splashes_{};
    uint32_t splashCursor_ = 0;
    uint32_t activeSplashCount_ = 0;

    std::array<SurfaceSnowState, kMaxSurfaceSlots> surfaceSlots_{};
    std::array<uint8_t, kMaxSurfaceSlots> activeSlotIndices_{};
    uint32_t activeSlotCount_ = 0;

    // Cached Direct2D device resources
    uint32_t cachedDeviceGeneration_ = 0;
    ComPtr<ID2D1Bitmap> flakeSprite_;
    ComPtr<ID2D1Bitmap> frostCornerSprite_;
    std::array<ComPtr<ID2D1Bitmap>, 3> leafSprites_;
    std::array<ComPtr<ID2D1Bitmap>, 2> sakuraSprites_;
    ComPtr<ID2D1Bitmap> emberSprite_;
    ComPtr<ID2D1LinearGradientBrush> snowFillBrush_;
    ComPtr<ID2D1SolidColorBrush> snowCrustBrush_;
    ComPtr<ID2D1SolidColorBrush> rainStreakBrush_;
    ComPtr<ID2D1SolidColorBrush> splashBrush_;
    ComPtr<ID2D1RadialGradientBrush> lightningGlowBrush_;
    ComPtr<ID2D1SolidColorBrush> lightningBoltBrush_;
    ComPtr<ID2D1SolidColorBrush> vizBrush_;

    // Procedural Rime Frost state for the 4 virtual screen corners (TL, TR, BL, BR)
    std::array<float, 4> screenCornerFrost_{};

    // Thunderstorm lightning state (zero heap allocations)
    static constexpr size_t kMaxLightningSegs = 48;
    std::array<LightningSeg, kMaxLightningSegs> lightningSegs_{};
    uint32_t lightningSegCount_ = 0;
    float lightningCooldown_ = 2.0f;
    float lightningElapsed_ = -1.0f;
    float lightningDuration_ = 0.42f;
    float lightningFlash_ = 0.0f;
    float lightningOriginX_ = 0.0f;
    float lightningOriginY_ = 0.0f;

    // Multi-band Audio Sync & Hz Spectrum Visualizer state (zero heap allocations)
    AudioFrameData audioFrame_{};
    uint32_t lastConsumedBeatSerial_ = 0;
    float audioPulseBloom_ = 0.0f;
    float audioSnareBloom_ = 0.0f;
    std::array<float, AudioFrameData::kBandCount> audioVizBars_{};
    std::array<float, AudioFrameData::kBandCount> audioPeakHold_{};
    std::array<float, AudioFrameData::kBandCount> audioPeakTimer_{};
    std::array<float, AudioFrameData::kBandCount> audioPeakVel_{};
    float audioVizAlpha_ = 0.0f;
    RECT primaryWorkArea_{0, 0, 1920, 1040};
    bool hasPrimaryWorkArea_ = false;

    // Pre-allocated scratch contour buffer & O(1) per-frame floor occlusion mask
    std::array<D2D1_POINT_2F, kMaxHeightmapCols + 4> contourScratch_{};
    std::array<uint8_t, kMaxFloorMaskBins> unfilledFloorMask_{};
};

}  // namespace rime
