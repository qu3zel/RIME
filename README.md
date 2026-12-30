<div align="center">

# Rime `v1.4.2`

**Ultra-lightweight, native Windows desktop weather, focus & atmosphere sanctuary**  
Pure **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition · WASAPI**

*Zero Electron · Zero WebView2 · Zero Qt · Zero .NET · Zero third-party DLLs — one portable **~1.0 MB** native executable.*

**[Live Website & Interactive Demo](https://qu3zel.github.io/RIME/)** · **[Download Latest Release](https://github.com/qu3zel/RIME/releases/latest)**

<br />

<img src="assets/preview.png" alt="Rime v1.4.2 — Native Desktop Weather & Focus Atmosphere Preview" width="100%" />

</div>

---

## Highlights

- **Signature Mood Scenes & Shareable `RIME1:` Codes**
  - One-click curated full-package scenes (**`Tokyo 2AM`**, **`Alpine Study`**, **`Kyoto Spring`**, **`Nordic Aurora`**, **`Midnight Café`**, **`Coastal Storm`**) switch weather, physics, pixel-art diorama, 6-channel ambient DSP mix, and color palette in unison with smooth cross-fades.
  - **One-Click Clipboard Share Codes (`RIME1:...`):** Export or import your exact atmosphere setup as a compact CRC16-verified code string (tolerates Discord/Markdown backticks and preserves system preferences).
  - Upgraded **Custom 1 / Custom 2** user slots persist full scenes while remaining backwards-compatible with older `rime.ini` files.
- **Interactive Rime Wipe, Wallpaper Adaptive Palette & Smooth Cross-Fades**
  - **Interactive Frost & Mist Wipe:** Sweep your cursor across frosted screen corners (Snow hoarfrost or Rain window condensation) to melt clear trails that organically **recrystallize along dendritic ice veins** over ~9–11 seconds (0% extra cost when idle).
  - **Wallpaper Adaptive Palette (`Wall`):** On-demand WIC hue-bucketed vibrancy sampler extracts your Windows desktop wallpaper's dominant accent color, instantly refreshes on `SPI_SETDESKWALLPAPER`, and retains **0 bytes** of bitmap RAM.
  - **Liquid Transitions:** Silky visual, theme-accent, diorama, and ~1.2s acoustic cross-fades whenever scenes, schedules, or themes change.
- **Focus Studio 2.0 & Fullscreen Clean-Wallpaper Zen Mode**
  - **`Classic 25/5` · `Deep 50/10` · `Sprint 15/3` · `Custom` (`5–120m` focus / `1–30m` break)** rhythms with 100% local daily focus minutes & consecutive-day **streak** tracking (`rime.ini`, zero cloud).
  - **Phase-Linked Break Atmosphere:** Automatically shifts to a calm break vibe (*Sakura* by day, *Fireflies* at night) during breaks and restores your focus atmosphere when work resumes.
  - **Zen Break Box Breathing Pacer (`4-4-4-4`):** Serene luminous pulsing halo & phase cue (`Inhale · Hold · Exhale · Rest`) during breaks.
  - **Fullscreen Zen Mode + Floating SMTC Media Controls:** Covers the screen with your actual Windows wallpaper + live weather + diorama + editorial timer + auto-hiding Ghost Control Dock & **`⏮  ⏯  ⏭`** media transport controls (`Space` pause/resume, `Esc` exit).
- **6-Channel Layered Procedural Ambient Soundscape Mixer (`WASAPI` Real-Time DSP)**
  - Pure C++17 stereo synthesizer with **zero audio files**, **0% CPU / 0 threads when off**, automatic playback device hot-switching, and smart external-audio ducking.
  - Blend **`Rain`** (+ lightning-synced thunder), **`Fire`** (hearth crackle), **`Wind`**, **`Night`** (stereo field crickets), **`Ocean`** (breaking coastal waves & foam wash), and **`Focus`** (warm brown/pink Lo-Fi study bed) independently, plus 15 interactive procedural SFX & Tibetan wind-chime completion bells.
- **Desktop-Only Minimal Clock, Live Weather & SMTC Now Playing Widget (`3 Styles`)**
  - Choose **`Editorial`**, **`Compact`** (frosted glass pill), or **`Minimal`** styling — lives strictly behind open windows and taskbar with 0% CPU when disabled.
- **10 Weather Engines · 8 Interactive Pixel-Art Dioramas · Fluent 2 UI (`EN / TR`)**
  - **Snow**, **Rain & Thunderstorm**, **Autumn Leaves**, **Sakura**, **Dandelion**, **Night Embers**, **Starfall**, **Aurora Borealis**, **Fireflies**, and **Lo-Fi Bokeh** + **8 interactive 96×64 dioramas** with mouse, audio, lightning, and rain reactions.
  - Windows 11 Acrylic 5-tab Fluent 2 flyout synced to Light/Dark theme, Native-Hz (`60–360 Hz`) spring motion, GPU device-lost & sleep/wake recovery, 28-band WASAPI Loopback Audio Sync, Live Weather (Open-Meteo), Day/Night Schedule, Per-App Rules, Global Hotkeys, Hide in Screen Share, Fullscreen Auto-Pause, Battery Saver, and PE-verified One-Click Self-Updater.

---

## Quick Start

1. Download **`Rime.exe`** from the [Releases](../../releases/latest) page.
2. Run `Rime.exe` — no installer required, and no config files are created next to the executable.
3. Left-click the **Rime** snowflake icon in the Windows System Tray to open the 5-tab Fluent Settings Flyout, or right-click for quick actions.
4. All preferences & local focus stats save atomically to `%LOCALAPPDATA%\Rime\rime.ini`.

> **Hotkeys (when enabled):** `Ctrl+Alt+P` Pause/Resume · `Ctrl+Alt+M` Melt & Clear · `Ctrl+Alt+N` Next Atmosphere · `Ctrl+Alt+D` Toggle Desktop Only  
> **Flyout Keys:** `← / →` or `Ctrl+Tab` Switch Tabs · `Esc` Close  
> **Fullscreen Zen Keys:** `Space` Pause/Resume · `Esc` Exit Zen Mode

---

## Building & Testing from Source

Requires **Windows 10/11** + **CMake 3.16+** + **MSVC** or **MinGW-w64 (UCRT / Ninja)**.

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

Output binary: `build/Rime.exe` · Automated test binary: `build/RimeTests.exe`

---

## Architecture

| Module | Responsibility |
| --- | --- |
| `src/overlay.*` | Transparent click-through DirectComposition + D3D11/DXGI flip-model overlay, interactive Zen Fullscreen toggle, GPU device-lost/sleep-wake recovery, Per-Monitor V2 DPI, `WDA_EXCLUDEFROMCAPTURE`, Native-Hz QPC pacing |
| `src/window_tracker.*` | `SetWinEventHook` live window tracking, `DWMWA_EXTENDED_FRAME_BOUNDS`, Z-order occlusion spans, System Tray / Quick Settings / Taskbar occluders, fullscreen & foreground app rules |
| `src/weather_engine.*` | Fixed-pool particle/clump/splash simulation, 10 procedural weather engines, 2px snow heightmaps, Interactive Rime Frost wipe & dendritic refreeze, smooth cross-fades, Thunderstorm lighting, cached `Desktop Only` occlusion, Hz Visualizer |
| `src/weather_effects.*` | Modular Starfall meteors, phase-continuous Aurora ribbons, Rain glass droplets, Icicles, Settled Leaves/Sakura, Click Ripples, Typing Breeze, Circadian Day-Night Tint |
| `src/zen_hud.cpp` | On-demand WIC desktop wallpaper loader, 3-style desktop-only Clock/Weather/SMTC widget, Fullscreen Zen Pomodoro HUD, Break Box-Breathing Pacer & auto-hiding Ghost Control Dock + SMTC media bar |
| `src/wallpaper_palette.*` | Zero-retained-RAM WIC wallpaper path & HSV vibrancy accent color extractor with change-signature caching |
| `src/scene_codec.*` | 6 curated full-package Mood Scenes & CRC16-verified URL-safe Base64 `RIME1:` scene share encoder/decoder |
| `src/desktop_diorama.*` | 8 interactive procedural 96×64 pixel-art desktop dioramas with mouse, audio, lightning flash & rain cross-reactions |
| `src/ambient_sound.*` | Zero-asset pure C++17 WASAPI stereo DSP synthesizer for 6-channel Rain/Fire/Wind/Crickets/Ocean/FocusNoise mixer, lightning-synced thunder, Tibetan wind chime & 15 procedural SFX |
| `src/audio_reactor.*` | Native WASAPI loopback capture, 48 kHz RBJ biquad split-bass filters, 1024-pt Radix-2 FFT, dual-horizon adaptive AGC |
| `src/media_tracker.*` | Zero-dependency dynamically-loaded `combase.dll` Windows SMTC Now Playing reader + universal OS media transport commands |
| `src/live_weather.*` | Non-blocking async native `WinHTTP` HTTPS client for Open-Meteo real-time weather mirroring (supports custom UTF-8 cities) |
| `src/tray_ui.*` & `src/i18n.h` | 5-tab Windows 11 Fluent 2 Light/Dark Acrylic Settings Flyout, Mood Scenes & Share bar, Focus Studio 2.0, 6-channel ambient mixer, TR/EN localization, Native-Hz spring animations |
| `src/update_checker.h` | On-demand async WinHTTP GitHub Releases checker + PE-verified one-click in-app self-updater |
| `src/config.*` | Debounced atomic UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` parser/writer, local focus stats persistence & `HKCU\...\Run` startup helper |
| `tests/rime_tests.cpp` | Automated C++17 headless verification suite (`scene_codec`, `config`, Focus streaks, 6-ch + 15-SFX DSP safety, multi-monitor `SpanList` math) |

---

## License

MIT License — see [LICENSE](LICENSE).
