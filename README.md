<div align="center">

# Rime

**Ultra-lightweight native Windows 10/11 desktop weather, pixel-art diorama, procedural soundscape & focus sanctuary**  
Built in pure **C++17 · Win32 · Direct3D 11 · Direct2D · DirectWrite · DirectComposition · WASAPI**

<p>
  <img src="assets/badges/platform.svg" alt="Platform: Windows 10 / 11" />
  <img src="assets/badges/cpp.svg" alt="C++17 Native" />
  <img src="assets/badges/binary.svg" alt="Binary: 1.05 MB" />
  <a href="LICENSE"><img src="assets/badges/license.svg" alt="License: MIT" /></a>
  <a href="https://github.com/qu3zel/RIME/releases/latest"><img src="assets/badges/download.svg" alt="Download v1.4.2" /></a>
  <a href="https://qu3zel.github.io/RIME/"><img src="assets/badges/demo.svg" alt="Live Web Demo" /></a>
</p>

<p>
  <strong>English</strong> &nbsp;|&nbsp; <a href="README.tr.md">Türkçe</a>
</p>

<p>
  <a href="https://qu3zel.github.io/RIME/">Live Interactive Demo</a> &nbsp;·&nbsp;
  <a href="https://github.com/qu3zel/RIME/releases/latest">Download</a> &nbsp;·&nbsp;
  <a href="#features">Features</a> &nbsp;·&nbsp;
  <a href="#mood-scenes--rime1-share-codes">Mood Scenes</a> &nbsp;·&nbsp;
  <a href="#keyboard-shortcuts">Shortcuts</a> &nbsp;·&nbsp;
  <a href="#architecture">Architecture</a> &nbsp;·&nbsp;
  <a href="#building-from-source">Build</a> &nbsp;·&nbsp;
  <a href="#faq">FAQ</a>
</p>

<br />

<img src="assets/preview.png" alt="Rime v1.4.2 — Native Windows Desktop Weather, Dioramas & Focus Sanctuary" width="100%" />

</div>

---

## Why Rime?

Most desktop ambience tools bundle an entire Chromium browser, hundreds of megabytes of audio/video loops, and background daemons that drain laptops even while paused. **Rime** is engineered from scratch against native Windows APIs so it behaves like a built-in part of the OS.

| Metric | Typical Electron / WebView App | **Rime (`v1.4.2`)** |
| --- | --- | --- |
| **Executable size** | 90 – 250 MB installer | **~1.05 MB** single portable `.exe` |
| **Third-party DLLs / runtimes** | Node, Chromium, FFmpeg, Qt, .NET | **0** (statically linked native Windows system libs only) |
| **Audio files on disk** | 20 – 150 MB `.mp3` / `.ogg` loops | **0 bytes** (6-channel + 16-SFX real-time C++17 WASAPI DSP) |
| **Idle & paused overhead** | Active renderer & GC cycles | **0% GPU / 0 audio threads** when paused or disabled |
| **Window awareness** | Static wallpaper or flat click-through | **Live `SetWinEventHook` bounds, Z-order occlusion & 2px snow heightmaps** |
| **Privacy & telemetry** | Analytics SDKs & account sync | **Zero telemetry**, zero cloud, atomic local `%LOCALAPPDATA%\Rime\rime.ini` |

