<div align="center">

# Rime `v1.3.1`

**Ultra-lightweight, native Windows desktop weather, focus & atmosphere engine**  
Pure **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition**

*Zero Electron · Zero WebView2 · Zero Qt · Zero .NET · Zero third-party DLLs — one portable **~915 KB** native executable.*

<br />

<img src="assets/preview.png" alt="Rime v1.3.1 — Native Desktop Weather & Focus Atmosphere Preview" width="100%" />

</div>

---

## Highlights

- **Dedicated Focus / Pomodoro Studio & Fullscreen Clean-Wallpaper Zen Mode**
  - Dedicated **`Focus`** tab with editorial hairline countdown typography, session progress bar (`1/4`), **`Classic 25/5` · `Deep 50/10` · `Sprint 15/3`** rhythms, soft procedural **Tibetan wind-chime** audio on completion, and optional auto-ambient sound during focus.
  - **One-Click Fullscreen Zen Mode:** Covers the screen with your **actual Windows desktop wallpaper** (loaded cleanly on-demand via WIC and released immediately upon exit) + live Rime weather + optional pixel-art diorama + ultra-clean editorial Pomodoro numerals & discreet SMTC Now Playing track, hiding taskbar and desktop clutter safely without modifying Explorer.
  - Auto-hiding **Ghost Control Dock** (fades out after 2.2s idle, fades in on mouse move) with **`Space`** pause/resume and **`Esc`** instant exit.
- **Desktop-Only Minimal Clock, Live Weather & SMTC Now Playing Widget**
  - Strictly desktop-only editorial floating typography (lives behind open windows and taskbar just like Dioramas & Audio Visualizer) showing live **Clock & Date**, synced **Live Weather**, and **Windows Media (`SMTC`) Now Playing** track & artist from Spotify/YouTube/browsers (0 threads and 0% CPU when disabled).
- **4-Channel Layered Procedural Ambient Soundscape Mixer + Night Crickets (`WASAPI` Real-Time DSP)**
  - Pure C++17 stereo acoustic synthesizer with **zero audio files** and **0% CPU / 0 threads when off or paused**.
  - Choose **`Auto`**, **`Rain`** (+ lightning-synced distant thunder), **`Fire`** (hearth crackle), **`Wind`**, **`Night`** (warm stereo field crickets), or **`Mix`** to blend all 4 channels independently with live sliders (`Rain + Fire + Wind + Night`) + automatic Windows playback device hot-switching.
- **10 Weather & Atmosphere Engines (13 Built-in Presets + 2 Custom Slots + Day/Night Schedule + Auto-Cycle)**
  - **Snow (`Gentle Snow`, `Heavy Snow`, `Blizzard`)**, **Rain & Thunderstorm (`Light Rain`, `Heavy Storm`)**, **Botanical Seasons (`Autumn Leaves`, `Sakura`, `Dandelion`)**, and **Cozy Night Atmospheres (`Night Embers`, `Starfall`, `Aurora Borealis`, `Fireflies`, `Lo-Fi Bokeh`)**.
  - **Automatic Day/Night Schedule:** Automatically switch between your chosen Daytime and Nighttime atmospheres (checked every 30s, 0% idle CPU).
- **8 Interactive Pixel-Art Desktop Dioramas with Weather Cross-Reactions**
  - **`Campfire`**, **`Winter Cabin`**, **`Rainy Lamp`**, **`Sakura Shrine`**, **`Stargazer`**, **`Midnight Ramen Stall`**, **`Coffee Window`**, and **`Lighthouse`** — reacting to mouse hover/clicks, music, **lightning flash illumination**, and **active raindrop glints**.
- **Handcrafted 5-Tab Warm Stone & Obsidian Fluent 2 UI · Bilingual (`EN / TR`) · One-Click Self-Updater**
  - Genuine Windows 11 Acrylic backdrop (`DWMWA_SYSTEMBACKDROP_TYPE`) synced to Windows **Light / Dark / Auto** themes (`AppsUseLightTheme`), warm alabaster/obsidian neutral tokens, `Segoe UI Variable` typography, true **Native Refresh Rate** (`60–360 Hz`) spring motion, keyboard tab navigation (`←/→`, `Ctrl+Tab`, `Esc`), and full **English / Turkish (`Auto / EN / TR`)** localization.
  - **One-Click In-App Self-Updater:** On-demand GitHub Releases check downloads `Rime.exe`, validates its PE signature, and swaps + relaunches cleanly (zero background polling).
