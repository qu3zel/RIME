#pragma once

#include "types.h"

#include <d2d1_1.h>
#include <array>
#include <cstdint>

namespace rime {

struct DioramaUpdateInput {
    float dt = 0.016f;
    float simTime = 0.0f;
    DioramaScene scene = DioramaScene::Off;
    WeatherKind activeWeather = WeatherKind::Snow;
    float windDirection = 0.0f;
    bool audioReactive = false;
    float audioSubBass = 0.0f;
    float audioPulse = 0.0f;

    // Mouse interaction (canvas pixel space). cursorActive is false whenever the cursor is far away
    // from the scene or sits on top of a regular app window.
    bool cursorActive = false;
    float cursorX = -100.0f;
    float cursorY = -100.0f;
    bool clicked = false;     // Left-button press edge that happened on the desktop scene
    bool visible = true;      // false when the whole scene is hidden behind windows (skips rasterizing)
    float lightningFlash = 0.0f;  // 0..1 active atmospheric lightning illumination from WeatherEngine
    bool isRaining = false;       // true when active WeatherKind::Rain (adds roof/scene micro-glints)
};

// Self-contained procedural pixel-art desktop diorama renderer.
// Draws onto a crisp 96x64 premultiplied-BGRA canvas (~24 KB, zero heap allocations) at a cozy
// ~11-18 FPS cadence and blits via Nearest-Neighbor. Every scene reacts to the mouse
// (eye tracking, hover reactions, click interactions) and to audio.
class DesktopDiorama {
public:
    static constexpr uint32_t kCanvasW = 96u;
    static constexpr uint32_t kCanvasH = 64u;

    DesktopDiorama() noexcept = default;
    ~DesktopDiorama() noexcept = default;

    DesktopDiorama(const DesktopDiorama&) = delete;
    DesktopDiorama& operator=(const DesktopDiorama&) = delete;

    static DioramaScene ResolveEffectiveScene(DioramaScene requested, WeatherKind weather) noexcept;

    void Update(const DioramaUpdateInput& in) noexcept;

    void Render(
        ID2D1DeviceContext* ctx,
        uint32_t deviceGeneration,
        const D2D1_RECT_F& dstRect,
        float masterOpacity,
        const D2D1_COLOR_F& dayNightTint) noexcept;

    void ReleaseGpuResources() noexcept;
    void ResetForOff() noexcept;

    // Returns and clears the latest interactive / easter-egg click sound triggered on the diorama.
    SfxEvent ConsumeSfxEvent() noexcept {
        const SfxEvent ev = pendingSfx_;
        pendingSfx_ = SfxEvent::None;
        return ev;
    }

private:
    struct Particle {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float age = 0.0f;
        float maxLife = 1.0f;
        uint8_t kind = 0;
    };

    // Short-lived interaction effects (hearts, sparkles, ripples, "zzz", "!", shooting stars, snow puffs)
    enum class FxKind : uint8_t { Dot = 0, Heart, Sparkle, Ripple, Zzz, Bang, Streak, Puff };
    struct Fx {
        bool active = false;
        FxKind kind = FxKind::Dot;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        float ay = 0.0f;
        float age = 0.0f;
        float life = 1.0f;
        uint32_t rgb = 0xFFFFFFu;
    };

    struct Chibi {
        uint32_t skin = 0xF0C09Au;
        uint32_t skinShade = 0xD9A07Au;
        uint32_t skinLit = 0xFFD9B4u;
        uint32_t hat = 0xDC2626u;
        uint32_t trim = 0xF1F5F9u;
        uint32_t hair = 0x5B3A29u;
        uint32_t pom = 0;  // 0 = none
    };

    uint32_t NextRng() noexcept;
    float NextRng01() noexcept;
    float RngRange(float lo, float hi) noexcept { return lo + (hi - lo) * NextRng01(); }

    bool EnsureGpuResources(ID2D1DeviceContext* ctx, uint32_t deviceGeneration) noexcept;

