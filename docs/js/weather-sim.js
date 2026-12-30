// Full 1:1 HTML5 Canvas Windows 11 desktop simulator mirroring Rime.exe features:
// - Draggable & resizable windows with Z-order occlusion spans
// - Top-edge & Bottom-edge 2px snow heightmaps, drag avalanche tilt, clump shedding & cursor snow brushing
// - Target Modes: Desktop Wide / Single Window / Desktop Only (strictly behind windows)
// - Hanging icicles (click or fast cursor swipe to snap into tumbling ice shards)
// - Settled Leaves & Sakura petals resting on window title bars (blown off by cursor, drag, or gusts)
// - Interactive Corner Rime Frost & Rain Mist wipe with dendritic crystal vein regrowth
// - Click Ripples & Typing Breeze (keyboard typing sends breeze pulse from active code window)
// - 28-band Audio-Reactive Visualizer (Bars / Wave / EdgeGlow) + storm audio sky glow
// - Desktop-Only 3-style Clock, Live Weather & SMTC Now Playing widget strictly behind open windows
// - Circadian Day/Night tint, 8 interactive taskbar pixel dioramas (Left/Center/Right)
// - Fullscreen Zen Focus mode with 4-4-4-4 Box Breathing Pacer + auto-hiding Ghost Dock & SMTC bar

import { PixelDioramaRenderer } from './dioramas.js';

const BIN_W = 4;
const TASKBAR_H = 38;

const TRACKS = [
  { title: 'Luv(sic) pt3', artist: 'Nujabes · Shing02' },
  { title: 'Snowfall over Sapporo', artist: 'Haruka Nakamura' },
  { title: 'Midnight Study Tape', artist: 'Rime Lo-Fi Radio' }
];

function clamp(v, lo, hi) {
  return Math.max(lo, Math.min(hi, v));
}

export class RimeDesktopSim {
  constructor(canvas, dsp, callbacks = {}) {
    this.canvas = canvas;
    this.ctx = canvas.getContext('2d');
    this.dsp = dsp;
    this.callbacks = callbacks;
    this.diorama = new PixelDioramaRenderer();

    this.w = 960;
    this.h = 560;
    this.dpr = Math.min(window.devicePixelRatio || 1, 2);

    this.state = null;
    this.lang = 'en';
    this.zenMode = false;
    this.paused = false;

    this.pomodoro = {
      running: false,
      phase: 'focus',
      remainingSec: 25 * 60,
      totalSec: 25 * 60,
      completed: 1
    };

    // SMTC simulated media state (for desktop widget & Zen floating bar)
    this.media = {
      trackIdx: 0,
      playing: true
    };
    this.zenDockAlpha = 0;
    this.zenHitAreas = {};

    // Draggable + resizable simulated Windows 11 app windows
    this.windows = [
      {
        id: 'code',
        x: 68, y: 122, w: 368, h: 248,
        minW: 250, minH: 165,
        snow: [],
        bottomSnow: [],
        icicles: [],
        typedChars: ''
      },
      {
        id: 'notes',
        x: 472, y: 186, w: 248, h: 182,
        minW: 195, minH: 140,
        snow: [],
        bottomSnow: [],
        icicles: []
      }
    ];
    this.floorSnow = [];
    this.dragState = null;   // { mode: 'move' | 'resize', win, ... }
    this.trayIconRect = null;

    // Physics & effect pools
    this.particles = [];
    this.clumps = [];
    this.splashes = [];
    this.ripples = [];
    this.droplets = [];
    this.meteors = [];
    this.icicleShards = [];
    this.settledLeaves = []; // { winId, relX, relY, kind, angle, size, hue }
    this.breezeWaves = [];   // { x, y, r, maxR, alpha }
    this.frostWipes = [];
    this.dioramaBounds = null;

    // Audio-reactive 28-band spectrum
    this.audioBands = new Float32Array(28);
    this.audioPulse = 0;

    // Lightning state
    this.lightningFlash = 0;
    this.lightningBolts = [];
    this.lightningCooldown = 4.2;

    // Cursor tracking with velocity wake
    this.cursor = { x: -999, y: -999, prevX: -999, prevY: -999, vx: 0, vy: 0, speed: 0, inside: false };
    this.time = 0;
    this.lastFrame = 0;
    this.rafId = 0;
    this.reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    this.fpsSmoothed = 60;

    // Background starfield
    this.bgStars = Array.from({ length: 64 }, (_, i) => ({
      nx: ((i * 73 + 19) % 100) / 100,
      ny: ((i * 41 + 7) % 58) / 100,
      r: (i % 3 === 0) ? 1.35 : 0.85,
      phase: i * 0.9
    }));

    this.frostCanvas = document.createElement('canvas');
    this.frostCtx = this.frostCanvas.getContext('2d');

    this._bindEvents();
    this.resize();
  }

  resize() {
    const rect = this.canvas.getBoundingClientRect();
    if (!rect.width || !rect.height) return;
    this.w = Math.round(rect.width);
    this.h = Math.round(rect.height);
    this.dpr = Math.min(window.devicePixelRatio || 1, 2);
    this.canvas.width = Math.round(this.w * this.dpr);
    this.canvas.height = Math.round(this.h * this.dpr);
    this.frostCanvas.width = this.w;
    this.frostCanvas.height = this.h;

    const scaleX = this.w / 960;
    const scaleY = this.h / 560;
    if (this.w < 640) {
      this.windows[0].w = Math.min(316, this.w - 40);
      this.windows[0].h = 198;
      this.windows[0].x = Math.round((this.w - this.windows[0].w) * 0.5);
      this.windows[0].y = 122;
      this.windows[1].w = Math.min(226, this.w - 56);
      this.windows[1].h = 152;
      this.windows[1].x = Math.round(this.w - this.windows[1].w - 18);
      this.windows[1].y = Math.max(236, this.h - TASKBAR_H - 180);
    } else {
      this.windows[0].w = Math.round(clamp(368 * scaleX, 275, 395));
      this.windows[0].h = Math.round(clamp(246 * scaleY, 198, 260));
      this.windows[0].x = Math.round(clamp(this.windows[0].x, 20, this.w - this.windows[0].w - 20));
      this.windows[0].y = Math.round(clamp(this.windows[0].y, 72, this.h - TASKBAR_H - this.windows[0].h - 32));

      this.windows[1].w = Math.round(clamp(248 * scaleX, 205, 268));
      this.windows[1].h = Math.round(clamp(178 * scaleY, 148, 192));
      this.windows[1].x = Math.round(clamp(this.windows[1].x, 20, this.w - this.windows[1].w - 20));
      this.windows[1].y = Math.round(clamp(this.windows[1].y, 72, this.h - TASKBAR_H - this.windows[1].h - 32));
    }

    this._initSnowSurfaces(true);
    this._seedDroplets();
  }

  _rebuildWindowSnow(win, seedInitial) {
    const cols = Math.max(8, Math.ceil(win.w / BIN_W));
    const oldTop = win.snow;
    const oldBot = win.bottomSnow;
    win.snow = new Float32Array(cols);
    win.bottomSnow = new Float32Array(cols);
    for (let i = 0; i < cols; i++) {
      if (oldTop.length && i < oldTop.length) {
        win.snow[i] = oldTop[i];
      } else if (seedInitial) {
        const edgeFade = Math.sin((i / (cols - 1)) * Math.PI);
        const lump = Math.sin(i * 0.16 + win.x) * 1.9 + Math.cos(i * 0.37) * 0.9;
        win.snow[i] = clamp((7.4 + lump) * Math.pow(edgeFade, 0.35), 0, 13.0);
      }
      if (oldBot.length && i < oldBot.length) {
        win.bottomSnow[i] = oldBot[i];
      } else if (seedInitial) {
        const edgeFade = Math.sin((i / (cols - 1)) * Math.PI);
        win.bottomSnow[i] = clamp((3.2 + Math.sin(i * 0.22) * 0.8) * Math.pow(edgeFade, 0.45), 0, 6.0);
      }
    }
    const icicleCount = Math.floor(win.w / 32);
    win.icicles = Array.from({ length: icicleCount }, (_, idx) => ({
      relX: 18 + idx * 30 + ((idx * 17) % 11),
      len: 10 + ((idx * 29 + 7) % 16),
      targetLen: 12 + ((idx * 23 + 5) % 15),
      w: 3.4 + (idx % 3) * 0.85,
      snapped: false
    }));
  }

  _initSnowSurfaces(seedInitial = false) {
    const floorCols = Math.max(8, Math.ceil(this.w / BIN_W));
    const oldFloor = this.floorSnow;
    this.floorSnow = new Float32Array(floorCols);
    for (let i = 0; i < floorCols; i++) {
      if (oldFloor.length && i < oldFloor.length) {
        this.floorSnow[i] = oldFloor[i];
      } else if (seedInitial) {
        const wave = Math.sin(i * 0.08) * 2.3 + Math.cos(i * 0.21) * 1.1;
        this.floorSnow[i] = clamp(4.6 + wave, 1.5, 9.5);
      }
    }
    for (const win of this.windows) {
      this._rebuildWindowSnow(win, seedInitial);
    }
  }

  _seedDroplets() {
    this.droplets = Array.from({ length: 56 }, () => ({
      x: Math.random() * this.w,
      y: Math.random() * (this.h - TASKBAR_H),
      r: 1.4 + Math.random() * 2.5,
      vy: 0,
      wait: Math.random() * 3.5,
      trailLen: 0
    }));
  }

  setState(nextState) {
    const prevKind = this.state ? this.state.kind : -1;
    this.state = { ...nextState };
    if (prevKind !== this.state.kind) {
      this._repopulateParticles();
      this.settledLeaves.length = 0;
      if (this.state.kind === 0) {
        this._initSnowSurfaces(true);
      }
    } else {
      this._syncParticleCount();
    }
  }

  setLang(lang) {
    this.lang = lang;
  }

  setZenMode(enabled) {
    this.zenMode = !!enabled;
  }

  setPaused(p) {
    this.paused = !!p;
  }

  triggerTypingBreeze(char = '') {
    if (!this.state || !this.state.typingBreeze || this.zenMode || this.state.targetMode === 2) return;
    const targetWin = this.state.targetMode === 1
      ? this.windows[this.windows.length - 1]
      : (this.windows.find((w) => w.id === 'code') || this.windows[this.windows.length - 1]);
    if (!targetWin) return;

    if (char && targetWin.id === 'code') {
      if (char === 'Backspace') {
        targetWin.typedChars = targetWin.typedChars.slice(0, -1);
      } else if (char.length === 1 && targetWin.typedChars.length < 22) {
        targetWin.typedChars += char;
      }
    }

    const cx = targetWin.x + targetWin.w * 0.5;
    const cy = targetWin.y + targetWin.h * 0.35;
    this.breezeWaves.push({ x: cx, y: cy, r: 18, maxR: 165, alpha: 0.45 });
    if (this.breezeWaves.length > 5) this.breezeWaves.shift();

    // Push nearby airborne particles outward gently
    for (const p of this.particles) {
      const dx = p.x - cx;
      const dy = p.y - cy;
      const d2 = dx * dx + dy * dy;
      if (d2 < 32000 && d2 > 4) {
        const d = Math.sqrt(d2);
        const f = (1 - d / 179) * 16;
        p.x += (dx / d) * f;
        p.y -= 5 + f * 0.45;
      }
    }
    // Blow a few settled leaves from this window
    this._releaseWindowLeaves(targetWin, 0.35, 0, -24);
  }