- **3 Display Modes, Adaptive Audio Sync & Power Polish**
  - **`Full Desktop`**, **`Desktop Only`** (0 draw calls when a maximized/fullscreen app covers desktop), and auto-reconnecting **`Target Window`** (`.exe` persistence across restarts).
  - Sample-accurate 48 kHz **WASAPI Loopback Audio Sync** + 28-band desktop-only **Hz Visualizer** (`Bars`, `Wave`, `Edge Glow`) + **Rime Frost**, **Icicles**, **Rain Droplets**, **Click Ripples**, **Privacy-Safe Typing Breeze**, **Live Weather (`WinHTTP` + Open-Meteo)** with inline custom city typing, **Per-App Auto Rules**, **Global Hotkeys (`Ctrl+Alt+P/M/N/D`)**, **Hide in Screen Share**, **Fullscreen Auto-Pause**, and **Battery Saver**.
  - Clean `%LOCALAPPDATA%\Rime\rime.ini` atomic persistence (zero clutter next to `Rime.exe`).

---

## Quick Start

1. Download **`Rime.exe`** from the [Releases](../../releases/latest) page.
2. Run `Rime.exe` — no installer required, and no config files are created next to the executable.
3. Left-click the **Rime** snowflake icon in the Windows System Tray to open the 5-tab Fluent Settings Flyout, or right-click for quick actions (including **Fullscreen Zen Pomodoro**).
4. All preferences save automatically to `%LOCALAPPDATA%\Rime\rime.ini`.

> **Hotkeys (when enabled):** `Ctrl+Alt+P` Pause/Resume · `Ctrl+Alt+M` Melt & Clear · `Ctrl+Alt+N` Next Atmosphere · `Ctrl+Alt+D` Toggle Desktop Only  
> **Flyout Keys:** `← / →` or `Ctrl+Tab` Switch Tabs · `Esc` Close  
> **Fullscreen Zen Keys:** `Space` Pause/Resume · `Esc` Exit Zen Mode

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
| `src/overlay.*` | Transparent click-through DirectComposition + D3D11/DXGI flip-model overlay, interactive Zen Fullscreen toggle, Per-Monitor V2 DPI, `WDA_EXCLUDEFROMCAPTURE`, Native-Hz QPC pacing |
| `src/window_tracker.*` | `SetWinEventHook` live window tracking, `DWMWA_EXTENDED_FRAME_BOUNDS`, Z-order occlusion spans, System Tray / Quick Settings / Taskbar occluders, fullscreen & foreground app rules |
| `src/weather_engine.*` | Fixed-pool particle/clump/splash simulation, 10 procedural weather engines, 2px snow heightmaps, Rime Frost, Thunderstorm lighting, cached `Desktop Only` occlusion, Hz Visualizer |
| `src/weather_effects.*` | Modular Starfall meteors, phase-continuous Aurora ribbons, Rain glass droplets, Icicles, Settled Leaves/Sakura, Click Ripples, Typing Breeze, Circadian Day-Night Tint |
| `src/zen_hud.cpp` | On-demand WIC desktop wallpaper loader, desktop-only Minimal Clock/Weather/SMTC widget, Fullscreen Zen Pomodoro HUD & auto-hiding Ghost Control Dock |
| `src/desktop_diorama.*` | 8 interactive procedural 96x64 pixel-art desktop dioramas with mouse, audio, lightning flash & rain cross-reactions |
| `src/ambient_sound.*` | Zero-asset pure C++17 WASAPI stereo DSP synthesizer for 4-channel Rain/Fire/Wind/Crickets mixer, lightning-synced thunder & Pomodoro Tibetan wind chime |
| `src/audio_reactor.*` | Native WASAPI loopback capture, 48 kHz RBJ biquad split-bass filters, 1024-pt Radix-2 FFT, dual-horizon adaptive AGC |
| `src/media_tracker.*` | Zero-dependency dynamically-loaded `combase.dll` Windows SMTC Now Playing reader (0 threads / 0% CPU when off) |
| `src/live_weather.*` | Non-blocking async native `WinHTTP` HTTPS client for Open-Meteo real-time weather mirroring (supports custom UTF-8 cities) |
| `src/tray_ui.*` & `src/i18n.h` | 5-tab Windows 11 Fluent 2 Light/Dark Acrylic Settings Flyout, Focus Studio, layered ambient mixer, TR/EN localization, Native-Hz spring animations |
| `src/update_checker.h` | On-demand async WinHTTP GitHub Releases checker + PE-verified one-click in-app self-updater |
| `src/config.*` | Debounced atomic UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` parser/writer & `HKCU\...\Run` startup helper |

---

## License

MIT License — see [LICENSE](LICENSE).
