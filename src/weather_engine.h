#pragma once

#include "desktop_diorama.h"
#include "types.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <array>

namespace rime {

enum class ZenDockAction : uint8_t {
    None = 0,
    TogglePause = 1,
    Reset = 2,
    Skip = 3,
    Exit = 4,
    MediaPrev = 5,
    MediaPlayPause = 6,
    MediaNext = 7
};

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

    // Syncs visible shell flyouts/popups (System Tray overflow, Quick Settings, Start, Context Menus,
    // Rime Settings Flyout) and visible Windows Taskbar bounds so weather, snow, Audio Visualizer, and
    // Desktop Dioramas never draw over them.
    void SyncShellAndTaskbarOccluders(
        const RECT* shellRects,
        uint32_t shellCount,
        const RECT* taskbarRects,
        uint32_t taskbarCount) noexcept;

    // Feeds real-time 28-band WASAPI FFT spectrum & musical rhythm metrics.
    void SetAudioFrame(const AudioFrameData& frame) noexcept {
        audioFrame_ = frame;
    }

    // Sets primary monitor work area (excludes Windows taskbar) for clean visualizer corner anchoring.
    void SetPrimaryWorkArea(const RECT& workArea) noexcept {
        primaryWorkArea_ = workArea;
        hasPrimaryWorkArea_ = (workArea.right > workArea.left && workArea.bottom > workArea.top);
        hasCachedPrimaryMon_ = false;
        if (hasPrimaryWorkArea_) {
            const HMONITOR mon = MonitorFromRect(&workArea, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(mon, &mi)) {
                cachedPrimaryMonitorRect_ = mi.rcMonitor;
                hasCachedPrimaryMon_ = true;
            }
        }
        ++occlusionStateGen_;
    }

    // Optional per-monitor clip region (when monitorIndex >= 0 restricts simulation & rendering to one display).
    void SetActiveMonitorClip(bool enabled, const RECT& monRect, const RECT& workRect) noexcept {
        hasMonitorClip_ = enabled && (monRect.right > monRect.left && monRect.bottom > monRect.top);
        monitorClipRect_ = monRect;
        if (hasMonitorClip_ && workRect.right > workRect.left && workRect.bottom > workRect.top) {
            primaryWorkArea_ = workRect;
            hasPrimaryWorkArea_ = true;
        }
        ++occlusionStateGen_;
    }

    // Feeds live Windows Accent RGB (0xRRGGBB) when ThemePalette::WindowsAccent is active.
    void SetWindowsAccentRgb(uint32_t rgb) noexcept {
        windowsAccentRgb_ = rgb & 0x00FFFFFFu;
    }

    // Feeds extracted Wallpaper Adaptive Accent RGB (0xRRGGBB) when ThemePalette::WallpaperAdaptive is active.
    void SetWallpaperAccentRgb(uint32_t rgb) noexcept {
        wallpaperAccentRgb_ = rgb & 0x00FFFFFFu;
    }

    // Queues a gentle typing rhythm pulse (never inspects keycodes; invoked only when typingBreeze is enabled).
    void NotifyTypingPulse() noexcept {
        if (pendingTypingPulses_ < 6u) {
            ++pendingTypingPulses_;
        }
    }

    // Returns true once when a fresh lightning bolt strikes so AmbientSoundEngine can sync thunder!
    bool ConsumeLightningStrike() noexcept {
        const bool fired = lightningStrikeFired_;
        lightningStrikeFired_ = false;
        return fired;
    }

    // Consumes the next queued interactive / easter-egg SFX event emitted by dioramas or weather physics.
    bool ConsumeSfxEvent(SfxEvent* outEvent) noexcept {
        if (!outEvent || pendingSfxCount_ == 0u) {
            return false;
        }
        *outEvent = pendingSfx_[pendingSfxHead_];
        pendingSfxHead_ = (pendingSfxHead_ + 1u) % kMaxPendingSfx;
        --pendingSfxCount_;
        return true;
    }

    // Triggers a cozy 3-second sparkling celebration burst across the desktop (used by Pomodoro completion).
    void TriggerCelebrationBurst() noexcept {
        celebrationTimer_ = 3.0f;
        celebrationPulseAccum_ = 0.35f;
    }