  triggerCelebrationBurst() {
    const cx = this.w * 0.5;
    const cy = (this.h - TASKBAR_H) * 0.48;
    for (let i = 0; i < 3; i++) {
      this.ripples.push({ x: cx, y: cy, r: 10 + i * 16, maxR: 145 + i * 24, alpha: 0.85 - i * 0.15 });
    }
    for (let i = 0; i < 24; i++) {
      const a = (i / 24) * Math.PI * 2;
      const sp = 75 + Math.random() * 90;
      this.clumps.push({
        x: cx, y: cy,
        vx: Math.cos(a) * sp,
        vy: Math.sin(a) * sp - 35,
        r: 2.2 + Math.random() * 2.2,
        alpha: 0.95
      });
    }
    if (this.dsp) this.dsp.playChime(false);
  }

  meltSnow() {
    for (const win of this.windows) {
      this._shedWindowSnow(win, 0.9, 0, 22);
      win.snow.fill(0);
      win.bottomSnow.fill(0);
      for (const ic of win.icicles) {
        if (!ic.snapped) {
          this._spawnIcicleShards(win.x + ic.relX, win.y + win.h, ic.len);
          ic.snapped = true;
          ic.len = 0;
        }
      }
    }
    this.floorSnow.fill(0);
    this.settledLeaves.length = 0;
  }

  triggerLightning() {
    this.lightningFlash = 0.98;
    this.lightningBolts = [];
    const startX = this.w * (0.20 + Math.random() * 0.60);
    const segs = [];
    let x = startX;
    let y = 0;
    const targetY = this.h * (0.58 + Math.random() * 0.26);
    while (y < targetY) {
      const nx = x + (Math.random() - 0.5) * 46;
      const ny = y + 18 + Math.random() * 26;
      segs.push({ x1: x, y1: y, x2: nx, y2: ny, w: 2.4 });
      if (Math.random() < 0.30) {
        let bx = nx, by = ny;
        for (let k = 0; k < 3; k++) {
          const bnx = bx + (Math.random() - 0.5) * 38;
          const bny = by + 15 + Math.random() * 19;
          segs.push({ x1: bx, y1: by, x2: bnx, y2: bny, w: 1.1 });
          bx = bnx;
          by = bny;
        }
      }
      x = nx;
      y = ny;
    }
    this.lightningBolts = segs;
    this.lightningCooldown = 4.0 + Math.random() * 5.0;
    if (this.dsp) this.dsp.playThunder();
  }

  _targetParticleCount() {
    if (!this.state) return 200;
    const base = Math.round((this.state.particleCount / 1500) * 300) + 45;
    const k = this.state.kind;
    if (k === 9) return clamp(Math.round(base * 0.25), 18, 54);
    if (k === 7) return clamp(Math.round(base * 0.36), 24, 72);
    if (k === 6) return clamp(Math.round(base * 0.45), 36, 98);
    if (k === 8) return clamp(Math.round(base * 0.40), 26, 76);
    if (k === 2 || k === 3) return clamp(Math.round(base * 0.48), 34, 118);
    return clamp(base, 48, 340);
  }

  _spawnParticle(randomY = false) {
    const k = this.state ? this.state.kind : 0;
    const depth = 0.45 + Math.random() * 0.78;
    const isEmber = (k === 4);
    const x = Math.random() * (this.w + 160) - 80;
    const y = randomY
      ? Math.random() * (this.h - TASKBAR_H)
      : (isEmber ? this.h - TASKBAR_H + Math.random() * 24 : -12 - Math.random() * 60);

    return {
      x, y,
      vx: (Math.random() - 0.5) * 18,
      vy: isEmber ? -(28 + Math.random() * 55) * depth : (36 + Math.random() * 52) * depth,
      size: (1.5 + Math.random() * 2.6) * depth,
      depth,
      phase: Math.random() * Math.PI * 2,
      spin: (Math.random() - 0.5) * 3.4,
      angle: Math.random() * Math.PI * 2,
      hueShift: Math.random()
    };
  }

  _repopulateParticles() {
    const n = this._targetParticleCount();
    this.particles = Array.from({ length: n }, () => this._spawnParticle(true));
  }

  _syncParticleCount() {
    const n = this._targetParticleCount();
    while (this.particles.length < n) this.particles.push(this._spawnParticle(true));
    if (this.particles.length > n) this.particles.length = n;
  }

  _shedWindowSnow(win, fraction, inheritVx, inheritVy) {
    for (let i = 0; i < win.snow.length; i += 2) {
      const h = win.snow[i];
      if (h > 1.0 && Math.random() < fraction) {
        const drop = h * (0.42 + Math.random() * 0.48);
        win.snow[i] = Math.max(0, h - drop);
        this.clumps.push({
          x: win.x + i * BIN_W,
          y: win.y - h * 0.45,
          vx: inheritVx * 0.42 + (Math.random() - 0.5) * 52,
          vy: inheritVy * 0.28 - 14 - Math.random() * 28,
          r: clamp(1.8 + drop * 0.26, 1.8, 5.4),
          alpha: 0.94
        });
      }
    }
    for (let i = 0; i < win.bottomSnow.length; i += 3) {
      const bh = win.bottomSnow[i];
      if (bh > 0.8 && Math.random() < fraction * 0.9) {
        win.bottomSnow[i] *= 0.35;
        this.clumps.push({
          x: win.x + i * BIN_W,
          y: win.y + win.h + 2,
          vx: inheritVx * 0.35 + (Math.random() - 0.5) * 34,
          vy: 18 + Math.random() * 24,
          r: 2.0,
          alpha: 0.88
        });
      }
    }
  }

  _releaseWindowLeaves(win, fraction, inheritVx, inheritVy) {
    for (let i = this.settledLeaves.length - 1; i >= 0; i--) {
      const sl = this.settledLeaves[i];
      if (sl.winId === win.id && Math.random() < fraction) {
        this.particles.push({
          x: win.x + sl.relX,
          y: win.y - 2,
          vx: inheritVx * 0.4 + (Math.random() - 0.5) * 60,
          vy: inheritVy * 0.3 - 18 - Math.random() * 25,
          size: sl.size,
          depth: 0.9,
          phase: Math.random() * 6,
          spin: (Math.random() - 0.5) * 5,
          angle: sl.angle,
          hueShift: sl.hue
        });
        this.settledLeaves.splice(i, 1);
      }
    }
  }

  _spawnIcicleShards(x, y, len) {
    for (let i = 0; i < 7; i++) {
      this.icicleShards.push({
        x: x + (Math.random() - 0.5) * 4,
        y: y + Math.random() * len,
        vx: (Math.random() - 0.5) * 90,
        vy: -18 + Math.random() * 48,
        len: 3 + Math.random() * 6.5,
        angle: Math.random() * Math.PI,
        spin: (Math.random() - 0.5) * 11,
        alpha: 0.96
      });
    }
  }

  _isInFrostCorner(x, y) {
    const rx = Math.min(x, this.w - x);
    const ry = Math.min(y, this.h - TASKBAR_H - y);
    return rx < 168 && ry < 144 && (rx * rx + ry * ry) < (168 * 168);
  }

  _pointOccludedByFrontWindow(x, y, winIdx) {
    for (let j = winIdx + 1; j < this.windows.length; j++) {
      const front = this.windows[j];
      if (x >= front.x && x <= front.x + front.w && y >= front.y && y <= front.y + front.h) {
        return true;
      }
    }
    return false;
  }

  _activeInteractiveWindows() {
    if (!this.state || this.zenMode || this.state.targetMode === 2) return [];
    if (this.state.targetMode === 1) return [this.windows[this.windows.length - 1]];
    return this.windows;
  }

  _getPointerPos(e) {
    const rect = this.canvas.getBoundingClientRect();
    return { x: e.clientX - rect.left, y: e.clientY - rect.top };
  }

  _hitRect(p, r) {
    return r && p.x >= r.x && p.x <= r.x + r.w && p.y >= r.y && p.y <= r.y + r.h;
  }

