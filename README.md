<div align="center">

# Rime `v1.0.0`

**Ultra-lightweight, native Windows desktop weather & atmosphere overlay**  
Pure **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition**

*Zero Electron · Zero WebView2 · Zero Qt · Zero .NET · Zero third-party DLLs — one portable **~495 KB** native executable.*

<br />

<img src="assets/preview.png" alt="Rime v1.0.0 — Native Desktop Weather & Atmosphere Preview" width="100%" />

</div>

---

## Highlights

- **5 Weather & Atmosphere Modes (8 Built-in Presets)**
  - **Snow (`Gentle Snow`, `Heavy Snow`, `Blizzard`):** 3-layer parallax snowflakes, 2D curl-turbulence wind eddies, realistic heightmap snowdrifts on open window edges and the Windows taskbar (with Z-order occlusion, rounded overlap shoulders, avalanche/collapse clumps, and smooth ~1.5s melt).
  - **Rain & Thunderstorm (`Light Rain`, `Heavy Storm`):** Gunn-Kinzer droplet scaling, velocity-aligned streaks, ballistic window-top splashes, and realistic double-pulse distant lightning with wet-window top-rim reflections.
  - **Procedural Botanical Seasons (`Autumn Leaves`, `Sakura`):** 2x2 MSAA supersampled 5-lobed maple leaves, serrated crimson broadleaves, and heart-cleft cherry blossom petals with 3D pitch/roll tumbling physics.
  - **Night Atmosphere (`Night Embers`):** Warm buoyant glowing embers/fireflies drifting upward across your desktop.
- **Signature Feature — Interactive Rime Frost (`Hoarfrost`)**
  - Procedural dendritic ice crystals gently grow in screen corners and exposed idle window corners, cracking when windows move and melting instantly away from cursor warmth.
- **Full-Cursor Silhouette & Window Aerodynamics**
  - Reads the live Windows cursor shape (`GetCursorInfo` + cached `GetIconInfo`) so the entire cursor body deflects falling precipitation, glides stationary snow, carves snowdrifts into flying clumps, and melts corner frost.
  - Dragging windows pushes falling precipitation cleanly around advancing outer edges while leaving interior air and settled/under-window snow undisturbed.
- **Pro Low-Latency Audio Sync + Corner Hz Visualizer (`WASAPI Loopback`)**
  - Sample-accurate 48 kHz biquad split-bass engine (`Sub-Bass 20-62 Hz`, `Punch Kick 62-138 Hz`, `Upper Bass 138-265 Hz`, `Snare`) + 2048-point Radix-2 FFT with dynamic contrast preservation.
  - Instant zero-drag particle impulses, foreground beat-bloom halos, customizable `Audio Gain`, and an optional taskbar-aware 28-band **Hz Spectrum Visualizer** (`Top L` / `Top R` / `Bot L` / `Bot R` / `Off`, `Equalizer Bars` or `Mirrored Wave`, theme-matched colors).
- **Live Weather Mirror (`WinHTTP` + Open-Meteo)**
  - Optional zero-API-key real-world local weather sync (with optional `weather_city=` override in `rime.ini`). Makes zero network requests when disabled.
- **Desktop & Power Polish**
  - **Target Window Mode** (focus weather onto a single chosen application window).
  - **Hide in Screen Share / Capture** (`WDA_EXCLUDEFROMCAPTURE` for Discord, Zoom, Teams, OBS, screenshots).
  - **Fullscreen Auto-Pause & Battery Saver** (true `0% GPU` / `0% CPU` suspension in fullscreen games or Windows Battery Saver; automatic 30 FPS throttle on DC battery).
  - **Native Dark Settings Flyout & System Tray Menu**, clean `%LOCALAPPDATA%\Rime\rime.ini` persistence (atomic writes, zero clutter next to `Rime.exe`), and optional `Start with Windows`.

---

## Quick Start

1. Download **`Rime.exe`** from the [Releases](../../releases/latest) page.
2. Run `Rime.exe` — no installer required, and no config files are created next to the executable.
3. Left-click the **Rime** snowflake icon in the Windows System Tray to open the live Settings Flyout, or right-click for quick actions.
4. All preferences save automatically to `%LOCALAPPDATA%\Rime\rime.ini`.

> **Tip:** To mirror a specific city with **Live Weather**, set `weather_city=Istanbul` (or any city name) in `%LOCALAPPDATA%\Rime\rime.ini`.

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
| `src/overlay.*` | Transparent click-through DirectComposition + D3D11/DXGI flip-model overlay, Per-Monitor V2 DPI, `WDA_EXCLUDEFROMCAPTURE`, waitable-timer pacing |
| `src/window_tracker.*` | `SetWinEventHook` live window tracking, `DWMWA_EXTENDED_FRAME_BOUNDS`, Z-order occlusion spans, fullscreen detection |
| `src/weather_engine.*` | Fixed-pool particle/clump/splash simulation, 2px snow heightmaps, procedural sprites, Rime Frost, Thunderstorm lighting, Hz Visualizer |
| `src/audio_reactor.*` | Native WASAPI loopback capture, 48 kHz RBJ biquad split-bass filters, 2048-pt Radix-2 FFT, adaptive AGC |
| `src/live_weather.*` | Async native `WinHTTP` HTTPS client for Open-Meteo real-time weather mirroring |
| `src/tray_ui.*` | Native dark Direct2D + DirectWrite Settings Flyout and Win32 System Tray menu |
| `src/config.*` | Debounced atomic UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` parser/writer & `HKCU\...\Run` startup helper |

---

## License

MIT License — see [LICENSE](LICENSE).
