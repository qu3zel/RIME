<div align="center">

# Rime `v1.2.0`

**Ultra-lightweight, native Windows desktop weather & atmosphere overlay**  
Pure **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition**

*Zero Electron · Zero WebView2 · Zero Qt · Zero .NET · Zero third-party DLLs — one portable **~840 KB** native executable.*

<br />

<img src="assets/preview.png" alt="Rime v1.2.0 — Native Desktop Weather & Atmosphere Preview" width="100%" />

</div>

---

## Highlights

- **10 Weather & Atmosphere Engines (13 Built-in Presets + 2 Custom Slots + Auto-Cycle)**
  - **Snow (`Gentle Snow`, `Heavy Snow`, `Blizzard`):** 3-layer parallax snowflakes, 2D curl-turbulence wind eddies, realistic heightmap snowdrifts on open window edges and the Windows taskbar (with Z-order occlusion, hanging crystal icicles, avalanche/collapse clumps, and smooth ~1.5s melt).
  - **Rain & Thunderstorm (`Light Rain`, `Heavy Storm`):** Gunn-Kinzer droplet scaling, velocity-aligned streaks, stick-slip window glass droplets, ballistic window-top splashes, and realistic double-pulse distant lightning with wet-window top-rim reflections.
  - **Procedural Botanical Seasons (`Autumn Leaves`, `Sakura`, `Dandelion`):** 2x2 MSAA supersampled 5-lobed maple leaves, serrated crimson broadleaves, heart-cleft cherry blossom petals, and airy dandelion seed parachutes with 3D tumbling physics and organic edge settling.
  - **Cozy Night & Light Atmospheres (`Night Embers`, `Starfall`, `Aurora Borealis`, `Fireflies`, `Lo-Fi Bokeh`):** Curious cursor-orbiting bioluminescent fireflies, soft lens-optical bokeh discs, buoyant rising embers, shooting-star meteors, and 3-curtain smooth phase-continuous Northern Lights.
  - **Auto-Cycle Atmosphere & One-Click Reset:** Optionally crossfade automatically between all 13 atmospheres every 10 minutes, or save/recall 2 personal Custom Preset slots.
- **Zero-Asset Procedural Ambient Soundscape (`WASAPI` Real-Time DSP)**
  - Pure C++17 stereo acoustic synthesizer with **zero MP3/WAV files** and **0% CPU / 0 threads when off or paused**.
  - Choose **`Auto`** (smoothly crossfades to match active weather), **`Rain`** (windowpane pink-noise rain + droplets + **distant thunder synced with lightning strikes**), **`Fireplace`** (warm hearth rumble + woody crackle pops), or **`Wind`** (modulated Nordic gusts shaped by wind direction & turbulence), with dedicated volume control.
- **Windows 11 Fluent 2 Light & Dark Acrylic UI · Bilingual (`EN / TR`) · True Native-Hz Motion**
  - Genuine Windows 11 Acrylic backdrop (`DWMWA_SYSTEMBACKDROP_TYPE`) with automatic **Light / Dark / Auto** Windows theme sync (`AppsUseLightTheme`), native `Segoe UI Variable` typography, weather-adaptive accents, living Hero Atmosphere card, keyboard tab navigation (`Left / Right`, `Ctrl+Tab`, `Esc`), and **English / Turkish (`Auto / EN / TR`)** localization across the Flyout and System Tray menu.
  - Hardware-detected **Native Refresh Rate** (`DwmGetCompositionTimingInfo`, 60 / 120 / 144 / 165 / 240 / 360 Hz) drives phase-locked frame pacing, spring-animated UI controls, and smooth weather transitions.
  - Optional **Cozy Pomodoro Focus Timer (`25:00`)** in the Hero bar with footer countdown and a gentle 3-second particle celebration burst on completion, plus a manual one-click **GitHub Update Checker** (zero background network polling).
- **3 Display Modes — `Full Desktop`, `Desktop Only`, and Auto-Reconnecting `Target Window`**
  - **`Full Desktop`:** Weather interacts with open windows and the desktop.
  - **`Desktop Only`:** Effects render strictly on bare desktop space behind open windows (0 draw calls / `0% GPU` whenever a maximized or fullscreen window covers the desktop) with cached Direct2D occlusion geometry.
  - **`Target Window`:** Focus weather onto a single chosen application window with automatic `.exe`-name reconnect if the app is relaunched, plus multi-monitor selection (`All Displays / Primary / Mon 1..4`).
- **8 Interactive Cozy Pixel-Art Desktop Dioramas + Fine Horizontal Offset**
  - Handcrafted 96×64 pixel-art companions that live strictly on your desktop (behind open windows & system tray), react to your mouse (eye tracking, hover reactions, clicks) and music:
  - **`Campfire`**, **`Winter Cabin`**, **`Rainy Lamp`**, **`Sakura Shrine`**, **`Stargazer`**, **`Midnight Ramen Stall`**, **`Coffee Window`**, and **`Lighthouse`** (plus `Auto Seasonal` mode, `Bottom Left / Center / Right` anchors, **`Offset X` fine positioning slider**, and `2x / 3x / 4x` crisp integer scaling).