  _bindEvents() {
    this.canvas.addEventListener('pointerdown', (e) => {
      const p = this._getPointerPos(e);

      // 0. Check Zen Mode Ghost Control Dock & SMTC Media Controls
      if (this.zenMode && this.zenDockAlpha > 0.15) {
        if (this._hitRect(p, this.zenHitAreas.playPause)) {
          if (this.callbacks.onTogglePomo) this.callbacks.onTogglePomo();
          return;
        }
        if (this._hitRect(p, this.zenHitAreas.skipPhase)) {
          if (this.callbacks.onSkipPhase) this.callbacks.onSkipPhase();
          return;
        }
        if (this._hitRect(p, this.zenHitAreas.exitZen)) {
          if (this.callbacks.onExitZen) this.callbacks.onExitZen();
          return;
        }
        if (this._hitRect(p, this.zenHitAreas.mediaPrev)) {
          this.media.trackIdx = (this.media.trackIdx + TRACKS.length - 1) % TRACKS.length;
          return;
        }
        if (this._hitRect(p, this.zenHitAreas.mediaPlay)) {
          this.media.playing = !this.media.playing;
          return;
        }
        if (this._hitRect(p, this.zenHitAreas.mediaNext)) {
          this.media.trackIdx = (this.media.trackIdx + 1) % TRACKS.length;
          return;
        }
      }

      // 1. Check taskbar Rime tray icon click (pulses flyout notice)
      if (this._hitRect(p, this.trayIconRect)) {
        if (this.callbacks.onTrayClick) this.callbacks.onTrayClick();
        return;
      }

      // 2. Check taskbar diorama click
      if (this._hitRect(p, this.dioramaBounds)) {
        this.diorama.triggerReaction();
        this.ripples.push({ x: p.x, y: p.y, r: 4, maxR: 54, alpha: 0.78 });
        if (this.dsp) this.dsp.playChime(true);
        return;
      }

      if (!this.zenMode) {
        // 3. Check hanging icicle click
        if (this.state && this.state.icicles && this.state.kind === 0 && this.state.targetMode !== 2) {
          const activeWins = this._activeInteractiveWindows();
          for (let wIdx = activeWins.length - 1; wIdx >= 0; wIdx--) {
            const win = activeWins[wIdx];
            for (const ic of win.icicles) {
              if (ic.snapped || ic.len < 5) continue;
              const ix = win.x + ic.relX;
              const iy = win.y + win.h;
              if (Math.abs(p.x - ix) < 12 && p.y >= iy - 4 && p.y <= iy + ic.len + 10) {
                ic.snapped = true;
                this._spawnIcicleShards(ix, iy, ic.len);
                ic.len = 0;
                if (this.dsp) this.dsp.playIcicleSnap();
                return;
              }
            }
          }
        }

        // 4. Check window bottom-right RESIZE handle & titlebar DRAG (topmost first)
        for (let wIdx = this.windows.length - 1; wIdx >= 0; wIdx--) {
          const win = this.windows[wIdx];
          // Resize corner (16x16 bottom-right)
          if (p.x >= win.x + win.w - 16 && p.x <= win.x + win.w + 4 &&
              p.y >= win.y + win.h - 16 && p.y <= win.y + win.h + 4) {
            this.windows.splice(wIdx, 1);
            this.windows.push(win);
            this.dragState = {
              mode: 'resize',
              win,
              startX: p.x,
              startY: p.y,
              origW: win.w,
              origH: win.h
            };
            this.canvas.setPointerCapture(e.pointerId);
            this.canvas.style.cursor = 'nwse-resize';
            return;
          }
          // Titlebar drag
          if (p.x >= win.x && p.x <= win.x + win.w && p.y >= win.y && p.y <= win.y + 34) {
            this.windows.splice(wIdx, 1);
            this.windows.push(win);
            this.dragState = {
              mode: 'move',
              win,
              offsetX: p.x - win.x,
              offsetY: p.y - win.y,
              lastX: win.x,
              lastY: win.y
            };
            this.canvas.setPointerCapture(e.pointerId);
            this.canvas.style.cursor = 'grabbing';
            return;
          }
          // Clicking inside a window raises it to front + ripples if clickRipple enabled
          if (p.x >= win.x && p.x <= win.x + win.w && p.y >= win.y && p.y <= win.y + win.h) {
            this.windows.splice(wIdx, 1);
            this.windows.push(win);
            if (this.state && this.state.clickRipple) {
              this.ripples.push({ x: p.x, y: p.y, r: 4, maxR: 62, alpha: 0.65 });
              if (this.dsp) this.dsp.playClickRipple(this.state.kind);
            }
            return;
          }
        }
      }

      // 5. Desktop click ripple
      if (this.state && this.state.clickRipple) {
        this.ripples.push({ x: p.x, y: p.y, r: 4, maxR: 72, alpha: 0.78 });
        if (this.dsp) this.dsp.playClickRipple(this.state.kind);
      }
    });

    this.canvas.addEventListener('pointermove', (e) => {
      const p = this._getPointerPos(e);
      this.cursor.prevX = this.cursor.inside ? this.cursor.x : p.x;
      this.cursor.prevY = this.cursor.inside ? this.cursor.y : p.y;
      const dxC = p.x - this.cursor.prevX;
      const dyC = p.y - this.cursor.prevY;
      this.cursor.vx = dxC * 16;
      this.cursor.vy = dyC * 16;
      this.cursor.speed = Math.hypot(dxC, dyC);
      this.cursor.x = p.x;
      this.cursor.y = p.y;
      this.cursor.inside = true;

      // Active drag or resize
      if (this.dragState) {
        const win = this.dragState.win;
        if (this.dragState.mode === 'move') {
          const nx = clamp(p.x - this.dragState.offsetX, 12, this.w - win.w - 12);
          const ny = clamp(p.y - this.dragState.offsetY, 40, this.h - TASKBAR_H - win.h - 12);
          const dx = nx - this.dragState.lastX;
          const dy = ny - this.dragState.lastY;
          const speed = Math.hypot(dx, dy);
          win.x = nx;
          win.y = ny;
          this.dragState.lastX = nx;
          this.dragState.lastY = ny;

          if (speed > 3.2 && this.state) {
            if (this.state.kind === 0) {
              // Real Rime snow inertia tilt & clump avalanche!
              this._shedWindowSnow(win, clamp(speed * 0.028, 0.08, 0.55), dx * 18, dy * 18);
              // Fast vertical/horizontal shake snaps icicles
              if (speed > 18 && this.state.icicles) {
                for (const ic of win.icicles) {
                  if (!ic.snapped && ic.len > 6 && Math.random() < 0.35) {
                    ic.snapped = true;
                    this._spawnIcicleShards(win.x + ic.relX, win.y + win.h, ic.len);
                    ic.len = 0;
                    if (this.dsp) this.dsp.playIcicleSnap();
                  }
                }
              }
            }
            if (this.state.kind === 2 || this.state.kind === 3) {
              this._releaseWindowLeaves(win, clamp(speed * 0.06, 0.15, 0.75), dx * 14, dy * 14);
            }
          }
        } else if (this.dragState.mode === 'resize') {
          const nw = Math.round(clamp(this.dragState.origW + (p.x - this.dragState.startX), win.minW, this.w - win.x - 16));
          const nh = Math.round(clamp(this.dragState.origH + (p.y - this.dragState.startY), win.minH, this.h - TASKBAR_H - win.y - 16));
          if (Math.abs(nw - win.w) > 3 || Math.abs(nh - win.h) > 3) {
            if (this.state && this.state.kind === 0) {
              this._shedWindowSnow(win, 0.22, (nw - win.w) * 10, (nh - win.h) * 10);
            }
            win.w = nw;
            win.h = nh;
            this._rebuildWindowSnow(win, false);
          }
        }
        return;
      }

      // Interactive cursor brushing directly through snow piles & settled leaves & icicles!
      if (this.state && this.state.cursorWind && this.cursor.speed > 2.2) {
        // Brush taskbar snow pile
        const floorY = this.h - TASKBAR_H;
        if (this.state.kind === 0 && Math.abs(p.y - floorY) < 18) {
          const col = clamp(Math.floor(p.x / BIN_W), 0, this.floorSnow.length - 1);
          for (let k = -3; k <= 3; k++) {
            const idx = col + k;
            if (idx >= 0 && idx < this.floorSnow.length && this.floorSnow[idx] > 1.2) {
              const scoop = Math.min(this.floorSnow[idx], 2.2);
              this.floorSnow[idx] -= scoop;
              if (Math.random() < 0.55) {
                this.clumps.push({
                  x: idx * BIN_W, y: floorY - 3,
                  vx: this.cursor.vx * 0.35 + (Math.random() - 0.5) * 38,
                  vy: -34 - Math.random() * 44,
                  r: 1.8 + Math.random() * 1.4,
                  alpha: 0.9
                });
              }
            }
          }
        }

        // Brush window snow piles, settled leaves & swipe-snap hanging icicles
        const activeWins = this._activeInteractiveWindows();
        for (const win of activeWins) {
          if (this.state.kind === 0 && p.x >= win.x && p.x <= win.x + win.w && Math.abs(p.y - win.y) < 16) {
            const col = clamp(Math.floor((p.x - win.x) / BIN_W), 0, win.snow.length - 1);
            for (let k = -3; k <= 3; k++) {
              const idx = col + k;
              if (idx >= 0 && idx < win.snow.length && win.snow[idx] > 1.2) {
                const scoop = Math.min(win.snow[idx], 2.6);
                win.snow[idx] -= scoop;
                if (Math.random() < 0.6) {
                  this.clumps.push({
                    x: win.x + idx * BIN_W, y: win.y - 4,
                    vx: this.cursor.vx * 0.38 + (Math.random() - 0.5) * 42,
                    vy: -36 - Math.random() * 46,
                    r: 1.8 + Math.random() * 1.6,
                    alpha: 0.92
                  });
                }
              }
            }
          }
          // Fast cursor swipe snaps icicles cleanly
          if (this.state.kind === 0 && this.state.icicles && this.cursor.speed > 10) {
            for (const ic of win.icicles) {
              if (!ic.snapped && ic.len > 6) {
                const ix = win.x + ic.relX;
                const iy = win.y + win.h;
                if (Math.abs(p.x - ix) < 11 && p.y >= iy && p.y <= iy + ic.len + 4) {
                  ic.snapped = true;
                  this._spawnIcicleShards(ix, iy, ic.len);
                  ic.len = 0;
                  if (this.dsp) this.dsp.playIcicleSnap();
                }
              }
            }
          }
          // Swipe cursor near settled leaves/sakura blows them airborne
          if ((this.state.kind === 2 || this.state.kind === 3) && p.x >= win.x - 10 && p.x <= win.x + win.w + 10 && Math.abs(p.y - win.y) < 22) {
            for (let i = this.settledLeaves.length - 1; i >= 0; i--) {
              const sl = this.settledLeaves[i];
              if (sl.winId === win.id && Math.abs((win.x + sl.relX) - p.x) < 28) {
                this.particles.push({
                  x: win.x + sl.relX, y: win.y - 3,
                  vx: this.cursor.vx * 0.45 + (Math.random() - 0.5) * 50,
                  vy: -28 - Math.random() * 35,
                  size: sl.size, depth: 0.92, phase: Math.random() * 6,
                  spin: (Math.random() - 0.5) * 6, angle: sl.angle, hueShift: sl.hue
                });
                this.settledLeaves.splice(i, 1);
              }
            }
          }
        }
      }

      // Interactive corner frost / mist wipe!
      if (this.state && this.state.rimeFrost && (this.state.kind === 0 || this.state.kind === 1 || this.state.kind === 6)) {
        if (this._isInFrostCorner(p.x, p.y)) {
          this.frostWipes.push({ x: p.x, y: p.y, r: 32, age: 0, maxAge: 10.5 });
          if (this.frostWipes.length > 100) this.frostWipes.shift();
          if (this.dsp && this.cursor.speed > 5.5) {
            this.dsp.playFrostBrush();
          }
        }
      }

      // Hover cursor affordance
      if (this.zenMode) {
        const overZenBtn = Object.values(this.zenHitAreas).some((r) => this._hitRect(p, r));
        this.canvas.style.cursor = overZenBtn ? 'pointer' : 'default';
        return;
      }

      let cur = 'default';
      if (this._hitRect(p, this.dioramaBounds) || this._hitRect(p, this.trayIconRect)) {
        cur = 'pointer';
      } else {
        for (let wIdx = this.windows.length - 1; wIdx >= 0; wIdx--) {
          const win = this.windows[wIdx];
          if (p.x >= win.x + win.w - 16 && p.x <= win.x + win.w + 4 &&
              p.y >= win.y + win.h - 16 && p.y <= win.y + win.h + 4) {
            cur = 'nwse-resize';
            break;
          }
          if (p.x >= win.x && p.x <= win.x + win.w && p.y >= win.y && p.y <= win.y + 34) {
            cur = 'grab';
            break;
          }
          if (this.state && this.state.icicles && this.state.kind === 0 && this.state.targetMode !== 2) {
            for (const ic of win.icicles) {
              if (!ic.snapped && ic.len >= 5 && Math.abs(p.x - (win.x + ic.relX)) < 11 &&
                  p.y >= win.y + win.h - 3 && p.y <= win.y + win.h + ic.len + 8) {
                cur = 'pointer';
                break;
              }
            }
          }
          if (cur !== 'default') break;
        }
      }
      this.canvas.style.cursor = cur;
    });

    const endDrag = () => {
      if (this.dragState) {
        this.dragState = null;
        this.canvas.style.cursor = 'default';
      }
    };
    this.canvas.addEventListener('pointerup', endDrag);
    this.canvas.addEventListener('pointercancel', endDrag);
    this.canvas.addEventListener('pointerleave', () => {
      this.cursor.inside = false;
      endDrag();
    });
  }