    // Canvas primitives (premultiplied BGRA)
    void ClearCanvas() noexcept;
    void Plot(int x, int y, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void FillRectPx(int x0, int y0, int w, int h, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void DrawHLine(int x0, int x1, int y, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void DrawVLine(int x, int y0, int y1, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void DrawLinePx(int x0, int y0, int x1, int y1, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void FillCirclePx(int cx, int cy, int r, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void AddSoftPixelGlow(int cx, int cy, int radius, uint32_t rgb, float peakAlpha) noexcept;
    void DrawHeartIcon(int cx, int cy, uint32_t rgb, uint8_t alpha = 255u) noexcept;
    void DrawPineTree(int baseX, int baseY, int height, uint32_t darkCol, uint32_t midCol, bool snowy, int shake) noexcept;
    void DrawGround(int top, int depth, uint32_t hi, uint32_t mid, uint32_t deep, uint32_t tuft) noexcept;
    void DrawChibiHead(int x, int y, const Chibi& c, int lookX, int lookY, bool blink, int mouth, int lit) noexcept;
    void ApplyOutline(int groundTop) noexcept;

    // Mouse helpers
    bool CursorIn(int x0, int y0, int x1, int y1) const noexcept;
    void LookToward(int headX, int headY, int defX, int* outX, int* outY) const noexcept;

    // FX pool
    void SpawnFx(FxKind kind, float x, float y, float vx, float vy, float ay, float life, uint32_t rgb) noexcept;
    void SpawnHearts(float x, float y, int count) noexcept;
    void SpawnBurst(float x, float y, int count, float speed, float ay, uint32_t rgbA, uint32_t rgbB, float life) noexcept;
    void StepFx(float dt) noexcept;
    void DrawFx() noexcept;

    void HandleClick(DioramaScene eff) noexcept;
    void StepParticles(float dt, DioramaScene eff, float wind) noexcept;
    void RasterizeCurrentScene() noexcept;
    void DrawCampfireScene() noexcept;
    void DrawWinterCabinScene() noexcept;
    void DrawRainyLampScene() noexcept;
    void DrawSakuraShrineScene() noexcept;
    void DrawStargazerScene() noexcept;
    void DrawRamenStallScene() noexcept;
    void DrawCoffeeWindowScene() noexcept;
    void DrawLighthouseScene() noexcept;

    std::array<uint32_t, kCanvasW * kCanvasH> pixels_{};
    std::array<Particle, 24> particles_{};
    std::array<Fx, 48> fx_{};
    std::array<float, 8> react_{};  // per-scene reaction timers (seconds remaining)

    ComPtr<ID2D1Bitmap> canvasBitmap_;
    ComPtr<ID2D1RadialGradientBrush> warmHaloBrush_;
    uint32_t cachedDeviceGeneration_ = 0;

    DioramaScene lastEffectiveScene_ = DioramaScene::Off;
    float animTime_ = 0.0f;
    float rasterAccum_ = 1.0f;
    float particleSpawnAccum_ = 0.0f;
    float ambientFxAccum_ = 0.0f;
    float twirlFxAccum_ = 0.0f;
    float windSmooth_ = 0.0f;
    float audioPulseSmooth_ = 0.0f;

    bool cursorActive_ = false;
    float cursorX_ = -100.0f;
    float cursorY_ = -100.0f;
    float lightLevel_ = 1.0f;     // smoothed window / lamp brightness
    bool lightOn_ = true;
    float aimAngle_ = 0.8f;       // telescope elevation (radians)
    float birdClock_ = 0.0f;      // cabin bird: <0 sitting, >=0 flight timeline

    float glowCenterNormX_ = 0.50f;
    float glowCenterNormY_ = 0.72f;
    float glowStrength_ = 0.0f;
    float lightningFlash_ = 0.0f;
    bool weatherRaining_ = false;
    bool bitmapDirty_ = true;
    SfxEvent pendingSfx_ = SfxEvent::None;
    uint32_t rngState_ = 0x5EED1234u;
};

}  // namespace rime