    // Feeds live SMTC Now Playing, Live Weather summary, Pomodoro & Zen Fullscreen state.
    void SetMediaNowPlaying(const MediaNowPlaying& np) noexcept { mediaNowPlaying_ = np; }
    void SetLiveWeatherSummary(const wchar_t* text) noexcept;
    void SetPomodoroState(const PomodoroState& st) noexcept;
    void SetZenCursor(int localX, int localY, float idleSec) noexcept {
        zenCursorX_ = localX;
        zenCursorY_ = localY;
        zenIdleSec_ = idleSec;
    }
    ZenDockAction HitTestZenDock(int localX, int localY, const VirtualScreenBounds& screenBounds) const noexcept;
    void ReleaseWallpaperResource() noexcept;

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

    struct Meteor {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float age = 0.0f;
        float maxLife = 0.7f;
        float tailSec = 0.14f;
        float width = 2.0f;
    };

    struct WindowDroplet {
        bool active = false;
        HWND hwnd = nullptr;
        uint8_t side = 0;       // 0 = left edge, 1 = right edge
        float yOff = 0.0f;      // Offset down from window top
        float vy = 0.0f;
        float radius = 2.2f;
        float stickTimer = 0.0f;
        float trailLen = 0.0f;
        float opacity = 0.78f;
    };

    struct Icicle {
        bool active = false;
        float xRel = 0.0f;      // Offset from window left
        float length = 0.0f;    // Current length [0..maxLen]
        float maxLen = 18.0f;
        float baseWidth = 4.0f;
    };

    struct IcicleShard {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float length = 8.0f;
        float width = 2.5f;
        float angle = 0.0f;
        float spin = 0.0f;
        float opacity = 0.9f;
    };

    struct SettledLeaf {
        bool active = false;
        HWND hwnd = nullptr;
        float xRel = 0.0f;      // Relative to window bounds.left
        float yLift = 0.0f;     // Small stacking offset above window top
        float radius = 8.0f;
        float angle = 0.0f;
        float opacity = 0.92f;
        uint8_t kindTag = 0;    // Leaves or Sakura
        uint8_t variant = 0;
    };

    struct ClickRipple {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        float age = 0.0f;
        float maxLife = 0.45f;
        float maxRadius = 115.0f;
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

        std::array<float, kMaxHeightmapCols> topHeights{};
        std::array<float, kMaxHeightmapCols> bottomHeights{};

        float topMaxH = 0.0f;
        float bottomMaxH = 0.0f;
        float velX = 0.0f;         // Smoothed window drag velocity X (px/s)
        float velY = 0.0f;         // Smoothed window drag velocity Y (px/s)
        float idleSec = 0.0f;      // Time since last move/resize (drives corner Rime Frost)
        std::array<float, 4> cornerFrost{};  // 0=TL, 1=TR, 2=BL, 3=BR frost level [0..1]
        static constexpr size_t kMaxIciclesPerWindow = 10;
        std::array<Icicle, kMaxIciclesPerWindow> icicles{};
        bool topNeedsRelax = false;
        bool bottomNeedsRelax = false;
        bool topGeoDirty = false;
        bool bottomGeoDirty = false;
        float topGeoRebuildTimer = 0.0f;
        float bottomGeoRebuildTimer = 0.0f;

        ComPtr<ID2D1PathGeometry> topFillGeo;
        ComPtr<ID2D1PathGeometry> topCrustGeo;
        ComPtr<ID2D1PathGeometry> bottomFillGeo;
        ComPtr<ID2D1PathGeometry> bottomCrustGeo;