  start() {
    if (this.rafId) return;
    this.lastFrame = performance.now();
    const tick = (now) => {
      const dt = Math.min(0.05, Math.max(0.001, (now - this.lastFrame) / 1000));
      this.lastFrame = now;
      this.fpsSmoothed = this.fpsSmoothed * 0.92 + (1 / dt) * 0.08;
      if (!this.paused) {
        this.update(this.reducedMotion ? dt * 0.25 : dt);
      }
      this.render();
      this.rafId = requestAnimationFrame(tick);
    };
    this.rafId = requestAnimationFrame(tick);
  }

  update(dt) {
    this.time += dt;
    if (!this.state) return;
    const s = this.state;
    const k = s.kind;
    const floorY = this.h - TASKBAR_H;

    // Sample 28-band audio spectrum (real Web Audio FFT or synthetic lo-fi pulse when Audio Reactive is active)
    if (s.audioReactive) {
      this.dsp.sampleSpectrum28(this.audioBands, this.time, true);
      const subBass = (this.audioBands[0] + this.audioBands[1] + this.audioBands[2]) / 3;
      this.audioPulse = this.audioPulse * 0.78 + subBass * 0.22;
    } else {
      this.audioPulse *= 0.85;
      for (let i = 0; i < 28; i++) this.audioBands[i] *= 0.82;
    }

    const audioWindBoost = s.audioReactive ? this.audioPulse * 48 : 0;
    const windBase = s.windDirection * 112 + Math.sin(this.time * 0.9) * s.gustiness * 68 + audioWindBoost;
    const speedMul = s.fallSpeed * (1 + (s.audioReactive ? this.audioPulse * 0.28 : 0));
    const activeWins = this._activeInteractiveWindows();

    // Zen Ghost Dock smooth fade when cursor approaches lower 160px of canvas
    const dockTarget = (this.zenMode && this.cursor.inside && this.cursor.y > this.h - 170) ? 1 : (this.zenMode ? 0.22 : 0);
    this.zenDockAlpha += (dockTarget - this.zenDockAlpha) * Math.min(1, dt * 7);

    // 1. Update main weather particles
    for (let i = 0; i < this.particles.length; i++) {
      const p = this.particles[i];
      if (k === 1) {
        p.x += (windBase * 1.15) * dt * p.depth;
        p.y += (395 * speedMul) * dt * p.depth;
      } else if (k === 4) {
        p.x += (windBase * 0.55 + Math.sin(this.time * 2.2 + p.phase) * 24) * dt;
        p.y -= (48 * speedMul * p.depth) * dt;
      } else if (k === 7) {
        p.x += (Math.sin(this.time * 0.9 + p.phase) * 22 + windBase * 0.1) * dt;
        p.y += Math.cos(this.time * 0.75 + p.phase * 1.3) * 16 * dt;
      } else if (k === 9) {
        p.x += (windBase * 0.16 + Math.sin(this.time * 0.35 + p.phase) * 8) * dt;
        p.y -= (9 * speedMul * p.depth) * dt;
      } else if (k === 6) {
        p.x += (windBase * 0.18 + Math.sin(this.time * 0.6 + p.phase) * 10) * dt;
        p.y += (12 * speedMul * p.depth) * dt;
      } else {
        const flutter = (k === 2 || k === 3 || k === 8) ? 34 : 18;
        p.x += (windBase * 0.65 + Math.sin(this.time * 1.7 + p.phase) * flutter) * dt * p.depth;
        p.y += ((k === 0 ? 52 : 38) * speedMul) * dt * p.depth;
        p.angle += p.spin * dt;
      }

      // Cursor directional wake & repulsion
      if (s.cursorWind && this.cursor.inside) {
        const dx = p.x - this.cursor.x;
        const dy = p.y - this.cursor.y;
        const d2 = dx * dx + dy * dy;
        if (d2 < 9600 && d2 > 1) {
          const dist = Math.sqrt(d2);
          const falloff = 1 - dist / 98;
          const force = falloff * (190 + this.cursor.speed * 18) * dt;
          p.x += (dx / dist) * force + this.cursor.vx * 0.022 * falloff;
          p.y += (dy / dist) * force * 0.65 + this.cursor.vy * 0.014 * falloff;
        }
      }

      // Window edge collisions (with true Z-order occlusion check!)
      let collided = false;
      if ((k === 0 || k === 1 || k === 2 || k === 3) && activeWins.length > 0) {
        for (let wIdx = activeWins.length - 1; wIdx >= 0; wIdx--) {
          const win = activeWins[wIdx];
          const globalIdx = this.windows.indexOf(win);
          if (p.x >= win.x + 2 && p.x <= win.x + win.w - 2 &&
              p.y >= win.y - 6 && p.y <= win.y + 8) {
            if (this._pointOccludedByFrontWindow(p.x, win.y, globalIdx)) {
              continue;
            }
            if (k === 0) {
              const col = clamp(Math.floor((p.x - win.x) / BIN_W), 0, win.snow.length - 1);
              win.snow[col] = Math.min(18, win.snow[col] + 0.56 * s.accumSpeed);
              if (col > 0) win.snow[col - 1] = Math.min(18, win.snow[col - 1] + 0.25);
              if (col + 1 < win.snow.length) win.snow[col + 1] = Math.min(18, win.snow[col + 1] + 0.25);
              if (s.bottomEdgeSnow && Math.random() < 0.22) {
                win.bottomSnow[col] = Math.min(6.5, win.bottomSnow[col] + 0.16 * s.accumSpeed);
              }
              collided = true;
            } else if (k === 1) {
              if (Math.random() < 0.38) {
                this.splashes.push({ x: p.x, y: win.y, vx: (Math.random() - 0.5) * 44, vy: -24 - Math.random() * 28, life: 0.28 });
              }
              collided = true;
            } else if ((k === 2 || k === 3) && this.settledLeaves.length < 38 && Math.random() < 0.18) {
              // Settle Autumn Leaves & Sakura petals onto window title bars!
              this.settledLeaves.push({
                winId: win.id,
                relX: p.x - win.x,
                kind: k,
                angle: (Math.random() - 0.5) * 0.7,
                size: p.size,
                hue: p.hueShift
              });
              collided = true;
            }
            if (collided) break;
          }
        }
      }

      if (!collided && (k === 0 || k === 1) && p.y >= floorY - 2) {
        if (k === 0) {
          const col = clamp(Math.floor(p.x / BIN_W), 0, this.floorSnow.length - 1);
          this.floorSnow[col] = Math.min(16, this.floorSnow[col] + 0.44 * s.accumSpeed);
        } else if (Math.random() < 0.42) {
          this.splashes.push({ x: p.x, y: floorY, vx: (Math.random() - 0.5) * 48, vy: -28 - Math.random() * 28, life: 0.3 });
        }
        collided = true;
      }

      if (collided || p.y > floorY + 24 || p.y < -80 || p.x < -120 || p.x > this.w + 120) {
        const fresh = this._spawnParticle(false);
        if (k === 7 || k === 9) {
          fresh.y = k === 9 ? floorY + 14 : Math.random() * (floorY - 20);
          fresh.x = Math.random() * this.w;
        }
        this.particles[i] = fresh;
      }
    }

    // Gusts occasionally blow settled leaves off windows
    if ((k === 2 || k === 3) && this.settledLeaves.length > 0 && Math.random() < s.gustiness * 0.35 * dt) {
      const idx = Math.floor(Math.random() * this.settledLeaves.length);
      const sl = this.settledLeaves[idx];
      const win = this.windows.find((w) => w.id === sl.winId);
      if (win) {
        this.particles.push({
          x: win.x + sl.relX, y: win.y - 3,
          vx: windBase * 0.65, vy: -22 - Math.random() * 18,
          size: sl.size, depth: 0.9, phase: Math.random() * 6,
          spin: (Math.random() - 0.5) * 4, angle: sl.angle, hueShift: sl.hue
        });
      }
      this.settledLeaves.splice(idx, 1);
    }

    // 2. Snow heightmap relaxation & bottom-edge melt toggle
    if (k === 0) {
      const relax = (arr) => {
        for (let i = 1; i < arr.length - 1; i++) {
          const avg = (arr[i - 1] + arr[i] * 2 + arr[i + 1]) * 0.25;
          arr[i] += (avg - arr[i]) * 0.14;
        }
      };
      relax(this.floorSnow);
      for (const win of this.windows) {
        relax(win.snow);
        if (s.bottomEdgeSnow) {
          relax(win.bottomSnow);
        } else {
          for (let i = 0; i < win.bottomSnow.length; i++) win.bottomSnow[i] = Math.max(0, win.bottomSnow[i] - dt * 5);
        }
        if (s.icicles) {
          for (const ic of win.icicles) {
            if (ic.snapped && Math.random() < 0.004) ic.snapped = false;
            if (!ic.snapped && ic.len < ic.targetLen) ic.len += dt * 1.5;
          }
        }
      }
    } else {
      for (let i = 0; i < this.floorSnow.length; i++) this.floorSnow[i] = Math.max(0, this.floorSnow[i] - dt * 4.0);
      for (const win of this.windows) {
        for (let i = 0; i < win.snow.length; i++) win.snow[i] = Math.max(0, win.snow[i] - dt * 4.4);
        for (let i = 0; i < win.bottomSnow.length; i++) win.bottomSnow[i] = Math.max(0, win.bottomSnow[i] - dt * 4.4);
      }
    }

    // 3. Clumps, shards, splashes, ripples, breeze waves
    for (let i = this.clumps.length - 1; i >= 0; i--) {
      const c = this.clumps[i];
      c.vy += 330 * dt;
      c.x += c.vx * dt;
      c.y += c.vy * dt;
      c.alpha -= dt * 0.65;
      if (c.y >= floorY || c.alpha <= 0) this.clumps.splice(i, 1);
    }
    for (let i = this.icicleShards.length - 1; i >= 0; i--) {
      const sh = this.icicleShards[i];
      sh.vy += 470 * dt;
      sh.x += sh.vx * dt;
      sh.y += sh.vy * dt;
      sh.angle += sh.spin * dt;
      sh.alpha -= dt * 0.9;
      if (sh.y >= floorY || sh.alpha <= 0) this.icicleShards.splice(i, 1);
    }
    for (let i = this.splashes.length - 1; i >= 0; i--) {
      const sp = this.splashes[i];
      sp.vy += 280 * dt;
      sp.x += sp.vx * dt;
      sp.y += sp.vy * dt;
      sp.life -= dt;
      if (sp.life <= 0) this.splashes.splice(i, 1);
    }
    for (let i = this.ripples.length - 1; i >= 0; i--) {
      const rp = this.ripples[i];
      rp.r += 118 * dt;
      rp.alpha -= dt * 1.1;
      if (rp.alpha <= 0 || rp.r > rp.maxR) this.ripples.splice(i, 1);
    }
    for (let i = this.breezeWaves.length - 1; i >= 0; i--) {
      const bw = this.breezeWaves[i];
      bw.r += 240 * dt;
      bw.alpha -= dt * 1.4;
      if (bw.alpha <= 0 || bw.r > bw.maxR) this.breezeWaves.splice(i, 1);
    }

    // 4. Condensation droplets with running streaks
    if (s.windowDroplets && (k === 1 || k === 9)) {
      for (const d of this.droplets) {
        d.wait -= dt;
        if (d.wait <= 0) {
          d.vy = Math.min(92, d.vy + 46 * dt);
          d.y += d.vy * dt;
          d.trailLen = Math.min(22, d.trailLen + d.vy * dt * 0.35);
          if (d.y > floorY) {
            d.y = Math.random() * 55;
            d.x = Math.random() * this.w;
            d.vy = 0;
            d.trailLen = 0;
            d.wait = 1.4 + Math.random() * 3.8;
          }
        }
      }
    }

    // 5. Starfall meteors
    if (k === 5) {
      if (Math.random() < dt * 1.55 && this.meteors.length < 4) {
        this.meteors.push({
          x: Math.random() * this.w * 0.85 + this.w * 0.1,
          y: Math.random() * this.h * 0.28,
          vx: 365 + Math.random() * 195,
          vy: 185 + Math.random() * 95,
          life: 0.72,
          maxLife: 0.72
        });
      }
      for (let i = this.meteors.length - 1; i >= 0; i--) {
        const m = this.meteors[i];
        m.x += m.vx * dt;
        m.y += m.vy * dt;
        m.life -= dt;
        if (m.life <= 0) this.meteors.splice(i, 1);
      }
    } else {
      this.meteors.length = 0;
    }

    // 6. Lightning & audio-reactive sky glow
    if (this.lightningFlash > 0) {
      this.lightningFlash = Math.max(0, this.lightningFlash - dt * 2.5);
    }
    if (s.stormLightning) {
      this.lightningCooldown -= dt;
      if (this.lightningCooldown <= 0) {
        this.triggerLightning();
      }
    }

    // 7. Frost wipe dendritic regrowth
    for (let i = this.frostWipes.length - 1; i >= 0; i--) {
      const fw = this.frostWipes[i];
      fw.age += dt;
      if (fw.age >= fw.maxAge) this.frostWipes.splice(i, 1);
    }
  }

