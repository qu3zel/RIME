<div align="center">

# Rime `v1.1.0`

**Ultra-lightweight, native Windows desktop weather & atmosphere overlay**  
Pure **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition**

*Zero Electron · Zero WebView2 · Zero Qt · Zero .NET · Zero third-party DLLs — one portable **~760 KB** native executable.*

<br />

<img src="assets/preview.png" alt="Rime v1.1.0 — Native Desktop Weather & Atmosphere Preview" width="100%" />

</div>

---

## Highlights

- **7 Weather & Atmosphere Modes (10 Built-in Presets + 2 Custom Slots + Auto-Cycle)**
  - **Snow (`Gentle Snow`, `Heavy Snow`, `Blizzard`):** 3-layer parallax snowflakes, 2D curl-turbulence wind eddies, realistic heightmap snowdrifts on open window edges and the Windows taskbar (with Z-order occlusion, hanging crystal icicles, avalanche/collapse clumps, and smooth ~1.5s melt).
  - **Rain & Thunderstorm (`Light Rain`, `Heavy Storm`):** Gunn-Kinzer droplet scaling, velocity-aligned streaks, stick-slip window glass droplets, ballistic window-top splashes, and realistic double-pulse distant lightning with wet-window top-rim reflections.
  - **Procedural Botanical Seasons (`Autumn Leaves`, `Sakura`):** 2x2 MSAA supersampled 5-lobed maple leaves, serrated crimson broadleaves, and heart-cleft cherry blossom petals with 3D pitch/roll tumbling physics and organic edge settling.
  - **Night & Sky Atmospheres (`Night Embers`, `Starfall`, `Aurora Borealis`):** Buoyant rising embers/fireflies, shooting-star meteors, and 3-curtain smooth phase-continuous Northern Lights.
  - **Auto-Cycle Atmosphere & One-Click Reset:** Optionally crossfade automatically between atmospheres every 10 minutes, or save/recall 2 personal Custom Preset slots.
- **Redesigned Windows 11 Fluent 2 / Acrylic Interface & True Native-Hz Motion**
  - Genuine Windows 11 Acrylic backdrop (`DWMWA_SYSTEMBACKDROP_TYPE`), native `Segoe UI Variable` typography, weather-adaptive accent colors, living Hero Atmosphere card, draggable panel, and 4 spacious tabs (`Weather | Effects | Scene | System`).
  - Hardware-detected **Native Refresh Rate** (`DwmGetCompositionTimingInfo`, 60 / 120 / 144 / 165 / 240 / 360 Hz) drives phase-locked frame pacing, spring-animated UI controls, and silky smooth weather parameter transitions.
- **3 Display Modes — Including `Desktop Only` (Wallpaper Mode)**
  - **`Full Desktop`:** Weather interacts with open windows and the desktop.
  - **`Desktop Only`:** Effects render strictly on bare desktop space behind open windows (0 draw calls / `0% GPU` whenever a maximized or fullscreen window covers the desktop) with cached Direct2D occlusion geometry.
  - **`Target Window`:** Focus weather onto a single chosen application window, plus multi-monitor selection (`All Displays / Primary / Mon 1..4`).
- **6 Interactive Cozy Pixel-Art Desktop Dioramas**
  - Handcrafted pixel-art companions that live strictly on your desktop (behind open windows & system tray), react to your mouse (eye tracking, hover reactions, clicks) and music:
  - **`Campfire`**, **`Winter Cabin`**, **`Rainy Lamp`**, **`Sakura Shrine`**, **`Stargazer`**, and **`Midnight Ramen Stall`** (plus `Auto Seasonal` mode, `Bottom Left / Center / Right` placement, and `2x / 3x / 4x` crisp integer scaling).
- **Adaptive Zero-Lag Audio Sync (`WASAPI Loopback`) + Live VU Meter**
  - Sample-accurate 48 kHz RBJ biquad split-bass engine (`Sub-Bass`, `Punch Kick`, `Upper Bass`, `Snare`) + 1024-point low-latency FFT with dual-horizon adaptive loudness calibration (works identically from 5% quiet lo-fi to 100% EDM) and `Balanced / Bass Focus / Chill` profiles.
  - Desktop-only **28-band Hz Visualizer** (`Equalizer Bars`, `Mirrored Wave`, or `Ambient Edge Glow`) + live 8-bar calibration VU meter inside the Settings Flyout.
- **Interactive Physics, System Tray Safety & Power Polish**
  - **Interactive Rime Frost (`Hoarfrost`), Full-Cursor Silhouette Deflection, Click Shockwave Ripples, and Privacy-Safe Typing Breeze** (zero keyboard hooks, zero keycode reading).
  - **2-Layer System Tray & Taskbar Occlusion:** Weather, snow, visualizer, and dioramas never obscure the Windows Taskbar, System Tray overflow, Quick Settings, Start Menu, or context menus.
  - **Live Weather Mirror (`WinHTTP` + Open-Meteo)** with inline city picker (`Auto IP | Istanbul | Ankara | Izmir | London | Tokyo | New York`), **Per-App Auto Rules** (`Pause` / `Gentle`), **Global Hotkeys (`Ctrl+Alt+P/M/N/D`)**, **Hide in Screen Share (`WDA_EXCLUDEFROMCAPTURE`)**, **Fullscreen Auto-Pause**, and **Battery Saver**.
  - Clean `%LOCALAPPDATA%\Rime\rime.ini` atomic persistence (zero clutter next to `Rime.exe`) and optional `Start with Windows`.

---

## Quick Start

1. Download **`Rime.exe`** from the [Releases](../../releases/latest) page.
2. Run `Rime.exe` — no installer required, and no config files are created next to the executable.
3. Left-click the **Rime** snowflake icon in the Windows System Tray to open the Fluent Settings Flyout, or right-click for quick actions.
4. All preferences save automatically to `%LOCALAPPDATA%\Rime\rime.ini`.

> **Hotkeys (when enabled):** `Ctrl+Alt+P` Pause/Resume · `Ctrl+Alt+M` Melt & Clear · `Ctrl+Alt+N` Next Atmosphere · `Ctrl+Alt+D` Toggle Desktop Only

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
| `src/weather_engine.*` | Fixed-pool particle/clump/splash simulation, 2px snow heightmaps, procedural sprites, Rime Frost, Thunderstorm lighting, cached `Desktop Only` occlusion, Hz Visualizer |
| `src/weather_effects.*` | Modular Starfall meteors, phase-continuous Aurora ribbons, Rain glass droplets, Icicles, Settled Leaves/Sakura, Click Ripples, Typing Breeze, Circadian Day-Night Tint |
| `src/desktop_diorama.*` | 6 interactive procedural 96x64 pixel-art desktop dioramas (`Campfire`, `Winter Cabin`, `Rainy Lamp`, `Sakura Shrine`, `Stargazer`, `Ramen Stall`) |
| `src/audio_reactor.*` | Native WASAPI loopback capture, 48 kHz RBJ biquad split-bass filters, 1024-pt Radix-2 FFT, dual-horizon adaptive AGC |
| `src/live_weather.*` | Non-blocking async native `WinHTTP` HTTPS client for Open-Meteo real-time weather mirroring |
| `src/tray_ui.*` | Windows 11 Fluent 2 / Acrylic Direct2D + DirectWrite Settings Flyout, Native-Hz spring animation engine, live VU meter, Win32 System Tray menu & dynamic tooltip |
| `src/config.*` | Debounced atomic UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` parser/writer & `HKCU\...\Run` startup helper |

---

## License

MIT License — see [LICENSE](LICENSE).