        struct SnowOccCache {
            ComPtr<ID2D1Geometry> maskGeo;
            uint64_t occGen = 0;
            uint32_t deviceGen = 0;
            int32_t edgeWorldY = 0;
            int32_t snowLeft = 0;
            int32_t snowRight = 0;
            int32_t screenLeft = 0;
            int32_t screenTop = 0;
            int32_t bandCeil = 0;
            bool fullyOccluded = false;
            bool valid = false;
        };
        std::array<SnowOccCache, 2> snowOccCache_{};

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
            topMaxH = 0.0f;
            bottomMaxH = 0.0f;
            velX = 0.0f;
            velY = 0.0f;
            idleSec = 0.0f;
            cornerFrost.fill(0.0f);
            for (auto& ic : icicles) {
                ic.active = false;
                ic.length = 0.0f;
            }
            topNeedsRelax = false;
            bottomNeedsRelax = false;
            topGeoDirty = false;
            bottomGeoDirty = false;
            topGeoRebuildTimer = 0.0f;
            bottomGeoRebuildTimer = 0.0f;
            topFillGeo.Reset();
            topCrustGeo.Reset();
            bottomFillGeo.Reset();
            bottomCrustGeo.Reset();
            for (auto& sc : snowOccCache_) {
                sc.maskGeo.Reset();
                sc.valid = false;
            }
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
    void RefreshWipedFrostCornerBitmap(ID2D1DeviceContext* ctx, size_t cornerIdx) noexcept;
    bool CreateSeasonalSprites(ID2D1DeviceContext* ctx) noexcept;
    void RenderRimeFrost(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;

    void TriggerLightningStrike(const VirtualScreenBounds& screenBounds) noexcept;
    void UpdateThunderstorm(float dt, const VirtualScreenBounds& screenBounds) noexcept;
    void RenderThunderstorm(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;

    void UpdateAudioVisualizer(float dt) noexcept;
    void RenderAudioVisualizer(ID2D1Factory1* factory, ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;

    // Shared desktop-only 2D window occlusion (masks open app windows so audio visualizer & cozy
    // pixel-art dioramas live strictly on the desktop wallpaper with 0% GPU when fully covered).
    bool PushDesktopOnlyOcclusionLayer(
        ID2D1Factory1* factory,
        ID2D1DeviceContext* ctx,
        const VirtualScreenBounds& screenBounds,
        const D2D1_RECT_F& localBounds,
        bool* outFullyOccluded) const noexcept;
    D2D1_RECT_F ComputeFrostWorldRect(const VirtualScreenBounds& screenBounds) const noexcept;
    D2D1_RECT_F ComputeWorkAreaLocalRect(const VirtualScreenBounds& screenBounds, bool expandToFullMonitorInZen) const noexcept;
    D2D1_RECT_F ComputeDioramaLocalRect(const VirtualScreenBounds& screenBounds) const noexcept;
    void RenderDesktopDiorama(
        ID2D1Factory1* factory,
        ID2D1DeviceContext* ctx,
        uint32_t deviceGeneration,
        const VirtualScreenBounds& screenBounds) noexcept;

    // Phase 2-5 subsystems (zero-allocation fixed pools; 0% cost when disabled)
    void UpdateDayNightTint(float dt) noexcept;
    D2D1_COLOR_F ComputeThemeAccentColor(float alpha = 1.0f) const noexcept;
    void UpdateStarfall(float dt, const VirtualScreenBounds& screenBounds, float frameKickHit) noexcept;
    void RenderStarfallMeteors(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;
    void RenderAurora(ID2D1Factory1* factory, ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;
    void UpdateWindowDroplets(float dt) noexcept;
    void RenderWindowDroplets(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;
    void UpdateIcicles(float dt, float cursorSpeed) noexcept;
    void RenderIciclesAndShards(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;
    void SpawnIcicleShard(float x, float y, float vx, float vy, float len, float w) noexcept;
    void DetachWindowIcicles(SurfaceSnowState& state, float inheritVx, float inheritVy, bool detachAll) noexcept;
    void TrySettleLeaf(const WeatherParticle& p, SurfaceSnowState& slot) noexcept;
    void UpdateSettledLeaves(float dt, float cursorSpeed, float ambientWindX) noexcept;
    void RenderSettledLeaves(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;
    void ReleaseWindowLeaves(HWND hwnd, float inheritVx, float inheritVy) noexcept;
    void UpdateClickRipplesAndTyping(float dt, const VirtualScreenBounds& screenBounds) noexcept;
    void RenderClickRipples(ID2D1DeviceContext* ctx, const VirtualScreenBounds& screenBounds) noexcept;
    bool IsPointOccludedByForeground(int slotOrderIdx, float worldX, float worldY) const noexcept;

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
    bool IsPointInsideAnyOpenWindow(float worldX, float worldY) const noexcept;
    void ClearWindowOnlyAccumulations() noexcept;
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
    bool EnsureHudTextResources() noexcept;
    bool EnsureWallpaperBitmap(ID2D1DeviceContext* ctx, uint32_t deviceGeneration) noexcept;
    void RenderDesktopWidget(
        ID2D1Factory1* factory,
        ID2D1DeviceContext* ctx,
        const VirtualScreenBounds& screenBounds) noexcept;
    void RenderZenWallpaperBackdrop(
        ID2D1DeviceContext* ctx,
        uint32_t deviceGeneration,
        const VirtualScreenBounds& screenBounds) noexcept;
    void RenderZenPomodoroHud(
        ID2D1DeviceContext* ctx,
        const VirtualScreenBounds& screenBounds) noexcept;
    D2D1_RECT_F ComputeZenDockButtonRect(int btnIndex, const VirtualScreenBounds& screenBounds) const noexcept;
    D2D1_RECT_F ComputeZenMediaButtonRect(int btnIndex, const VirtualScreenBounds& screenBounds) const noexcept;
    void RebuildEdgeGeometry(
        ID2D1Factory1* factory,
        const std::array<float, kMaxHeightmapCols>& heights,
        uint32_t numCols,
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
    ComPtr<ID2D1Bitmap> fireflySprite_;
    ComPtr<ID2D1Bitmap> dandelionSprite_;
    std::array<ComPtr<ID2D1Bitmap>, 3> bokehSprites_;
    ComPtr<ID2D1LinearGradientBrush> snowFillBrush_;
    ComPtr<ID2D1SolidColorBrush> snowCrustBrush_;
    ComPtr<ID2D1SolidColorBrush> rainStreakBrush_;
    ComPtr<ID2D1SolidColorBrush> splashBrush_;
    ComPtr<ID2D1RadialGradientBrush> lightningGlowBrush_;
    ComPtr<ID2D1SolidColorBrush> lightningBoltBrush_;
    ComPtr<ID2D1SolidColorBrush> vizBrush_;
    ComPtr<ID2D1SolidColorBrush> fxBrush_;

    // Procedural Rime Frost state for the 4 virtual screen corners (TL, TR, BL, BR)
    std::array<float, 4> screenCornerFrost_{};

    // Interactive Rime Frost wipe & organic dendritic refreeze fields (fixed-size, zero per-frame heap allocs)
    static constexpr uint32_t kFrostWipeDim = 64u;
    static constexpr uint32_t kFrostWarmthDim = 32u;
    std::array<uint32_t, kFrostWipeDim * kFrostWipeDim> frostBase64_{};
    std::array<uint8_t, kFrostWipeDim * kFrostWipeDim> frostCrystalWeight64_{};
    std::array<uint32_t, kFrostWipeDim * kFrostWipeDim> frostScratch64_{};
    std::array<std::array<float, kFrostWarmthDim * kFrostWarmthDim>, 4> screenFrostWarmth_{};
    std::array<bool, 4> screenFrostHasWipe_{};
    std::array<bool, 4> screenFrostDirty_{};
    std::array<ComPtr<ID2D1Bitmap>, 4> screenFrostDynamicBmp_{};
    float frostWipeSfxCooldown_ = 0.0f;
    float frostRefreezeAccum_ = 0.0f;

    // Phase 2-5 fixed-size pools & theme/monitor state (zero per-frame heap allocations)
    static constexpr size_t kMaxMeteors = 10;
    static constexpr size_t kMaxDroplets = 96;
    static constexpr size_t kMaxIcicleShards = 64;
    static constexpr size_t kMaxSettledLeaves = 220;
    static constexpr size_t kMaxClickRipples = 8;

    std::array<Meteor, kMaxMeteors> meteors_{};
    float meteorCooldown_ = 1.2f;
    std::array<WindowDroplet, kMaxDroplets> droplets_{};
    float dropletSpawnAccum_ = 0.0f;
    std::array<IcicleShard, kMaxIcicleShards> icicleShards_{};
    uint32_t activeShardCount_ = 0;
    std::array<SettledLeaf, kMaxSettledLeaves> settledLeaves_{};
    uint32_t activeSettledLeafCount_ = 0;
    uint32_t settledLeafCursor_ = 0;
    std::array<ClickRipple, kMaxClickRipples> clickRipples_{};
    uint32_t activeRippleCount_ = 0;
    bool prevLeftBtnDown_ = false;
    bool lightningStrikeFired_ = false;
    static constexpr size_t kMaxPendingSfx = 8;
    std::array<SfxEvent, kMaxPendingSfx> pendingSfx_{};
    size_t pendingSfxHead_ = 0;
    size_t pendingSfxCount_ = 0;
    void PushSfx(SfxEvent ev) noexcept {
        if (ev == SfxEvent::None) return;
        if (pendingSfxCount_ == kMaxPendingSfx) {
            pendingSfxHead_ = (pendingSfxHead_ + 1u) % kMaxPendingSfx;
            --pendingSfxCount_;
        }
        pendingSfx_[(pendingSfxHead_ + pendingSfxCount_) % kMaxPendingSfx] = ev;
        ++pendingSfxCount_;
    }
    uint32_t pendingTypingPulses_ = 0;
    float celebrationTimer_ = 0.0f;
    float celebrationPulseAccum_ = 0.0f;

    uint32_t windowsAccentRgb_ = 0x7DD3FCu;
    uint32_t wallpaperAccentRgb_ = 0x7DD3FCu;
    bool themeAccentSmoothedInit_ = false;
    float smoothedAccentR_ = 0.49f;
    float smoothedAccentG_ = 0.83f;
    float smoothedAccentB_ = 0.99f;
    D2D1_COLOR_F dayNightTint_{1.0f, 1.0f, 1.0f, 1.0f};
    float dayNightPollAccum_ = 999.0f;

    bool hasMonitorClip_ = false;
    RECT monitorClipRect_{0, 0, 1920, 1080};

    static constexpr size_t kMaxShellOccluders = 16;
    static constexpr size_t kMaxTaskbarOccluders = 8;
    static constexpr size_t kMaxFrameExcludes = kMaxSurfaceSlots + kMaxShellOccluders + kMaxTaskbarOccluders;
    std::array<RECT, kMaxShellOccluders> shellOccluders_{};
    uint32_t shellOccluderCount_ = 0;
    std::array<RECT, kMaxTaskbarOccluders> taskbarOccluders_{};
    uint32_t taskbarOccluderCount_ = 0;

    // Cached global exclusion mask geometry (0 per-frame geometry rebuilds when windows are stationary!)
    ComPtr<ID2D1Geometry> cachedFrameMaskGeo_;
    D2D1_RECT_F cachedFrameMaskClip_{0.0f, 0.0f, 0.0f, 0.0f};
    int32_t cachedFrameMaskOriginX_ = 0;
    int32_t cachedFrameMaskOriginY_ = 0;
    std::array<RECT, kMaxFrameExcludes> cachedFrameMaskRects_{};
    uint32_t cachedFrameMaskRectCount_ = 0;
    uint32_t cachedFrameMaskGen_ = 0;
    float icicleSnapCooldown_ = 0.0f;
    SYSTEMTIME cachedHudLocalTime_{};
    float hudLocalTimeAccum_ = 1.0f;

    // Cached per-widget desktop occlusion masks (Diorama, Audio Visualizer, Desktop Widget -> 0 per-frame COM churn!)
    struct DesktopOccMaskCache {
        ComPtr<ID2D1Geometry> maskGeo;
        D2D1_RECT_F localBounds{0.0f, 0.0f, 0.0f, 0.0f};
        int32_t screenLeft = 0;
        int32_t screenTop = 0;
        TargetMode mode = TargetMode::DesktopWide;
        uint64_t occGen = 0;
        uint32_t deviceGen = 0;
        bool fullyOccluded = false;
        bool valid = false;
    };
    static constexpr size_t kDesktopOccCacheSize = 6;
    mutable std::array<DesktopOccMaskCache, kDesktopOccCacheSize> desktopOccCache_{};
    mutable uint32_t desktopOccCursor_ = 0;
    uint64_t occlusionStateGen_ = 1;
    RECT cachedPrimaryMonitorRect_{0, 0, 1920, 1080};
    bool hasCachedPrimaryMon_ = false;

    // Cached gradient brushes for Aurora (3 curtains) & Edge Glow (3 edges) -> ZERO per-frame COM churn!
    std::array<ComPtr<ID2D1LinearGradientBrush>, 3> auroraGradBrushes_{};
    std::array<D2D1_COLOR_F, 3> auroraGradCols_{};
    uint32_t auroraGradGen_ = 0;
    std::array<ComPtr<ID2D1LinearGradientBrush>, 3> edgeGlowBrushes_{};
    std::array<D2D1_COLOR_F, 3> edgeGlowCols_{};
    uint32_t edgeGlowGen_ = 0;
    bool desktopFullyCovered_ = false;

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
    float prevAudioKick_ = 0.0f;
    float audioPulseBloom_ = 0.0f;
    float audioSnareBloom_ = 0.0f;
    std::array<float, AudioFrameData::kBandCount> audioVizBars_{};
    std::array<float, AudioFrameData::kBandCount> audioPeakHold_{};
    std::array<float, AudioFrameData::kBandCount> audioPeakTimer_{};
    std::array<float, AudioFrameData::kBandCount> audioPeakVel_{};
    float audioVizAlpha_ = 0.0f;
    RECT primaryWorkArea_{0, 0, 1920, 1040};
    bool hasPrimaryWorkArea_ = false;
    DesktopDiorama diorama_{};
    bool dioramaPrevLeftDown_ = false;
    bool dioramaOccluded_ = false;

    // Frame-rate-independent smoothed weather controls for silky Native-Hz slider/preset transitions
    bool paramsSmoothedInit_ = false;
    float smoothedWindDir_ = 0.08f;
    float smoothedFallSpeed_ = 0.72f;
    float smoothedParticleSize_ = 0.95f;
    float smoothedParticleOpacity_ = 0.84f;
    float weatherTransitionAlpha_ = 1.0f;
    float dioramaTransitionAlpha_ = 1.0f;
    float auroraPhase_ = 0.0f;

    // Pre-allocated scratch contour buffer & O(1) per-frame floor occlusion mask
    std::array<D2D1_POINT_2F, kMaxHeightmapCols + 4> contourScratch_{};
    std::array<uint8_t, kMaxFloorMaskBins> unfilledFloorMask_{};

    // Desktop Minimal Widget + Zen Fullscreen Pomodoro HUD state (lazy-loaded DirectWrite & WIC wallpaper)
    MediaNowPlaying mediaNowPlaying_{};
    wchar_t liveWeatherSummary_[96]{};
    PomodoroState pomodoroState_{};
    int zenCursorX_ = -1000;
    int zenCursorY_ = -1000;
    float zenIdleSec_ = 99.0f;
    float zenDockAlpha_ = 0.0f;
    float mediaFadeAlpha_ = 0.0f;
    float breathingPhaseSec_ = 0.0f;

    ComPtr<IDWriteFactory> hudDwriteFactory_;
    ComPtr<IDWriteTextFormat> fmtWidgetTime_;
    ComPtr<IDWriteTextFormat> fmtWidgetMeta_;
    ComPtr<IDWriteTextFormat> fmtWidgetMedia_;
    ComPtr<IDWriteTextFormat> fmtZenTime_;
    ComPtr<IDWriteTextFormat> fmtZenPhase_;
    ComPtr<IDWriteTextFormat> fmtZenMeta_;
    ComPtr<IDWriteTextFormat> fmtZenDock_;

    ComPtr<ID2D1Bitmap1> wallpaperBitmap_;
    uint32_t wallpaperDeviceGen_ = 0;
    bool wallpaperLoadAttempted_ = false;
};

}  // namespace rime