  _drawWallpaper(ctx) {
    const k = this.state ? this.state.kind : 0;
    const pal = this.state ? this.state.themePalette : 2;
    const g = ctx.createLinearGradient(0, 0, 0, this.h);

    if (k === 3 || pal === 4) {
      g.addColorStop(0, '#0e0c18');
      g.addColorStop(0.55, '#191626');
      g.addColorStop(1, '#12131c');
    } else if (k === 9 || pal === 5) {
      g.addColorStop(0, '#0e0c0b');
      g.addColorStop(0.55, '#1a1512');
      g.addColorStop(1, '#100e0d');
    } else if (k === 1 && pal === 3) {
      g.addColorStop(0, '#080912');
      g.addColorStop(0.55, '#101424');
      g.addColorStop(1, '#0b0e18');
    } else {
      g.addColorStop(0, '#070b13');
      g.addColorStop(0.52, '#0d1726');
      g.addColorStop(1, '#0b121d');
    }
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, this.w, this.h);

    // Circadian Day/Night subtle atmospheric tint
    if (this.state && this.state.dayNightTint) {
      const hr = new Date().getHours();
      const tint = (hr >= 6 && hr < 10)
        ? 'rgba(253, 186, 116, 0.08)'
        : (hr >= 17 && hr < 20)
          ? 'rgba(244, 114, 182, 0.09)'
          : (hr >= 10 && hr < 17)
            ? 'rgba(125, 211, 252, 0.07)'
            : 'rgba(30, 58, 138, 0.11)';
      ctx.fillStyle = tint;
      ctx.fillRect(0, 0, this.w, this.h);
    }

    for (const st of this.bgStars) {
      const a = 0.22 + 0.45 * Math.abs(Math.sin(this.time * 0.9 + st.phase));
      ctx.fillStyle = `rgba(226, 238, 255, ${a})`;
      ctx.fillRect(st.nx * this.w, st.ny * this.h, st.r, st.r);
    }