> **Try it in your browser first:** The [Interactive Web Demo](https://qu3zel.github.io/RIME/) simulates Rime's draggable window snow physics, corner frost wipe, 10 atmospheres, 8 pixel-art dioramas, 6-channel Web Audio synth, and generates genuine **`RIME1:`** share codes compatible with `Rime.exe`.

---

## Features

### 10 Procedural Weather Engines & 13 Built-In Presets

Every particle, ribbon, splash, droplet, and lightning bolt is generated procedurally in fixed pre-allocated memory pools with Native-Hz (`60–360 Hz`) QPC frame pacing.

| Engine | Built-In Presets | Signature Visual & Physical Behavior |
| --- | --- | --- |
| **Snow** | `Gentle Snow`, `Heavy Snow`, `Blizzard` | Multi-depth flakes, 2px window top/bottom heightmaps, drag clump shedding, cursor snow plow, hanging icicles, thundersnow |
| **Rain** | `Light Rain`, `Heavy Storm` | Slanted rain streaks, micro-splashes on window tops & taskbar, condensation glass droplets, branching lightning & synced thunder |
| **Autumn Leaves** | `Autumn` | Tumbling amber/crimson leaves that settle on window title bars and lift off under gusts, window moves, or cursor sweeps |
| **Sakura** | `Sakura` | Fluttering cherry blossom petals that rest along window ledges and scatter gently on wind or typing pulses |
| **Night Embers** | `Embers` | Rising incandescent hearth sparks drifting upward with organic turbulence and warm flicker |
| **Starfall** | `Starfall` | Diagonal luminous meteors streaking across a subtle twinkling nocturnal starfield |
| **Aurora Borealis** | `Aurora` | Phase-continuous multi-ribbon northern light curtains reacting smoothly to ambient wind and audio beats |
| **Fireflies** | `Fireflies` | Soft wandering summer fireflies with independent organic bioluminescent phase cycles |
| **Dandelion** | `Dandelion` | Weightless drifting seed tufts gliding across wind currents and cursor wakes |
| **Lo-Fi Bokeh** | `Lo-Fi Bokeh` | Soft out-of-focus warm cinematic light circles tailored for late-night study sessions |

---

### Mood Scenes & `RIME1:` Share Codes

Curated **Signature Mood Scenes** switch weather physics, color palette, taskbar diorama, and 6-channel ambient mix in unison with smooth visual and ~1.2s acoustic cross-fades.

Every atmosphere can be exported as a compact 28-byte CRC16-CCITT verified **`RIME1:`** share code (tolerates Discord/Markdown backticks and preserves monitor/hotkey/system preferences). Paste any of the codes below directly into **Scene → Paste** inside `Rime.exe` (or into the [Web Demo](https://qu3zel.github.io/RIME/#share)):

| Mood Scene | Atmosphere | Diorama | Audio Mix | Copyable `RIME1:` Code |
| --- | --- | --- | --- | --- |
| **Alpine Study** | Heavy Snow (`Glacier`) | Winter Cabin | Fire 72% · Wind 36% · Focus 28% | `RIME1:AQACA6w0A0iRQmLkaW3HCn4AuFwAgAMAYAQovw` |
| **Tokyo 2AM** | Light Rain (`Cyber Neon`) | Ramen Stall | Rain 78% · Wind 24% · Fire 14% | `RIME1:AQEDB6xsAm2cR2K0WW3KCobHJD0UgAMAYAAR_g` |
| **Kyoto Spring** | Sakura (`Rose`) | Sakura Shrine | Wind 44% · Night 38% · Fire 8% | `RIME1:AQMEBay-ACyja2LdWW3QCnMAFHBhgAMAYADlYw` |
| **Nordic Aurora** | Aurora (`Wallpaper`) | Stargazer | Wind 56% · Night 28% · Fire 20% | `RIME1:AQYGBqygACOMOGLWWW3CCnMAM49HgAMAYAAjIQ` |
| **Midnight Café** | Lo-Fi Bokeh (`Gold`) | Coffee Window | Fire 54% · Rain 52% · Focus 22% | `RIME1:AQkFCKxaAByHLn-gWW3ICnmFihoAgAMAYAMzpw` |
| **Coastal Storm** | Heavy Storm (`Glacier`) | Lighthouse | Rain 92% · Wind 78% · Ocean 68% | `RIME1:AQECCawABbfP22LWWW3qCpTrAMcAgAMAYKDhGA` |

Two built-in **Custom 1 / Custom 2** user slots also persist complete full-scene configurations while staying backwards-compatible with older `rime.ini` files.

---

### Interactive Desktop Physics, Corner Frost & Touch SFX

- **Real Window Edge Accumulation (`SetWinEventHook` + `DWMWA_EXTENDED_FRAME_BOUNDS`):** Snow piles accumulate along real visible window top and bottom edges, respect Z-order occlusion behind overlapping windows, slide off into falling snow clumps when you drag or resize windows, and stay beneath Windows Taskbar flyouts and Quick Settings.
- **Interactive Rime Wipe & Dendritic Recrystallization:** Sweep your cursor across frosted screen corners (hoarfrost in Snow, condensation mist in Rain) to melt clear trails that organically recrystallize along dendritic ice veins over ~10 seconds (0% extra cost when idle).
- **Hanging Crystal Icicles:** Grow along snow-capped window edges and snap into tumbling ice shards when clicked, swiped, or shaken.
- **Cursor Wind & Typing Breeze:** Moving your cursor plows snow piles and pushes falling particles; privacy-safe Typing Breeze sends gentle upward air ripples from your focused window without logging any keystrokes.
- **Granular Touch SFX Popover (`Effects → ♪ Touch SFX ▾`):** Toggle interactive procedural sound effects individually:
  - **Corner frost wipe** (`FrostBrush` crystalline shimmer, off by default)
  - **Hanging icicle snap** (off by default)
  - **Click ripple chime** (off by default)
  - **Diorama clicks** (on by default)
  - **UI & focus clicks** (on by default)

---

### 8 Interactive 96×64 Pixel-Art Taskbar Dioramas

Each diorama is rendered procedurally in C++17 at crisp nearest-neighbor scaling (`2×`, `3×`, `4×`), freely positioned (`Bottom Left`, `Center`, `Bottom Right` + horizontal offset), and reacts to cursor hover, clicks, audio beats, rain, and lightning flashes:

| Diorama | Scene Highlights |
| --- | --- |
| **Winter Cabin** | Snowy pines, glowing amber hearth window, animated chimney smoke, snowman |
| **Campfire** | Pitch tent silhouette, flickering layered pixel flame, rising sparks, steaming mug |
| **Rainy Lamp** | Warm volumetric streetlamp cone, puddle reflection, shelter cat & park bench |
| **Sakura Shrine** | Vermilion Torii gate, flickering stone lantern, napping cat, drifting pink petals |
| **Stargazer** | Nocturnal hilltop silhouette, brass telescope, camp lantern, twinkling constellations |
| **Ramen Stall** | Midnight yatai cart, swaying red noren curtains, glowing lantern, rising bowl steam |
| **Coffee Window** | Cozy café panes, warm pendant lamp, potted windowsill plant, steaming coffee mug |
| **Lighthouse** | Rocky coastal cliff, sweeping volumetric beam, breaking waves, lightning illumination |

---

### 6-Channel Zero-Asset WASAPI Ambient Soundscape Mixer

Pure C++17 stereo DSP synthesizer running directly on Windows WASAPI — **zero audio assets**, automatic output device hot-switching, and **0 threads / 0% CPU when disabled**:

- **6 Independent Layered Channels:** `Rain` (with lightning-synced distant/near thunder), `Fire` (warm hearth rumble + organic crackle pops), `Wind` (swept resonant gusts), `Night` (stereo field crickets), `Ocean` (surging coastal surf & white foam wash), and `Focus` (warm brown/pink Lo-Fi study noise).
- **Smart External-Audio Ducking:** Detects when Spotify, YouTube, Discord, or games play audio and smoothly applies your chosen mode: **`Keep`** (100%), **`Lower`** (~22%, default), or **`Mute`** (0%).
- **16 Procedural SFX & Tibetan Wind Chime:** Completion bells, frost brush shimmer, icicle snaps, water ripples, and diorama interactions.

---

### Focus Studio 2.0, Fullscreen Zen Mode & Desktop Widget

- **Pomodoro Studio:** `Classic 25/5`, `Deep 50/10`, `Sprint 15/3`, and `Custom` (`5–120m` focus / `1–30m` break) with 100% local daily focus minutes and consecutive-day **streak** persistence in `rime.ini`.
- **Phase-Linked Break Atmosphere:** Optionally shifts to a calm break atmosphere (*Sakura* by day, *Fireflies* at night) during breaks and cleanly restores your focus preset afterward without overwriting your saved config.
- **Fullscreen Clean-Wallpaper Zen Mode:** Covers your display with your actual Windows wallpaper, live weather, optional diorama, editorial timer, **`4-4-4-4` Box Breathing Pacer** halo (`Inhale · Hold · Exhale · Rest`), and an auto-hiding Ghost Control Dock + floating Windows SMTC **`⏮  ⏯  ⏭`** media transport bar.
- **Desktop-Only Minimal Widget (`3 Styles`):** Choose **`Editorial`**, **`Compact`** (frosted glass pill), or **`Minimal`** styling for clock, live weather, and SMTC Now Playing — rendered strictly behind open windows and taskbar.

---

### Native Windows Integration & Safeguards

- **3 Target Modes:** `Full Desktop` (all windows + taskbar), `Desktop Only` (strictly behind open windows), and `Target Window` (pinned to one specific application).
- **5-Tab Fluent 2 Acrylic Tray Flyout:** Syncs automatically with Windows Light/Dark mode (`Warm Alabaster` / `Obsidian Dark`), supports **English & Turkish** (`EN / TR`), Native-Hz spring animations, and keyboard tab switching.
- **28-Band WASAPI Loopback Audio Sync:** 48 kHz RBJ biquad split-bass filters + 1024-pt Radix-2 FFT + adaptive AGC driving `Bars`, `Wave`, or `Edge Glow` visualizers and audio-reactive sky pulses.
- **Wallpaper Adaptive Palette (`Wall`):** On-demand WIC hue-bucketed vibrancy sampler extracts your desktop wallpaper's dominant accent color on `SPI_SETDESKWALLPAPER` while retaining **0 bytes** of bitmap RAM.
- **Live Weather Mirroring:** Non-blocking async WinHTTP client using Open-Meteo (zero API key, supports UTF-8 international cities like `İstanbul`, `Zürich`, `Tokyo`).
- **Practical Daily Safeguards:** `Hide in Screen Share` (`WDA_EXCLUDEFROMCAPTURE`), `Fullscreen Auto-Pause` for games/videos, `Per-App Rules` (Pause / Gentle), `Day/Night Schedule`, `Battery Saver`, GPU device-lost & sleep/wake recovery, and PE-verified One-Click Self-Updater.

---

## Quick Start

1. Download **`Rime.exe`** from the [Latest Release](https://github.com/qu3zel/RIME/releases/latest).
2. Double-click `Rime.exe` — no installer required, and no files are created next to the executable.
3. Left-click the **Rime** snowflake icon in the Windows System Tray to open the 5-tab Fluent 2 Settings Flyout, or right-click for quick controls.
4. All settings and local focus stats are saved atomically to `%LOCALAPPDATA%\Rime\rime.ini`.

> **Windows SmartScreen Note:** Because Rime is a free, unsigned open-source portable binary, Windows Defender SmartScreen may show *"Windows protected your PC"* on first launch. Click **More info → Run anyway**, or build from source in 3 commands below.

<details>
<summary><strong>Verify <code>v1.4.2</code> Rime.exe SHA-256 checksum</strong></summary>

```powershell
Get-FileHash .\Rime.exe -Algorithm SHA256
```

Expected `v1.4.2` SHA-256:
```text
F94F4B17F6C107F0A1B9CA3D91F415FD56A65673536FD20F4880B02584E1B8B0
```

</details>

---

## Keyboard Shortcuts

| Context | Shortcut | Action |
| --- | --- | --- |
| **Global** *(optional)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>P</kbd> | Pause or resume simulation |
| **Global** *(optional)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>M</kbd> | Melt snow piles & clear surfaces |
| **Global** *(optional)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>N</kbd> | Cycle to next atmosphere preset |
| **Global** *(optional)* | <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>D</kbd> | Toggle Desktop Only mode |
| **Settings Flyout** | <kbd>←</kbd> / <kbd>→</kbd> or <kbd>Ctrl</kbd> + <kbd>Tab</kbd> | Switch between the 5 tabs |
| **Settings Flyout** | <kbd>Esc</kbd> | Close flyout |
| **Fullscreen Zen** | <kbd>Space</kbd> | Pause or resume Pomodoro timer |
| **Fullscreen Zen** | <kbd>Esc</kbd> | Exit Fullscreen Zen mode |

---

## Architecture

```mermaid
flowchart LR
    Main["main.cpp<br/>QPC Loop · App Controller"] --> Tracker["WindowTracker<br/>SetWinEventHook · DWM"]
    Main --> Engine["WeatherEngine<br/>10 Engines · 2px Heightmaps"]
    Main --> Diorama["DesktopDiorama<br/>8 × 96×64 Pixel Scenes"]
    Main --> Zen["ZenHUD<br/>Widget · Pomodoro · Wallpaper"]
    Main --> Audio["AmbientSoundEngine<br/>6-ch WASAPI DSP + 16 SFX"]
    Main --> Reactor["AudioReactor<br/>WASAPI Loopback · 1024-pt FFT"]
    Main --> Media["MediaTracker<br/>Dynamic SMTC · combase.dll"]
    Main --> LiveWx["LiveWeatherClient<br/>WinHTTP · Open-Meteo"]
    Main --> Tray["TrayUI & i18n<br/>5-Tab Fluent 2 Acrylic"]
    Engine --> Overlay["Overlay<br/>DirectComposition · D3D11 · D2D"]
    Diorama --> Overlay
    Zen --> Overlay
    Main --> Config["ConfigManager & SceneCodec<br/>Atomic rime.ini · RIME1:"]
```

| Module | Windows API Stack | Responsibility |
| --- | --- | --- |
| `src/overlay.*` | D3D11 · DXGI · DComp | Click-through flip-model surface, interactive Zen toggle, GPU device-lost & sleep/wake recovery, Per-Monitor V2 DPI, `WDA_EXCLUDEFROMCAPTURE`, Native-Hz pacing |
| `src/window_tracker.*` | `SetWinEventHook` · DWM | Live extended frame bounds, Z-order occlusion spans, System Tray / Quick Settings / Taskbar occluders, fullscreen & foreground app rules |
| `src/weather_engine.*` | Direct2D 1.1 | Fixed-pool simulation, 10 weather engines, 2px snow heightmaps, dendritic corner frost wipe, smooth cross-fades, cached Desktop-Only occlusion, 28-band visualizer |
| `src/weather_effects.*` | Direct2D 1.1 | Starfall meteors, phase-continuous Aurora ribbons, Rain glass droplets, Icicles, Settled Leaves/Sakura, Click Ripples, Typing Breeze, Circadian Day-Night tint |
| `src/zen_hud.cpp` | WIC · DirectWrite | On-demand desktop wallpaper loader, 3-style desktop-only widget, Fullscreen Zen Pomodoro HUD, Break Box-Breathing Pacer & Ghost Control Dock + SMTC bar |
| `src/wallpaper_palette.*` | WIC | Zero-retained-RAM wallpaper path & HSV vibrancy accent color extractor with change-signature caching |
| `src/scene_codec.*` | CRC16-CCITT | 6 curated Mood Scenes & canonical URL-safe Base64 `RIME1:` share code encoder/decoder |
| `src/desktop_diorama.*` | Direct2D 1.1 | 8 interactive procedural 96×64 pixel-art taskbar dioramas reacting to cursor, clicks, audio, rain & lightning |
| `src/ambient_sound.*` | WASAPI | Pure C++17 stereo DSP synthesizer for 6-channel Rain/Fire/Wind/Night/Ocean/Focus mixer, thunder, Tibetan chime & 16 SFX |
| `src/audio_reactor.*` | WASAPI Loopback | 48 kHz RBJ biquad split-bass filters, 1024-pt Radix-2 FFT & dual-horizon adaptive AGC |
| `src/media_tracker.*` | `combase.dll` (dynamic) | Zero-dependency Windows SMTC Now Playing reader & universal OS media transport controls |
| `src/live_weather.*` | WinHTTP | Non-blocking async Open-Meteo HTTPS weather mirroring with UTF-8 / `\uXXXX` international city decoding |
| `src/tray_ui.*` & `i18n.h` | D2D · DWrite · DWM | 5-tab Fluent 2 Light/Dark Acrylic Settings Flyout, Mood Scenes & Share bar, Focus Studio 2.0, EN/TR localization |
| `src/update_checker.h` | WinHTTP · PE | On-demand async GitHub Releases checker & PE-header verified one-click self-updater |
| `src/config.*` | Win32 File · Registry | Debounced atomic `.tmp` UTF-8 `%LOCALAPPDATA%\Rime\rime.ini` persistence, local focus stats & `HKCU\...\Run` startup |
| `tests/rime_tests.cpp` | CTest | Automated headless C++17 test suite (**278/278** passing checks) |

---

## Building from Source

Requires **Windows 10/11**, **CMake 3.16+**, and either **MSVC (Visual Studio 2022)** or **MinGW-w64 (UCRT + Ninja)**.

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

- Portable application binary: `build/Rime.exe`
- Automated test binary: `build/RimeTests.exe`

<details>
<summary><strong>What the 278 automated C++17 checks verify</strong></summary>

- Round-trip encoding/decoding & CRC16-CCITT verification across all 6 Mood Scenes (`RIME1:` canonical Base64 strictness, Discord backtick tolerance, malformed payload rejection).
- Full `ConfigManager` round-trip persistence + backwards compatibility with legacy `v1.3` / `v1.4.0` `rime.ini` files.
- Civil date calendar validation (leap years, year boundaries, impossible date rejection) & Focus streak rollover logic.
- Real-time DSP safety across `44.1 kHz`, `48 kHz`, and `96 kHz` for all ambient channels and all 16 procedural SFX voices (zero NaN/Inf, strictly bounded within `[-1, +1]`).
- Multi-monitor negative-coordinate `SpanList` occlusion geometry, `UpdateChecker` SemVer parsing, self-update command-line safety, and PE executable signature validation.

</details>

---

## Configuration, Privacy & Uninstall

- **Settings location:** `%LOCALAPPDATA%\Rime\rime.ini` (written atomically via a temporary sibling file so crashes or power loss never corrupt settings).
- **Network usage:** Zero background network calls by default. Network access happens **only** if you explicitly enable **Live Weather** (Open-Meteo HTTPS) or click **Check for Updates** (GitHub Releases HTTPS).
- **Clean uninstall:** Close Rime from the system tray, disable *Start with Windows* if enabled, and delete `Rime.exe` (plus optionally `%LOCALAPPDATA%\Rime`). Zero registry clutter or leftover services.

---

## FAQ

<details>
<summary><strong>Does Rime affect gaming FPS or fullscreen video playback?</strong></summary>

No. **Fullscreen Auto-Pause** is enabled by default — whenever a borderless or exclusive fullscreen game or video is detected, Rime suspends rendering cleanly (`0% GPU`) and resumes automatically when you return to the desktop. You can also add specific apps to **Per-App Rules** (`Pause` or `Gentle`).

</details>

<details>
<summary><strong>How do I upgrade from v1.4.1 to v1.4.2?</strong></summary>

`v1.4.1` contained a `cmd.exe /c` loop variable bug (`%%i`) in its in-app self-updater that has been fixed in `v1.4.2`. Please download `Rime.exe` directly from the [v1.4.2 Release](https://github.com/qu3zel/RIME/releases/tag/v1.4.2) once — all future updates from `v1.4.2` onward work with one click inside the app.

</details>

<details>
<summary><strong>Can I hide Rime during Discord / OBS / Teams screen sharing?</strong></summary>

Yes. Enable **Hide in Screen Share** inside **System** tab — Rime applies Windows `WDA_EXCLUDEFROMCAPTURE` to the overlay window so only you see the atmosphere on your monitor while recordings and calls stay completely clean.

</details>

<details>
<summary><strong>Does Rime support multiple monitors with mixed DPI scaling?</strong></summary>

Yes. Rime runs `Per-Monitor V2 DPI` aware, supports negative secondary monitor coordinates, and lets you target all monitors or pin the atmosphere to a single display.

</details>

---

## License

Released under the **MIT License** — see [LICENSE](LICENSE) for details.