- **Adaptive Zero-Lag Audio Sync (`WASAPI Loopback`) + Live VU Meter**
  - Sample-accurate 48 kHz RBJ biquad split-bass engine (`Sub-Bass`, `Punch Kick`, `Upper Bass`, `Snare`) + 1024-point low-latency FFT with dual-horizon adaptive loudness calibration and `Balanced / Bass Focus / Chill` profiles.
  - Desktop-only **28-band Hz Visualizer** (`Equalizer Bars`, `Mirrored Wave`, or `Ambient Edge Glow`) + live 8-bar calibration VU meter inside the Settings Flyout.
- **Interactive Physics, System Tray Safety & Power Polish**
  - **Interactive Rime Frost (`Hoarfrost`), Full-Cursor Silhouette Deflection, Click Shockwave Ripples, and Privacy-Safe Typing Breeze** (zero keyboard hooks, zero keycode reading).
  - **2-Layer System Tray & Taskbar Occlusion:** Weather, snow, visualizer, and dioramas never obscure the Windows Taskbar, System Tray overflow, Quick Settings, Start Menu, or context menus.
  - **Live Weather Mirror (`WinHTTP` + Open-Meteo)** with **inline custom city typing** (click city chip to type any city in the world, or right-click to cycle presets), **Per-App Auto Rules** (`Pause` / `Gentle`), **Global Hotkeys (`Ctrl+Alt+P/M/N/D`)**, **Hide in Screen Share (`WDA_EXCLUDEFROMCAPTURE`)**, **Fullscreen Auto-Pause**, and **Battery Saver**.
  - Clean `%LOCALAPPDATA%\Rime\rime.ini` atomic persistence (zero clutter next to `Rime.exe`) and optional `Start with Windows`.

---

## Quick Start

1. Download **`Rime.exe`** from the [Releases](../../releases/latest) page.
2. Run `Rime.exe` — no installer required, and no config files are created next to the executable.
3. Left-click the **Rime** snowflake icon in the Windows System Tray to open the Fluent Settings Flyout, or right-click for quick actions.
4. All preferences save automatically to `%LOCALAPPDATA%\Rime\rime.ini`.

> **Hotkeys (when enabled):** `Ctrl+Alt+P` Pause/Resume · `Ctrl+Alt+M` Melt & Clear · `Ctrl+Alt+N` Next Atmosphere · `Ctrl+Alt+D` Toggle Desktop Only  
> **Flyout Keys:** `← / →` or `Ctrl+Tab` Switch Tabs · `Esc` Close

---

## Building from Source

Requires **Windows 10/11** + **CMake 3.16+** + **MSVC** or **MinGW-w64 (UCRT / Ninja)**.

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Output binary: `build/Rime.exe`

---

## Architecture

| Module | Responsibility |
| --- | --- |
| `src/overlay.*` | Transparent click-through DirectComposition + D3D11/DXGI flip-model overlay, Per-Monitor V2 DPI, `WDA_EXCLUDEFROMCAPTURE`, hardware Native-Hz QPC waitable-timer pacing |
| `src/window_tracker.*` | `SetWinEventHook` live window tracking, `DWMWA_EXTENDED_FRAME_BOUNDS`, Z-order occlusion spans, System Tray / Quick Settings / Taskbar occluders, fullscreen & foreground app rules |
| `src/weather_engine.*` | Fixed-pool particle/clump/splash simulation, 10 procedural weather engines, 2px snow heightmaps, Rime Frost, Thunderstorm lighting, cached `Desktop Only` occlusion, Hz Visualizer |
| `src/weather_effects.*` | Modular Starfall meteors, phase-continuous Aurora ribbons, Rain glass droplets, Icicles, Settled Leaves/Sakura, Click Ripples, Typing Breeze, Circadian Day-Night Tint |
| `src/desktop_diorama.*` | 8 interactive procedural 96x64 pixel-art desktop dioramas (`Campfire`, `Winter Cabin`, `Rainy Lamp`, `Sakura Shrine`, `Stargazer`, `Ramen Stall`, `Coffee Window`, `Lighthouse`) |
| `src/ambient_sound.*` | Zero-asset pure C++17 WASAPI stereo DSP synthesizer for Rain (+ lightning-synced thunder), Fireplace crackle, and Nordic Wind |
| `src/audio_reactor.*` | Native WASAPI loopback capture, 48 kHz RBJ biquad split-bass filters, 1024-pt Radix-2 FFT, dual-horizon adaptive AGC |
| `src/live_weather.*` | Non-blocking async native `WinHTTP` HTTPS client for Open-Meteo real-time weather mirroring (supports custom UTF-8 cities) |
| `src/tray_ui.*` & `src/i18n.h` | Windows 11 Fluent 2 Light/Dark Acrylic Direct2D + DirectWrite Settings Flyout, Native-Hz spring animation engine, TR/EN localization, inline city input, Pomodoro timer, live VU meter |
| `src/update_checker.h` | On-demand async WinHTTP GitHub Releases version check (zero background network traffic) |
| `src/config.*` | Debounced atomic UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` parser/writer & `HKCU\...\Run` startup helper |

---

## License

MIT License — see [LICENSE](LICENSE).