    const drawRidge = (pts, color) => {
      ctx.fillStyle = color;
      ctx.beginPath();
      ctx.moveTo(0, this.h);
      for (const [nx, ny] of pts) ctx.lineTo(nx * this.w, ny * this.h);
      ctx.lineTo(this.w, this.h);
      ctx.closePath();
      ctx.fill();
    };
    drawRidge([[0, 0.72], [0.16, 0.56], [0.34, 0.66], [0.54, 0.48], [0.76, 0.62], [0.92, 0.52], [1, 0.64]], 'rgba(19, 30, 48, 0.75)');
    drawRidge([[0, 0.80], [0.12, 0.71], [0.28, 0.76], [0.47, 0.65], [0.68, 0.75], [0.85, 0.67], [1, 0.76]], 'rgba(13, 21, 35, 0.92)');
    drawRidge([[0, 0.88], [0.22, 0.83], [0.52, 0.86], [0.78, 0.81], [1, 0.87]], '#090e18');
  }

  _drawAurora(ctx) {
    ctx.save();
    ctx.globalCompositeOperation = 'screen';
    const boost = 1 + this.audioPulse * 0.45;
    const bands = [
      { y: 0.20, amp: 28 * boost, freq: 0.0045, speed: 0.42, c1: 'rgba(52, 211, 153, 0.26)', c2: 'rgba(56, 189, 248, 0.0)' },
      { y: 0.28, amp: 22 * boost, freq: 0.0062, speed: -0.34, c1: 'rgba(56, 189, 248, 0.22)', c2: 'rgba(125, 211, 252, 0.0)' },
      { y: 0.16, amp: 34 * boost, freq: 0.0036, speed: 0.26, c1: 'rgba(110, 231, 183, 0.18)', c2: 'rgba(52, 211, 153, 0.0)' }
    ];
    for (const b of bands) {
      const grad = ctx.createLinearGradient(0, this.h * b.y - 60, 0, this.h * b.y + 115);
      grad.addColorStop(0, b.c2);
      grad.addColorStop(0.45, b.c1);
      grad.addColorStop(1, b.c2);
      ctx.fillStyle = grad;
      ctx.beginPath();
      ctx.moveTo(0, this.h * b.y + 110);
      for (let x = 0; x <= this.w; x += 24) {
        const y = this.h * b.y +
          Math.sin(x * b.freq + this.time * b.speed) * b.amp +
          Math.cos(x * b.freq * 1.8 - this.time * b.speed * 0.7) * (b.amp * 0.45);
        ctx.lineTo(x, y);
      }
      ctx.lineTo(this.w, this.h * b.y + 125);
      ctx.closePath();
      ctx.fill();
    }
    ctx.restore();
  }

  _drawDesktopWidget(ctx) {
    if (!this.state || !this.state.desktopWidget || this.zenMode) return;
    const now = new Date();
    const hh = String(now.getHours()).padStart(2, '0');
    const mm = String(now.getMinutes()).padStart(2, '0');
    const daysEn = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
    const daysTr = ['Paz', 'Pzt', 'Sal', 'Çar', 'Per', 'Cum', 'Cmt'];
    const dayStr = (this.lang === 'tr' ? daysTr : daysEn)[now.getDay()];
    const wxLabel = this.lang === 'tr'
      ? (this.state.kind === 0 ? '-2°C Kar' : this.state.kind === 1 ? '9°C Yağmur' : this.state.kind === 6 ? '-6°C Açık' : '14°C Sakin')
      : (this.state.kind === 0 ? '-2°C Snow' : this.state.kind === 1 ? '9°C Rain' : this.state.kind === 6 ? '-6°C Clear' : '14°C Calm');
    const track = TRACKS[this.media.trackIdx];
    const style = this.state.widgetStyle ?? 0; // 0: Editorial, 1: Compact, 2: Minimal

    ctx.save();
    if (style === 1) {
      // Compact frosted glass pill
      ctx.fillStyle = 'rgba(13, 17, 26, 0.72)';
      this._roundRect(ctx, 24, 22, 314, 58, 12);
      ctx.fill();
      ctx.strokeStyle = 'rgba(238, 242, 248, 0.12)';
      ctx.lineWidth = 1;
      ctx.stroke();

      ctx.fillStyle = 'rgba(238, 242, 248, 0.94)';
      ctx.font = '500 28px "Instrument Sans", "Segoe UI", sans-serif';
      ctx.fillText(`${hh}:${mm}`, 38, 60);

      ctx.strokeStyle = 'rgba(238, 242, 248, 0.12)';
      ctx.beginPath();
      ctx.moveTo(126, 33); ctx.lineTo(126, 69);
      ctx.stroke();

      ctx.fillStyle = 'rgba(220, 228, 240, 0.85)';
      ctx.font = '400 11.5px "JetBrains Mono", monospace';
      ctx.fillText(`${dayStr} · ${wxLabel}`, 140, 46);
      ctx.fillStyle = 'rgba(158, 168, 188, 0.78)';
      ctx.font = '400 11px "Instrument Sans", sans-serif';
      ctx.fillText(`${this.media.playing ? '▶' : '❚❚'} ${track.title} — ${track.artist}`, 140, 65);
    } else if (style === 2) {
      // Minimal quiet mono line
      ctx.fillStyle = 'rgba(238, 242, 248, 0.88)';
      ctx.font = '500 15px "JetBrains Mono", monospace';
      ctx.fillText(`${hh}:${mm}`, 28, 44);
      ctx.fillStyle = 'rgba(158, 168, 188, 0.76)';
      ctx.font = '400 12px "JetBrains Mono", monospace';
      ctx.fillText(`· ${dayStr} · ${wxLabel}`, 82, 44);
    } else {
      // Editorial (default)
      ctx.fillStyle = 'rgba(238, 242, 248, 0.92)';
      ctx.font = '400 38px "Instrument Sans", "Segoe UI", sans-serif';
      ctx.fillText(`${hh}:${mm}`, 28, 56);
      ctx.fillStyle = 'rgba(158, 168, 188, 0.84)';
      ctx.font = '400 11.5px "JetBrains Mono", monospace';
      ctx.fillText(`${dayStr} · ${wxLabel}`, 30, 74);
      ctx.fillStyle = 'rgba(158, 168, 188, 0.65)';
      ctx.font = '400 11px "Instrument Sans", sans-serif';
      ctx.fillText(`${this.media.playing ? '♪' : '❚❚'} ${track.title} · ${track.artist}`, 30, 91);
    }
    ctx.restore();
  }

  _drawAudioVisualizer(ctx) {
    if (!this.state || !this.state.audioReactive || this.zenMode) return;
    const style = this.state.audioVizStyle ?? 0; // 0: Bars, 1: Wave, 2: EdgeGlow
    const floorY = this.h - TASKBAR_H;
    const accent = getComputedStyle(document.documentElement).getPropertyValue('--accent').trim() || '#7dd3fc';

    ctx.save();
    if (style === 2) {
      // EdgeGlow along bottom taskbar edge
      const h = 24 + this.audioPulse * 48;
      const g = ctx.createLinearGradient(0, floorY - h, 0, floorY);
      g.addColorStop(0, 'rgba(125, 211, 252, 0)');
      g.addColorStop(1, `rgba(125, 211, 252, ${0.14 + this.audioPulse * 0.28})`);
      ctx.fillStyle = g;
      ctx.fillRect(0, floorY - h, this.w, h);
    } else if (style === 1) {
      // Smooth frequency wave in bottom-right above taskbar
      const vw = 196;
      const vx = this.w - vw - 22;
      const vy = floorY - 22;
      ctx.strokeStyle = accent;
      ctx.lineWidth = 1.8;
      ctx.globalAlpha = 0.85;
      ctx.beginPath();
      for (let i = 0; i < 28; i++) {
        const px = vx + (i / 27) * vw;
        const py = vy - this.audioBands[i] * 42;
        if (i === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.stroke();
    } else {
      // 28-Band Bars (signature Rime visualizer) in bottom-right above taskbar
      const vw = 196;
      const vx = this.w - vw - 22;
      const vy = floorY - 12;
      const barW = 4.5;
      const gap = 2.5;
      for (let i = 0; i < 28; i++) {
        const bh = Math.max(3, this.audioBands[i] * 48);
        ctx.fillStyle = accent;
        ctx.globalAlpha = 0.35 + this.audioBands[i] * 0.55;
        ctx.fillRect(vx + i * (barW + gap), vy - bh, barW, bh);
      }
    }
    ctx.restore();
  }

  _drawSimulatedWindows(ctx, drawWeatherOnWindows) {
    if (this.zenMode) return;
    const targetMode = this.state ? (this.state.targetMode ?? 0) : 0;
    const focusedWin = this.windows[this.windows.length - 1];

    for (let wIdx = 0; wIdx < this.windows.length; wIdx++) {
      const win = this.windows[wIdx];
      const isTargeted = (targetMode === 0) || (targetMode === 1 && win === focusedWin);

      ctx.save();
      ctx.shadowColor = 'rgba(0, 0, 0, 0.44)';
      ctx.shadowBlur = 22;
      ctx.shadowOffsetY = 10;

      ctx.fillStyle = 'rgba(15, 19, 29, 0.94)';
      this._roundRect(ctx, win.x, win.y, win.w, win.h, 10);
      ctx.fill();
      ctx.shadowColor = 'transparent';

      ctx.strokeStyle = (targetMode === 1 && win === focusedWin)
        ? 'rgba(125, 211, 252, 0.34)'
        : 'rgba(238, 242, 248, 0.11)';
      ctx.lineWidth = 1;
      ctx.stroke();

      // Title bar
      ctx.fillStyle = 'rgba(24, 30, 44, 0.97)';
      this._roundRectTop(ctx, win.x, win.y, win.w, 30, 10);
      ctx.fill();
      ctx.strokeStyle = 'rgba(238, 242, 248, 0.07)';
      ctx.beginPath();
      ctx.moveTo(win.x, win.y + 30);
      ctx.lineTo(win.x + win.w, win.y + 30);
      ctx.stroke();

      ctx.fillStyle = 'rgba(220, 228, 240, 0.86)';
      ctx.font = '500 11px "Instrument Sans", "Segoe UI", sans-serif';
      const title = win.id === 'code'
        ? 'weather_engine.cpp — Rime'
        : (this.lang === 'tr' ? 'Odak notları' : 'Focus notes');
      ctx.fillText(title, win.x + 12, win.y + 19);

      // Win11 window control marks
      ctx.strokeStyle = 'rgba(158, 168, 188, 0.55)';
      ctx.lineWidth = 1.1;
      const cx = win.x + win.w - 16;
      const cy = win.y + 15;
      ctx.beginPath();
      ctx.moveTo(cx - 3, cy - 3); ctx.lineTo(cx + 3, cy + 3);
      ctx.moveTo(cx + 3, cy - 3); ctx.lineTo(cx - 3, cy + 3);
      ctx.stroke();
      ctx.strokeRect(cx - 23, cy - 3.5, 7, 7);
      ctx.beginPath();
      ctx.moveTo(cx - 41, cy); ctx.lineTo(cx - 34, cy);
      ctx.stroke();

      // Interior content clipped cleanly
      ctx.beginPath();
      ctx.rect(win.x + 1, win.y + 31, win.w - 2, win.h - 32);
      ctx.clip();

      if (win.id === 'code') {
        const blink = Math.floor(this.time * 2) % 2 === 0 ? '_' : '';
        const typedLine = win.typedChars
          ? [`  // ${win.typedChars}${blink}`, '#7dd3fc']
          : ['  // Type any key for Typing Breeze', '#64748b'];
        const lines = [
          ['// DirectComposition 2px snow heightmap', '#64748b'],
          ['void WeatherEngine::SyncSurfaces(', '#7dd3fc'],
          ['    const TrackedSurface* surf,', '#cbd5e1'],
          ['    uint32_t count, float dt) {', '#cbd5e1'],
          ['  for (uint32_t i = 0; i < count; ++i) {', '#94a3b8'],
          ['    RelaxHeightmap(slot.topHeights);', '#e2e8f0'],
          ['    if (slot.moved) ShedClumps(slot);', '#a5f3fc'],
          ['  }', '#94a3b8'],
          typedLine,
          ['}', '#7dd3fc']
        ];
        ctx.font = '400 10.5px "JetBrains Mono", monospace';
        lines.forEach(([txt, col], idx) => {
          const ly = win.y + 52 + idx * 18;
          ctx.fillStyle = 'rgba(118, 129, 153, 0.42)';
          ctx.fillText(String(idx + 1).padStart(2, ' '), win.x + 12, ly);
          ctx.fillStyle = col;
          ctx.fillText(txt, win.x + 36, ly);
        });
      } else {
        ctx.font = '400 11.5px "Instrument Sans", "Segoe UI", sans-serif';
        const items = this.lang === 'tr'
          ? ['Pencereyi sürükle veya köşeden boyutlandır', 'İmleçle kar yığınlarını fırçala', 'Sarkıtlara tıkla ya da üzerinden geç', 'Köşelerdeki buzu imleçle sil']
          : ['Drag or resize window from corner', 'Brush snow piles with your cursor', 'Click or swipe hanging icicles', 'Wipe frosted glass corners'];
        items.forEach((line, idx) => {
          const ly = win.y + 54 + idx * 27;
          ctx.fillStyle = '#7dd3fc';
          ctx.fillRect(win.x + 14, ly - 5, 4, 4);
          ctx.fillStyle = 'rgba(220, 228, 240, 0.85)';
          ctx.fillText(line, win.x + 26, ly);
        });
      }

      // Subtle bottom-right resize grip indicator
      ctx.strokeStyle = 'rgba(158, 168, 188, 0.35)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(win.x + win.w - 10, win.y + win.h - 3);
      ctx.lineTo(win.x + win.w - 3, win.y + win.h - 10);
      ctx.moveTo(win.x + win.w - 6, win.y + win.h - 3);
      ctx.lineTo(win.x + win.w - 3, win.y + win.h - 6);
      ctx.stroke();

      ctx.restore();

      if (drawWeatherOnWindows && isTargeted) {
        // Hanging icicles
        if (this.state && this.state.icicles && this.state.kind === 0) {
          ctx.save();
          for (const ic of win.icicles) {
            if (ic.snapped || ic.len < 2) continue;
            const ix = win.x + ic.relX;
            const iy = win.y + win.h;
            const ig = ctx.createLinearGradient(ix, iy, ix, iy + ic.len);
            ig.addColorStop(0, 'rgba(224, 242, 254, 0.90)');
            ig.addColorStop(1, 'rgba(125, 211, 252, 0.42)');
            ctx.fillStyle = ig;
            ctx.beginPath();
            ctx.moveTo(ix - ic.w * 0.5, iy);
            ctx.lineTo(ix + ic.w * 0.5, iy);
            ctx.lineTo(ix, iy + ic.len);
            ctx.closePath();
            ctx.fill();
          }
          ctx.restore();
        }

        // Top-edge snow ridge
        this._drawSnowRidge(ctx, win.x + 3, win.y + 1, win.w - 6, win.snow, false);

        // Bottom-edge snow rim
        if (this.state && this.state.bottomEdgeSnow) {
          this._drawSnowRidge(ctx, win.x + 4, win.y + win.h - 1, win.w - 8, win.bottomSnow, true);
        }

        // Settled Autumn Leaves & Sakura petals resting on this window's top edge
        if (this.settledLeaves.length > 0) {
          ctx.save();
          for (const sl of this.settledLeaves) {
            if (sl.winId !== win.id) continue;
            const lx = win.x + clamp(sl.relX, 6, win.w - 6);
            if (this._pointOccludedByFrontWindow(lx, win.y, wIdx)) continue;
            ctx.save();
            ctx.translate(lx, win.y - 1);
            ctx.rotate(sl.angle);
            ctx.fillStyle = sl.kind === 2
              ? (sl.hue < 0.33 ? '#ea580c' : (sl.hue < 0.66 ? '#d97706' : '#dc2626'))
              : (sl.hue < 0.5 ? '#f9a8d4' : '#fbcfe8');
            ctx.beginPath();
            ctx.ellipse(0, 0, sl.size * 2.1, sl.size * 0.95, 0, 0, Math.PI * 2);
            ctx.fill();
            ctx.restore();
          }
          ctx.restore();
        }
      }
    }
  }

  _drawSnowRidge(ctx, startX, baseY, width, heights, downward = false) {
    let maxH = 0;
    for (let i = 0; i < heights.length; i++) if (heights[i] > maxH) maxH = heights[i];
    if (maxH < 0.35) return;

    ctx.save();
    const grad = ctx.createLinearGradient(0, downward ? baseY : baseY - maxH - 2, 0, downward ? baseY + maxH + 2 : baseY + 2);
    grad.addColorStop(0, 'rgba(248, 252, 255, 0.96)');
    grad.addColorStop(1, 'rgba(196, 224, 246, 0.86)');
    ctx.fillStyle = grad;
    ctx.beginPath();
    ctx.moveTo(startX, baseY);
    const step = width / Math.max(1, heights.length - 1);
    for (let i = 0; i < heights.length; i++) {
      ctx.lineTo(startX + i * step, downward ? baseY + heights[i] : baseY - heights[i]);
    }
    ctx.lineTo(startX + width, baseY);
    ctx.closePath();
    ctx.fill();
    ctx.restore();
  }

  _drawParticles(ctx) {
    if (!this.state) return;
    const k = this.state.kind;
    const opa = this.state.particleOpacity ?? 0.9;
    const szMul = this.state.particleSize ?? 1.0;

    ctx.save();
    for (const p of this.particles) {
      if (k === 0) {
        ctx.fillStyle = `rgba(240, 248, 255, ${opa * (0.45 + p.depth * 0.5)})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.size * szMul * 0.82, 0, Math.PI * 2);
        ctx.fill();
      } else if (k === 1) {
        const vx = this.state.windDirection * 12 * p.depth;
        const len = (10 + p.depth * 10) * szMul;
        ctx.strokeStyle = `rgba(186, 230, 253, ${opa * (0.28 + p.depth * 0.35)})`;
        ctx.lineWidth = 0.9 + p.depth * 0.45;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y);
        ctx.lineTo(p.x - vx * 0.4, p.y - len);
        ctx.stroke();
      } else if (k === 2 || k === 3) {
        ctx.save();
        ctx.translate(p.x, p.y);
        ctx.rotate(p.angle);
        ctx.scale(1, 0.55 + 0.35 * Math.sin(this.time * 3 + p.phase));
        if (k === 2) {
          ctx.fillStyle = p.hueShift < 0.33 ? '#ea580c' : (p.hueShift < 0.66 ? '#d97706' : '#dc2626');
        } else {
          ctx.fillStyle = p.hueShift < 0.5 ? '#f9a8d4' : '#fbcfe8';
        }
        ctx.globalAlpha = opa * 0.88;
        ctx.beginPath();
        ctx.ellipse(0, 0, p.size * 2.1 * szMul, p.size * 1.15 * szMul, 0, 0, Math.PI * 2);
        ctx.fill();
        ctx.restore();
      } else if (k === 4) {
        const flick = 0.55 + 0.45 * Math.sin(this.time * 9 + p.phase);
        ctx.fillStyle = p.hueShift < 0.4 ? `rgba(253, 224, 71, ${opa * flick})` : `rgba(249, 115, 22, ${opa * flick})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.size * 0.72 * szMul, 0, Math.PI * 2);
        ctx.fill();
      } else if (k === 7) {
        const pulse = 0.25 + 0.75 * Math.pow(0.5 + 0.5 * Math.sin(this.time * 2.1 + p.phase), 2);
        ctx.fillStyle = `rgba(190, 242, 100, ${opa * pulse * 0.25})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.size * 3.2, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillStyle = `rgba(236, 252, 203, ${opa * pulse})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.size * 0.8, 0, Math.PI * 2);
        ctx.fill();
      } else if (k === 8) {
        ctx.strokeStyle = `rgba(241, 245, 249, ${opa * 0.72})`;
        ctx.lineWidth = 0.85;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y);
        ctx.lineTo(p.x + Math.sin(p.angle) * 5, p.y + 6);
        ctx.stroke();
        ctx.fillStyle = `rgba(255, 255, 255, ${opa * 0.82})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, 1.8 * szMul, 0, Math.PI * 2);
        ctx.fill();
      } else if (k === 9) {
        const r = (10 + p.size * 5.2) * szMul;
        const c = p.hueShift < 0.5 ? '253, 186, 116' : '254, 240, 138';
        ctx.fillStyle = `rgba(${c}, ${opa * 0.14})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, r, 0, Math.PI * 2);
        ctx.fill();
        ctx.strokeStyle = `rgba(${c}, ${opa * 0.22})`;
        ctx.lineWidth = 1;
        ctx.stroke();
      } else {
        const tw = 0.35 + 0.65 * Math.abs(Math.sin(this.time * 2.5 + p.phase));
        ctx.fillStyle = `rgba(224, 242, 254, ${opa * tw * 0.7})`;
        ctx.fillRect(p.x, p.y, 1.6, 1.6);
      }
    }

    for (const m of this.meteors) {
      const a = m.life / m.maxLife;
      const g = ctx.createLinearGradient(m.x, m.y, m.x - m.vx * 0.14, m.y - m.vy * 0.14);
      g.addColorStop(0, `rgba(240, 249, 255, ${a})`);
      g.addColorStop(1, 'rgba(125, 211, 252, 0)');
      ctx.strokeStyle = g;
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(m.x, m.y);
      ctx.lineTo(m.x - m.vx * 0.14, m.y - m.vy * 0.14);
      ctx.stroke();
    }

    for (const c of this.clumps) {
      ctx.fillStyle = `rgba(241, 248, 255, ${c.alpha})`;
      ctx.beginPath();
      ctx.arc(c.x, c.y, c.r, 0, Math.PI * 2);
      ctx.fill();
    }
    for (const sh of this.icicleShards) {
      ctx.save();
      ctx.translate(sh.x, sh.y);
      ctx.rotate(sh.angle);
      ctx.fillStyle = `rgba(186, 230, 253, ${sh.alpha})`;
      ctx.fillRect(-1.2, -sh.len * 0.5, 2.4, sh.len);
      ctx.restore();
    }
    for (const sp of this.splashes) {
      ctx.fillStyle = `rgba(186, 230, 253, ${sp.life * 2.4})`;
      ctx.fillRect(sp.x, sp.y, 1.8, 1.8);
    }
    for (const rp of this.ripples) {
      ctx.strokeStyle = `rgba(186, 230, 253, ${rp.alpha * 0.72})`;
      ctx.lineWidth = 1.25;
      ctx.beginPath();
      ctx.arc(rp.x, rp.y, rp.r, 0, Math.PI * 2);
      ctx.stroke();
    }
    for (const bw of this.breezeWaves) {
      ctx.strokeStyle = `rgba(186, 230, 253, ${bw.alpha * 0.45})`;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.arc(bw.x, bw.y, bw.r, 0, Math.PI * 2);
      ctx.stroke();
    }

    if (this.state.windowDroplets && (k === 1 || k === 9)) {
      for (const d of this.droplets) {
        if (d.trailLen > 2) {
          ctx.strokeStyle = 'rgba(203, 232, 252, 0.14)';
          ctx.lineWidth = d.r * 0.8;
          ctx.beginPath();
          ctx.moveTo(d.x, d.y);
          ctx.lineTo(d.x, d.y - d.trailLen);
          ctx.stroke();
        }
        ctx.fillStyle = 'rgba(203, 232, 252, 0.30)';
        ctx.beginPath();
        ctx.arc(d.x, d.y, d.r, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillStyle = 'rgba(255, 255, 255, 0.58)';
        ctx.fillRect(d.x - d.r * 0.35, d.y - d.r * 0.35, 1, 1);
      }
    }
    ctx.restore();
  }

  _drawCornerFrost(ctx) {
    if (!this.state || !this.state.rimeFrost) return;
    if (!(this.state.kind === 0 || this.state.kind === 1 || this.state.kind === 6)) return;

    const fctx = this.frostCtx;
    fctx.clearRect(0, 0, this.w, this.h);

    const floorY = this.h - TASKBAR_H;
    const corners = [[0, 0], [this.w, 0], [0, floorY], [this.w, floorY]];
    for (const [cx, cy] of corners) {
      const r = 158;
      const g = fctx.createRadialGradient(cx, cy, 4, cx, cy, r);
      if (this.state.kind === 1) {
        g.addColorStop(0, 'rgba(186, 224, 248, 0.28)');
        g.addColorStop(0.55, 'rgba(165, 210, 242, 0.11)');
        g.addColorStop(1, 'rgba(165, 210, 242, 0)');
      } else {
        g.addColorStop(0, 'rgba(226, 244, 255, 0.48)');
        g.addColorStop(0.45, 'rgba(186, 230, 253, 0.20)');
        g.addColorStop(1, 'rgba(186, 230, 253, 0)');
      }
      fctx.fillStyle = g;
      fctx.beginPath();
      fctx.arc(cx, cy, r, 0, Math.PI * 2);
      fctx.fill();

      // Branching dendritic frost veins
      if (this.state.kind !== 1) {
        fctx.strokeStyle = 'rgba(224, 242, 254, 0.28)';
        fctx.lineWidth = 1;
        const dirX = cx === 0 ? 1 : -1;
        const dirY = cy === 0 ? 1 : -1;
        for (let b = 0; b < 6; b++) {
          const ang = b * 0.24 + 0.08;
          const len = 58 + (b % 3) * 26;
          const ex = cx + Math.cos(ang) * len * dirX;
          const ey = cy + Math.sin(ang) * len * dirY;
          fctx.beginPath();
          fctx.moveTo(cx, cy);
          fctx.lineTo(ex, ey);
          // Sub-branch crystal feather
          const mx = (cx + ex) * 0.58;
          const my = (cy + ey) * 0.58;
          fctx.moveTo(mx, my);
          fctx.lineTo(mx + Math.cos(ang + 0.45) * 18 * dirX, my + Math.sin(ang + 0.45) * 18 * dirY);
          fctx.moveTo(mx, my);
          fctx.lineTo(mx + Math.cos(ang - 0.45) * 18 * dirX, my + Math.sin(ang - 0.45) * 18 * dirY);
          fctx.stroke();
        }
      }
    }

    if (this.frostWipes.length > 0) {
      fctx.save();
      fctx.globalCompositeOperation = 'destination-out';
      for (const fw of this.frostWipes) {
        const remain = clamp(1 - fw.age / fw.maxAge, 0, 1);
        const rad = fw.r * (0.35 + 0.65 * remain);
        const g = fctx.createRadialGradient(fw.x, fw.y, 2, fw.x, fw.y, rad);
        g.addColorStop(0, `rgba(0,0,0,${remain})`);
        g.addColorStop(1, 'rgba(0,0,0,0)');
        fctx.fillStyle = g;
        fctx.beginPath();
        fctx.arc(fw.x, fw.y, rad, 0, Math.PI * 2);
        fctx.fill();
      }
      fctx.restore();
    }

    ctx.drawImage(this.frostCanvas, 0, 0);
  }

  _drawLightning(ctx) {
    const audioSky = (this.state && this.state.stormLightning && this.state.audioReactive)
      ? this.audioPulse * 0.24
      : 0;
    const totalFlash = Math.max(this.lightningFlash, audioSky);
    if (totalFlash <= 0.01) return;

    ctx.save();
    ctx.fillStyle = `rgba(219, 240, 255, ${totalFlash * 0.22})`;
    ctx.fillRect(0, 0, this.w, this.h);

    if (this.lightningFlash > 0.22) {
      ctx.strokeStyle = `rgba(240, 249, 255, ${this.lightningFlash})`;
      ctx.shadowColor = 'rgba(125, 211, 252, 0.85)';
      ctx.shadowBlur = 12;
      for (const seg of this.lightningBolts) {
        ctx.lineWidth = seg.w;
        ctx.beginPath();
        ctx.moveTo(seg.x1, seg.y1);
        ctx.lineTo(seg.x2, seg.y2);
        ctx.stroke();
      }
    }
    ctx.restore();
  }

  _drawZenHud(ctx) {
    if (!this.zenMode) {
      this.zenHitAreas = {};
      return;
    }
    const cx = this.w * 0.5;
    const baseBottom = this.h;
    const cy = baseBottom * 0.42;
    const p = this.pomodoro;
    const s = this.state || {};
    const mins = String(Math.floor(p.remainingSec / 60)).padStart(2, '0');
    const secs = String(p.remainingSec % 60).padStart(2, '0');

    ctx.save();
    // Optional calm contrast dim overlay (matches real Rime zenDimWallpaper toggle!)
    if (s.zenDimWallpaper !== false) {
      ctx.fillStyle = 'rgba(7, 9, 14, 0.38)';
      ctx.fillRect(0, 0, this.w, baseBottom);
    }

    // Optional diorama strictly tucked to bottom-left (or far-right) with guaranteed clearance from centered dock!
    if (s.zenShowDiorama !== false && s.dioramaScene > 0 && this.w >= 680) {
      const scale = 2;
      const drawW = 96 * scale;
      const rawPos = s.dioramaPos ?? 0;
      const dx = (rawPos === 2) ? Math.round(this.w - drawW - 22) : 22;
      const dy = baseBottom - 64 * scale - 6;
      this.dioramaBounds = this.diorama.draw(ctx, s.dioramaScene, dx, dy, scale, this.time, this.lightningFlash);
    } else {
      this.dioramaBounds = null;
    }

    // 4-4-4-4 Box Breathing Pacer halo during Break
    const showBreath = (p.phase === 'break' && s.zenBreathingPacer !== false);
    const cycle = this.time % 16;
    let breathR = 110;
    let breathPhaseKey = 'breathInhale';
    if (cycle < 4) {
      breathR = 92 + (cycle / 4) * 34;
      breathPhaseKey = 'breathInhale';
    } else if (cycle < 8) {
      breathR = 126;
      breathPhaseKey = 'breathHold';
    } else if (cycle < 12) {
      breathR = 126 - ((cycle - 8) / 4) * 34;
      breathPhaseKey = 'breathExhale';
    } else {
      breathR = 92;
      breathPhaseKey = 'breathRest';
    }

    const accent = getComputedStyle(document.documentElement).getPropertyValue('--accent').trim() || '#7dd3fc';
    ctx.strokeStyle = showBreath ? 'rgba(125, 211, 252, 0.36)' : 'rgba(238, 242, 248, 0.14)';
    ctx.lineWidth = 1.5;
    ctx.beginPath();
    ctx.arc(cx, cy, showBreath ? breathR : 108, 0, Math.PI * 2);
    ctx.stroke();

    ctx.textAlign = 'center';
    ctx.fillStyle = 'rgba(238, 242, 248, 0.96)';
    ctx.font = '400 62px "Instrument Sans", "Segoe UI", sans-serif';
    ctx.fillText(`${mins}:${secs}`, cx, cy + 16);

    ctx.fillStyle = 'rgba(158, 168, 188, 0.88)';
    ctx.font = '400 12px "JetBrains Mono", monospace';
    const phaseLabel = p.phase === 'break'
      ? (this.callbacks.t ? `${this.callbacks.t('zenBreakLabel')} · ${this.callbacks.t(breathPhaseKey)}` : 'Break')
      : (this.callbacks.t ? this.callbacks.t('zenFocusLabel') : 'Focus session');
    ctx.fillText(phaseLabel, cx, cy - 42);

    const prog = 1 - p.remainingSec / Math.max(1, p.totalSec);
    ctx.fillStyle = 'rgba(238, 242, 248, 0.14)';
    ctx.fillRect(cx - 88, cy + 38, 176, 2);
    ctx.fillStyle = accent;
    ctx.fillRect(cx - 88, cy + 38, 176 * clamp(prog, 0, 1), 2);

    for (let d = 0; d < 4; d++) {
      const dx = cx + (d - 1.5) * 14;
      ctx.fillStyle = d < p.completed ? accent : 'rgba(238, 242, 248, 0.22)';
      ctx.beginPath();
      ctx.arc(dx, cy + 56, 3, 0, Math.PI * 2);
      ctx.fill();
    }

    // Floating SMTC Media Pill + Ghost Control Dock (cleanly centered at bottom, zero overlap!)
    ctx.globalAlpha = clamp(this.zenDockAlpha, 0.26, 1);
    const track = TRACKS[this.media.trackIdx];
    ctx.fillStyle = 'rgba(184, 181, 190, 0.88)';
    ctx.font = '400 11.5px "Instrument Sans", sans-serif';
    ctx.fillText(`${track.title} · ${track.artist}`, cx, baseBottom - 102);

    // Media transport pill
    const mbW = 128, mbH = 28;
    const mbX = cx - mbW * 0.5, mbY = baseBottom - 92;
    ctx.fillStyle = 'rgba(15, 19, 29, 0.88)';
    this._roundRect(ctx, mbX, mbY, mbW, mbH, 9);
    ctx.fill();
    ctx.strokeStyle = 'rgba(238, 242, 248, 0.14)';
    ctx.stroke();

    const mLabels = ['⏮', this.media.playing ? '❚❚' : '▶', '⏭'];
    const mKeys = ['mediaPrev', 'mediaPlay', 'mediaNext'];
    for (let i = 0; i < 3; i++) {
      const bx = mbX + 4 + i * 40;
      this.zenHitAreas[mKeys[i]] = { x: bx, y: mbY + 3, w: 38, h: mbH - 6 };
      ctx.fillStyle = 'rgba(238, 242, 248, 0.90)';
      ctx.font = '500 11px "Instrument Sans", sans-serif';
      ctx.fillText(mLabels[i], bx + 19, mbY + 18);
    }

    // Ghost Control Dock (Start/Pause · Skip · Exit Zen)
    const dkW = 256, dkH = 34;
    const dkX = cx - dkW * 0.5, dkY = baseBottom - 54;
    ctx.fillStyle = 'rgba(15, 19, 29, 0.90)';
    this._roundRect(ctx, dkX, dkY, dkW, dkH, 10);
    ctx.fill();
    ctx.strokeStyle = 'rgba(238, 242, 248, 0.16)';
    ctx.stroke();

    const dBtns = [
      { key: 'playPause', label: p.running ? (this.lang === 'tr' ? 'Duraklat' : 'Pause') : (this.lang === 'tr' ? 'Başlat' : 'Start') },
      { key: 'skipPhase', label: this.lang === 'tr' ? 'Aşamayı geç' : 'Next phase' },
      { key: 'exitZen', label: this.lang === 'tr' ? 'Çıkış (Esc)' : 'Exit (Esc)' }
    ];
    const bw = (dkW - 12) / 3;
    dBtns.forEach((b, i) => {
      const bx = dkX + 6 + i * bw;
      this.zenHitAreas[b.key] = { x: bx, y: dkY + 4, w: bw, h: dkH - 8 };
      ctx.fillStyle = i === 0 ? accent : 'rgba(238, 242, 248, 0.88)';
      ctx.font = '500 11px "Instrument Sans", sans-serif';
      ctx.fillText(b.label, bx + bw * 0.5, dkY + 21);
    });

    ctx.restore();
  }

  _drawTaskbar(ctx) {
    const y = this.h - TASKBAR_H;
    this._drawSnowRidge(ctx, 0, y + 1, this.w, this.floorSnow, false);

    // Taskbar pixel-art diorama with Left / Center / Right placement + subtle audio bounce
    if (this.state && this.state.dioramaScene > 0) {
      const scale = this.w < 640 ? 1.5 : 2;
      const drawW = 96 * scale;
      // Keep centered Zen Ghost Control Dock & SMTC bar completely unobstructed in Zen mode
      const rawPos = this.state.dioramaPos ?? 0;
      const pos = (this.zenMode && rawPos === 1) ? 0 : rawPos;
      const dx = pos === 1
        ? Math.round((this.w - drawW) * 0.5)
        : pos === 2
          ? Math.round(this.w - drawW - 22)
          : 22;
      const audioLift = this.state.audioReactive ? Math.round(this.audioPulse * 4) : 0;
      const dy = y - 64 * scale + 2 - audioLift;
      this.dioramaBounds = this.diorama.draw(ctx, this.state.dioramaScene, dx, dy, scale, this.time, this.lightningFlash);
    } else {
      this.dioramaBounds = null;
    }

    ctx.save();
    ctx.fillStyle = 'rgba(13, 17, 26, 0.92)';
    ctx.fillRect(0, y, this.w, TASKBAR_H);
    ctx.strokeStyle = 'rgba(238, 242, 248, 0.08)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(0, y + 0.5);
    ctx.lineTo(this.w, y + 0.5);
    ctx.stroke();

    const mid = this.w * 0.5;
    const iy = y + 11;
    ctx.fillStyle = '#7dd3fc';
    ctx.fillRect(mid - 42, iy, 7, 7);
    ctx.fillRect(mid - 33, iy, 7, 7);
    ctx.fillRect(mid - 42, iy + 9, 7, 7);
    ctx.fillRect(mid - 33, iy + 9, 7, 7);

    ctx.fillStyle = 'rgba(238, 242, 248, 0.22)';
    this._roundRect(ctx, mid - 12, iy, 16, 16, 4); ctx.fill();
    this._roundRect(ctx, mid + 14, iy, 16, 16, 4); ctx.fill();
    this._roundRect(ctx, mid + 40, iy, 16, 16, 4); ctx.fill();

    ctx.fillStyle = '#7dd3fc';
    ctx.fillRect(mid - 8, y + TASKBAR_H - 4, 8, 2);

    const now = new Date();
    const tStr = `${String(now.getHours()).padStart(2, '0')}:${String(now.getMinutes()).padStart(2, '0')}`;
    ctx.fillStyle = 'rgba(220, 228, 240, 0.85)';
    ctx.font = '400 11px "JetBrains Mono", monospace';
    ctx.textAlign = 'right';
    ctx.fillText(tStr, this.w - 14, y + 23);

    // Interactive Rime system tray snowflake
    const sx = this.w - 66;
    const sy = y + 19;
    this.trayIconRect = { x: sx - 12, y: y + 4, w: 24, h: TASKBAR_H - 8 };
    ctx.strokeStyle = this.paused ? 'rgba(158, 168, 188, 0.5)' : '#7dd3fc';
    ctx.lineWidth = 1.25;
    ctx.beginPath();
    ctx.moveTo(sx, sy - 5); ctx.lineTo(sx, sy + 5);
    ctx.moveTo(sx - 4.3, sy - 2.5); ctx.lineTo(sx + 4.3, sy + 2.5);
    ctx.moveTo(sx + 4.3, sy - 2.5); ctx.lineTo(sx - 4.3, sy + 2.5);
    ctx.stroke();

    ctx.restore();
  }

  _roundRect(ctx, x, y, w, h, r) {
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.lineTo(x + w - r, y);
    ctx.quadraticCurveTo(x + w, y, x + w, y + r);
    ctx.lineTo(x + w, y + h - r);
    ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h);
    ctx.lineTo(x + r, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - r);
    ctx.lineTo(x, y + r);
    ctx.quadraticCurveTo(x, y, x + r, y);
    ctx.closePath();
  }

  _roundRectTop(ctx, x, y, w, h, r) {
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.lineTo(x + w - r, y);
    ctx.quadraticCurveTo(x + w, y, x + w, y + r);
    ctx.lineTo(x + w, y + h);
    ctx.lineTo(x, y + h);
    ctx.lineTo(x, y + r);
    ctx.quadraticCurveTo(x, y, x + r, y);
    ctx.closePath();
  }

  render() {
    const ctx = this.ctx;
    ctx.save();
    ctx.scale(this.dpr, this.dpr);

    const desktopOnly = this.state && this.state.targetMode === 2 && !this.zenMode;

    this._drawWallpaper(ctx);
    if (this.state && this.state.kind === 6) {
      this._drawAurora(ctx);
    }
    // Desktop-only clock & weather widget strictly BEHIND open windows (1:1 with real Rime!)
    this._drawDesktopWidget(ctx);
    this._drawAudioVisualizer(ctx);

    if (desktopOnly) {
      // Desktop Only Mode: weather renders strictly BEHIND open windows!
      this._drawParticles(ctx);
      this._drawCornerFrost(ctx);
      this._drawLightning(ctx);
      this._drawSimulatedWindows(ctx, false);
    } else {
      // Desktop Wide / Single Window Mode: weather interacts with & sits over window edges!
      this._drawSimulatedWindows(ctx, true);
      this._drawParticles(ctx);
      this._drawCornerFrost(ctx);
      this._drawLightning(ctx);
    }

    if (!this.zenMode) {
      this._drawTaskbar(ctx);
    } else {
      this.trayIconRect = null;
      this._drawZenHud(ctx);
    }

    ctx.restore();
  }
}
