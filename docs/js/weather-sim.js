// Live 60fps HTML5 Canvas interactive Windows 11 desktop simulator for Rime.
// Simulates real 2px snow heightmaps on draggable windows, clump shedding, snappable icicles,
// interactive corner frost wipe & dendritic recrystallization, 10 weather engines,
// taskbar pixel-art dioramas, editorial desktop widget, and Zen Focus + Box Breathing mode.

import { PixelDioramaRenderer } from './dioramas.js';

const BIN_W = 4;
const TASKBAR_H = 38;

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
    this.pomodoro = {
      running: false,
      phase: 'focus', // 'focus' | 'break'
      remainingSec: 25 * 60,
      totalSec: 25 * 60,
      completed: 1
    };

    // Draggable simulated desktop windows
    this.windows = [
      {
        id: 'code',
        titleKey: 'winCodeTitle',
        x: 78, y: 126, w: 356, h: 244,
        snow: [],
        icicles: []
      },
      {
        id: 'notes',
        titleKey: 'winNotesTitle',
        x: 472, y: 192, w: 238, h: 178,
        snow: [],
        icicles: []
      }
    ];
    this.floorSnow = [];
    this.dragState = null;

    // Interactive particle pools
    this.particles = [];
    this.clumps = [];
    this.splashes = [];
    this.ripples = [];
    this.droplets = [];
    this.meteors = [];
    this.icicleShards = [];
    this.frostWipes = []; // { x, y, r, age, maxAge }
    this.dioramaBounds = null;

    // Lightning state
    this.lightningFlash = 0;
    this.lightningBolts = [];
    this.lightningCooldown = 4.2;

    // Cursor tracking
    this.cursor = { x: -999, y: -999, vx: 0, vy: 0, inside: false };
    this.time = 0;
    this.lastFrame = 0;
    this.rafId = 0;
    this.reducedMotion = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    this.fpsSmoothed = 60;

    // Static background starfield
    this.bgStars = Array.from({ length: 58 }, (_, i) => ({
      nx: ((i * 73 + 19) % 100) / 100,
      ny: ((i * 41 + 7) % 58) / 100,
      r: (i % 3 === 0) ? 1.3 : 0.8,
      phase: i * 0.9
    }));

    this._initFrostMask();
    this._bindEvents();
    this.resize();
  }

  _initFrostMask() {
    this.frostCanvas = document.createElement('canvas');
    this.frostCtx = this.frostCanvas.getContext('2d');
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

    // Responsive window placement on resize
    const scaleX = this.w / 960;
    const scaleY = this.h / 560;
    if (this.w < 640) {
      this.windows[0].w = Math.min(310, this.w - 48);
      this.windows[0].h = 196;
      this.windows[0].x = Math.round((this.w - this.windows[0].w) * 0.5);
      this.windows[0].y = 128;
      this.windows[1].w = Math.min(220, this.w - 64);
      this.windows[1].h = 148;
      this.windows[1].x = Math.round(this.w - this.windows[1].w - 20);
      this.windows[1].y = Math.max(240, this.h - TASKBAR_H - 180);
    } else {
      this.windows[0].w = Math.round(clamp(356 * scaleX, 270, 380));
      this.windows[0].h = Math.round(clamp(238 * scaleY, 195, 255));
      this.windows[0].x = Math.round(clamp(this.windows[0].x, 24, this.w - this.windows[0].w - 24));
      this.windows[0].y = Math.round(clamp(this.windows[0].y, 76, this.h - TASKBAR_H - this.windows[0].h - 32));

      this.windows[1].w = Math.round(clamp(232 * scaleX, 195, 255));
      this.windows[1].h = Math.round(clamp(168 * scaleY, 145, 185));
      this.windows[1].x = Math.round(clamp(this.windows[1].x, 24, this.w - this.windows[1].w - 24));
      this.windows[1].y = Math.round(clamp(this.windows[1].y, 76, this.h - TASKBAR_H - this.windows[1].h - 32));
    }

    this._initSnowSurfaces(true);
    this._seedDroplets();
  }

  _initSnowSurfaces(seedInitial = false) {
    const floorCols = Math.max(8, Math.ceil(this.w / BIN_W));
    const oldFloor = this.floorSnow;
    this.floorSnow = new Float32Array(floorCols);
    for (let i = 0; i < floorCols; i++) {
      if (oldFloor.length && i < oldFloor.length) {
        this.floorSnow[i] = oldFloor[i];
      } else if (seedInitial) {
        const wave = Math.sin(i * 0.08) * 2.2 + Math.cos(i * 0.21) * 1.1;
        this.floorSnow[i] = clamp(4.2 + wave, 1.5, 9.0);
      }
    }

    for (const win of this.windows) {
      const cols = Math.max(8, Math.ceil(win.w / BIN_W));
      const oldSnow = win.snow;
      win.snow = new Float32Array(cols);
      for (let i = 0; i < cols; i++) {
        if (oldSnow.length && i < oldSnow.length) {
          win.snow[i] = oldSnow[i];
        } else if (seedInitial) {
          const edgeFade = Math.sin((i / (cols - 1)) * Math.PI);
          const lump = Math.sin(i * 0.16 + win.x) * 1.8 + Math.cos(i * 0.37) * 0.9;
          win.snow[i] = clamp((6.8 + lump) * Math.pow(edgeFade, 0.35), 0, 12.5);
        }
      }
      // Build hanging icicles beneath window bottom edge
      const icicleCount = Math.floor(win.w / 34);
      win.icicles = Array.from({ length: icicleCount }, (_, idx) => ({
        relX: 18 + idx * 32 + ((idx * 17) % 13),
        len: 10 + ((idx * 29 + 7) % 17),
        targetLen: 12 + ((idx * 23 + 5) % 15),
        w: 3.5 + (idx % 3) * 0.9,
        snapped: false
      }));
    }
  }

  _seedDroplets() {
    this.droplets = Array.from({ length: 46 }, () => ({
      x: Math.random() * this.w,
      y: Math.random() * (this.h - TASKBAR_H),
      r: 1.4 + Math.random() * 2.4,
      vy: 0,
      wait: Math.random() * 3.5
    }));
  }

  setState(nextState) {
    const prevKind = this.state ? this.state.kind : -1;
    this.state = { ...nextState };
    if (prevKind !== this.state.kind) {
      this._repopulateParticles();
      if (this.state.kind === 0) {
        // Light starter snow on window edges when switching to snow so user immediately sees it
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

  meltSnow() {
    for (const win of this.windows) {
      this._shedWindowSnow(win, 0.85, 0, 20);
      win.snow.fill(0);
      for (const ic of win.icicles) {
        if (!ic.snapped) {
          this._spawnIcicleShards(win.x + ic.relX, win.y + win.h, ic.len);
          ic.snapped = true;
          ic.len = 0;
        }
      }
    }
    this.floorSnow.fill(0);
  }

  triggerLightning() {
    this.lightningFlash = 0.95;
    this.lightningBolts = [];
    const startX = this.w * (0.22 + Math.random() * 0.56);
    const segs = [];
    let x = startX;
    let y = 0;
    const targetY = this.h * (0.58 + Math.random() * 0.25);
    while (y < targetY) {
      const nx = x + (Math.random() - 0.5) * 44;
      const ny = y + 18 + Math.random() * 28;
      segs.push({ x1: x, y1: y, x2: nx, y2: ny, w: 2.3 });
      if (Math.random() < 0.28) {
        let bx = nx, by = ny;
        for (let k = 0; k < 3; k++) {
          const bnx = bx + (Math.random() - 0.5) * 36;
          const bny = by + 16 + Math.random() * 18;
          segs.push({ x1: bx, y1: by, x2: bnx, y2: bny, w: 1.1 });
          bx = bnx;
          by = bny;
        }
      }
      x = nx;
      y = ny;
    }
    this.lightningBolts = segs;
    this.lightningCooldown = 4.2 + Math.random() * 5.0;
    if (this.dsp) this.dsp.playThunder();
  }

  _targetParticleCount() {
    if (!this.state) return 180;
    const base = Math.round((this.state.particleCount / 1500) * 280) + 40;
    const k = this.state.kind;
    if (k === 9) return clamp(Math.round(base * 0.25), 18, 52); // Bokeh
    if (k === 7) return clamp(Math.round(base * 0.35), 24, 70); // Fireflies
    if (k === 6) return clamp(Math.round(base * 0.45), 36, 95); // Aurora stars
    if (k === 8) return clamp(Math.round(base * 0.38), 26, 72); // Dandelion
    if (k === 2 || k === 3) return clamp(Math.round(base * 0.45), 32, 110); // Leaves / Sakura
    return clamp(base, 48, 320);
  }

  _spawnParticle(randomY = false) {
    const k = this.state ? this.state.kind : 0;
    const depth = 0.45 + Math.random() * 0.75;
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
      spin: (Math.random() - 0.5) * 3.2,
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
      if (h > 1.2 && Math.random() < fraction) {
        const drop = h * (0.45 + Math.random() * 0.45);
        win.snow[i] = Math.max(0, h - drop);
        this.clumps.push({
          x: win.x + i * BIN_W,
          y: win.y - h * 0.4,
          vx: inheritVx * 0.35 + (Math.random() - 0.5) * 48,
          vy: inheritVy * 0.25 - 12 - Math.random() * 26,
          r: clamp(1.8 + drop * 0.25, 1.8, 5.2),
          alpha: 0.92
        });
      }
    }
  }

  _spawnIcicleShards(x, y, len) {
    for (let i = 0; i < 6; i++) {
      this.icicleShards.push({
        x: x + (Math.random() - 0.5) * 4,
        y: y + Math.random() * len,
        vx: (Math.random() - 0.5) * 85,
        vy: -15 + Math.random() * 45,
        len: 3 + Math.random() * 6,
        angle: Math.random() * Math.PI,
        spin: (Math.random() - 0.5) * 10,
        alpha: 0.95
      });
    }
  }

  _isInFrostCorner(x, y) {
    const rx = Math.min(x, this.w - x);
    const ry = Math.min(y, this.h - TASKBAR_H - y);
    return rx < 165 && ry < 140 && (rx * rx + ry * ry) < (165 * 165);
  }

  _getPointerPos(e) {
    const rect = this.canvas.getBoundingClientRect();
    return {
      x: (e.clientX - rect.left),
      y: (e.clientY - rect.top)
    };
  }

  _bindEvents() {
    this.canvas.addEventListener('pointerdown', (e) => {
      const p = this._getPointerPos(e);

      // 1. Check taskbar diorama click
      if (this.dioramaBounds) {
        const b = this.dioramaBounds;
        if (p.x >= b.x && p.x <= b.x + b.w && p.y >= b.y && p.y <= b.y + b.h) {
          this.diorama.triggerReaction();
          this.ripples.push({ x: p.x, y: p.y, r: 4, maxR: 48, alpha: 0.75 });
          if (this.dsp) this.dsp.playChime();
          return;
        }
      }

      if (!this.zenMode) {
        // 2. Check hanging icicle click (snap!)
        if (this.state && this.state.icicles && this.state.kind === 0) {
          for (let wIdx = this.windows.length - 1; wIdx >= 0; wIdx--) {
            const win = this.windows[wIdx];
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

        // 3. Check window title bar drag (top-most window first)
        for (let wIdx = this.windows.length - 1; wIdx >= 0; wIdx--) {
          const win = this.windows[wIdx];
          if (p.x >= win.x && p.x <= win.x + win.w && p.y >= win.y && p.y <= win.y + 34) {
            // Bring to front
            this.windows.splice(wIdx, 1);
            this.windows.push(win);
            this.dragState = {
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
        }
      }

      // 4. Desktop click ripple
      if (this.state && this.state.clickRipple) {
        this.ripples.push({ x: p.x, y: p.y, r: 4, maxR: 68, alpha: 0.72 });
      }
    });

    this.canvas.addEventListener('pointermove', (e) => {
      const p = this._getPointerPos(e);
      this.cursor.vx = (p.x - this.cursor.x) * 14;
      this.cursor.vy = (p.y - this.cursor.y) * 14;
      this.cursor.x = p.x;
      this.cursor.y = p.y;
      this.cursor.inside = true;

      if (this.dragState) {
        const win = this.dragState.win;
        const nx = clamp(p.x - this.dragState.offsetX, 14, this.w - win.w - 14);
        const ny = clamp(p.y - this.dragState.offsetY, 44, this.h - TASKBAR_H - win.h - 14);
        const dx = nx - this.dragState.lastX;
        const dy = ny - this.dragState.lastY;
        const speed = Math.hypot(dx, dy);
        win.x = nx;
        win.y = ny;
        this.dragState.lastX = nx;
        this.dragState.lastY = ny;

        if (speed > 4.5 && this.state && this.state.kind === 0) {
          this._shedWindowSnow(win, clamp(speed * 0.025, 0.08, 0.45), dx * 16, dy * 16);
        }
        return;
      }

      // Interactive corner frost wipe!
      if (this.state && this.state.rimeFrost && (this.state.kind === 0 || this.state.kind === 1 || this.state.kind === 6)) {
        if (this._isInFrostCorner(p.x, p.y)) {
          this.frostWipes.push({ x: p.x, y: p.y, r: 30, age: 0, maxAge: 10.0 });
          if (this.frostWipes.length > 90) this.frostWipes.shift();
          if (this.dsp && Math.hypot(this.cursor.vx, this.cursor.vy) > 90) {
            this.dsp.playFrostBrush();
          }
        }
      }

      // Hover cursor affordance over window titlebars or icicles
      if (!this.zenMode) {
        let overTitle = false;
        let overIcicle = false;
        for (const win of this.windows) {
          if (p.x >= win.x && p.x <= win.x + win.w && p.y >= win.y && p.y <= win.y + 34) {
            overTitle = true;
          }
          if (this.state && this.state.icicles && this.state.kind === 0) {
            for (const ic of win.icicles) {
              if (!ic.snapped && ic.len >= 5 && Math.abs(p.x - (win.x + ic.relX)) < 11 &&
                  p.y >= win.y + win.h - 3 && p.y <= win.y + win.h + ic.len + 8) {
                overIcicle = true;
              }
            }
          }
        }
        if (overIcicle) this.canvas.style.cursor = 'pointer';
        else if (overTitle) this.canvas.style.cursor = 'grab';
        else this.canvas.style.cursor = 'default';
      } else {
        this.canvas.style.cursor = 'default';
      }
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
      this.update(this.reducedMotion ? dt * 0.25 : dt);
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
    const windBase = s.windDirection * 110 + Math.sin(this.time * 0.9) * s.gustiness * 65;
    const speedMul = s.fallSpeed;
    const floorY = this.h - TASKBAR_H;

    // 1. Update main weather particles
    for (let i = 0; i < this.particles.length; i++) {
      const p = this.particles[i];
      if (k === 1) {
        // Rain streaks
        p.x += (windBase * 1.15) * dt * p.depth;
        p.y += (390 * speedMul) * dt * p.depth;
      } else if (k === 4) {
        // Night Embers rising
        p.x += (windBase * 0.55 + Math.sin(this.time * 2.2 + p.phase) * 24) * dt;
        p.y -= (46 * speedMul * p.depth) * dt;
      } else if (k === 7) {
        // Fireflies wandering
        p.x += (Math.sin(this.time * 0.9 + p.phase) * 22 + windBase * 0.1) * dt;
        p.y += Math.cos(this.time * 0.75 + p.phase * 1.3) * 16 * dt;
      } else if (k === 9) {
        // Bokeh slow drift
        p.x += (windBase * 0.16 + Math.sin(this.time * 0.35 + p.phase) * 8) * dt;
        p.y -= (9 * speedMul * p.depth) * dt;
      } else if (k === 6) {
        // Aurora ambient shimmer dust
        p.x += (windBase * 0.18 + Math.sin(this.time * 0.6 + p.phase) * 10) * dt;
        p.y += (12 * speedMul * p.depth) * dt;
      } else {
        // Snow, Leaves, Sakura, Dandelion, Starfall dust
        const flutter = (k === 2 || k === 3 || k === 8) ? 34 : 18;
        p.x += (windBase * 0.65 + Math.sin(this.time * 1.7 + p.phase) * flutter) * dt * p.depth;
        p.y += ((k === 0 ? 52 : 38) * speedMul) * dt * p.depth;
        p.angle += p.spin * dt;
      }

      // Cursor wind interaction
      if (s.cursorWind && this.cursor.inside) {
        const dx = p.x - this.cursor.x;
        const dy = p.y - this.cursor.y;
        const d2 = dx * dx + dy * dy;
        if (d2 < 7800 && d2 > 1) {
          const force = (1 - Math.sqrt(d2) / 88) * 180 * dt;
          p.x += (dx / Math.sqrt(d2)) * force + this.cursor.vx * 0.012;
          p.y += (dy / Math.sqrt(d2)) * force * 0.65;
        }
      }

      // Snow accumulation & Rain splash collision with windows + taskbar
      let collided = false;
      if ((k === 0 || k === 1) && !this.zenMode) {
        for (let wIdx = this.windows.length - 1; wIdx >= 0; wIdx--) {
          const win = this.windows[wIdx];
          if (p.x >= win.x + 2 && p.x <= win.x + win.w - 2 &&
              p.y >= win.y - 6 && p.y <= win.y + 8) {
            if (k === 0) {
              const col = clamp(Math.floor((p.x - win.x) / BIN_W), 0, win.snow.length - 1);
              win.snow[col] = Math.min(18, win.snow[col] + 0.55 * s.accumSpeed);
              if (col > 0) win.snow[col - 1] = Math.min(18, win.snow[col - 1] + 0.25);
              if (col + 1 < win.snow.length) win.snow[col + 1] = Math.min(18, win.snow[col + 1] + 0.25);
            } else if (Math.random() < 0.35) {
              this.splashes.push({ x: p.x, y: win.y, vx: (Math.random() - 0.5) * 42, vy: -24 - Math.random() * 26, life: 0.28 });
            }
            collided = true;
            break;
          }
        }
      }

      if (!collided && (k === 0 || k === 1) && p.y >= floorY - 2) {
        if (k === 0) {
          const col = clamp(Math.floor(p.x / BIN_W), 0, this.floorSnow.length - 1);
          this.floorSnow[col] = Math.min(16, this.floorSnow[col] + 0.42 * s.accumSpeed);
        } else if (Math.random() < 0.4) {
          this.splashes.push({ x: p.x, y: floorY, vx: (Math.random() - 0.5) * 48, vy: -28 - Math.random() * 28, life: 0.3 });
        }
        collided = true;
      }

      // Wrap / respawn bounds
      if (collided || p.y > floorY + 24 || p.y < -80 || p.x < -120 || p.x > this.w + 120) {
        const fresh = this._spawnParticle(false);
        if (k === 7 || k === 9) {
          fresh.y = k === 9 ? floorY + 14 : Math.random() * (floorY - 20);
          fresh.x = Math.random() * this.w;
        }
        this.particles[i] = fresh;
      }
    }

    // 2. Smooth snow heightmap relaxation & gradual icicle regrowth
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
        if (s.icicles) {
          for (const ic of win.icicles) {
            if (ic.snapped && Math.random() < 0.004) ic.snapped = false;
            if (!ic.snapped && ic.len < ic.targetLen) ic.len += dt * 1.4;
          }
        }
      }
    } else {
      // Gently melt existing snow when switched away from snow
      for (let i = 0; i < this.floorSnow.length; i++) this.floorSnow[i] = Math.max(0, this.floorSnow[i] - dt * 3.8);
      for (const win of this.windows) {
        for (let i = 0; i < win.snow.length; i++) win.snow[i] = Math.max(0, win.snow[i] - dt * 4.2);
      }
    }

    // 3. Falling shed snow clumps
    for (let i = this.clumps.length - 1; i >= 0; i--) {
      const c = this.clumps[i];
      c.vy += 320 * dt;
      c.x += c.vx * dt;
      c.y += c.vy * dt;
      c.alpha -= dt * 0.65;
      if (c.y >= floorY || c.alpha <= 0) this.clumps.splice(i, 1);
    }

    // 4. Snapped icicle shards
    for (let i = this.icicleShards.length - 1; i >= 0; i--) {
      const sh = this.icicleShards[i];
      sh.vy += 460 * dt;
      sh.x += sh.vx * dt;
      sh.y += sh.vy * dt;
      sh.angle += sh.spin * dt;
      sh.alpha -= dt * 0.9;
      if (sh.y >= floorY || sh.alpha <= 0) this.icicleShards.splice(i, 1);
    }

    // 5. Rain splashes
    for (let i = this.splashes.length - 1; i >= 0; i--) {
      const sp = this.splashes[i];
      sp.vy += 280 * dt;
      sp.x += sp.vx * dt;
      sp.y += sp.vy * dt;
      sp.life -= dt;
      if (sp.life <= 0) this.splashes.splice(i, 1);
    }

    // 6. Click ripples
    for (let i = this.ripples.length - 1; i >= 0; i--) {
      const rp = this.ripples[i];
      rp.r += 110 * dt;
      rp.alpha -= dt * 1.15;
      if (rp.alpha <= 0 || rp.r > rp.maxR) this.ripples.splice(i, 1);
    }

    // 7. Window condensation droplets
    if (s.windowDroplets && k === 1) {
      for (const d of this.droplets) {
        d.wait -= dt;
        if (d.wait <= 0) {
          d.vy = Math.min(85, d.vy + 42 * dt);
          d.y += d.vy * dt;
          if (d.y > floorY) {
            d.y = Math.random() * 60;
            d.x = Math.random() * this.w;
            d.vy = 0;
            d.wait = 1.5 + Math.random() * 4;
          }
        }
      }
    }

    // 8. Starfall meteors
    if (k === 5) {
      if (Math.random() < dt * 1.45 && this.meteors.length < 4) {
        this.meteors.push({
          x: Math.random() * this.w * 0.85 + this.w * 0.1,
          y: Math.random() * this.h * 0.28,
          vx: 360 + Math.random() * 190,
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

    // 9. Lightning timer & decay
    if (this.lightningFlash > 0) {
      this.lightningFlash = Math.max(0, this.lightningFlash - dt * 2.6);
    }
    if (s.stormLightning) {
      this.lightningCooldown -= dt;
      if (this.lightningCooldown <= 0) {
        this.triggerLightning();
      }
    }

    // 10. Frost wipe dendritic recrystallization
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
      // Kyoto dusk twilight
      g.addColorStop(0, '#0e0c18');
      g.addColorStop(0.55, '#191626');
      g.addColorStop(1, '#12131c');
    } else if (k === 9 || pal === 5) {
      // Warm midnight cafe
      g.addColorStop(0, '#0e0c0b');
      g.addColorStop(0.55, '#1a1512');
      g.addColorStop(1, '#100e0d');
    } else if (k === 1 && pal === 3) {
      // Tokyo 2AM
      g.addColorStop(0, '#080912');
      g.addColorStop(0.55, '#101424');
      g.addColorStop(1, '#0b0e18');
    } else {
      // Deep alpine night (signature Rime backdrop)
      g.addColorStop(0, '#070b13');
      g.addColorStop(0.52, '#0d1726');
      g.addColorStop(1, '#0b121d');
    }
    ctx.fillStyle = g;
    ctx.fillRect(0, 0, this.w, this.h);

    // Subtle stars
    for (const st of this.bgStars) {
      const a = 0.22 + 0.45 * Math.abs(Math.sin(this.time * 0.9 + st.phase));
      ctx.fillStyle = `rgba(226, 238, 255, ${a})`;
      ctx.fillRect(st.nx * this.w, st.ny * this.h, st.r, st.r);
    }

    // Layered nocturnal alpine ridges
    const drawRidge = (pts, color) => {
      ctx.fillStyle = color;
      ctx.beginPath();
      ctx.moveTo(0, this.h);
      for (const [nx, ny] of pts) {
        ctx.lineTo(nx * this.w, ny * this.h);
      }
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
    const bands = [
      { y: 0.20, amp: 28, freq: 0.0045, speed: 0.42, c1: 'rgba(52, 211, 153, 0.26)', c2: 'rgba(56, 189, 248, 0.0)' },
      { y: 0.28, amp: 22, freq: 0.0062, speed: -0.34, c1: 'rgba(56, 189, 248, 0.22)', c2: 'rgba(125, 211, 252, 0.0)' },
      { y: 0.16, amp: 34, freq: 0.0036, speed: 0.26, c1: 'rgba(110, 231, 183, 0.18)', c2: 'rgba(52, 211, 153, 0.0)' }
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

    ctx.save();
    ctx.fillStyle = 'rgba(238, 242, 248, 0.90)';
    ctx.font = '400 34px "Instrument Sans", "Segoe UI", sans-serif';
    ctx.fillText(`${hh}:${mm}`, 30, 58);

    ctx.fillStyle = 'rgba(158, 168, 188, 0.82)';
    ctx.font = '400 11.5px "JetBrains Mono", monospace';
    const wxLabel = this.lang === 'tr'
      ? (this.state.kind === 0 ? '-2°C Kar' : this.state.kind === 1 ? '9°C Yağmur' : this.state.kind === 6 ? '-6°C Açık' : '14°C Sakin')
      : (this.state.kind === 0 ? '-2°C Snow' : this.state.kind === 1 ? '9°C Rain' : this.state.kind === 6 ? '-6°C Clear' : '14°C Calm');
    ctx.fillText(`${dayStr} · ${wxLabel}`, 31, 76);
    ctx.restore();
  }

  _drawSimulatedWindows(ctx) {
    if (this.zenMode) return;

    for (const win of this.windows) {
      ctx.save();
      // Subtle elevation shadow over desktop wallpaper
      ctx.shadowColor = 'rgba(0, 0, 0, 0.42)';
      ctx.shadowBlur = 22;
      ctx.shadowOffsetY = 10;

      // Window body
      ctx.fillStyle = 'rgba(15, 19, 29, 0.92)';
      this._roundRect(ctx, win.x, win.y, win.w, win.h, 10);
      ctx.fill();
      ctx.shadowColor = 'transparent';

      // Hairline border
      ctx.strokeStyle = 'rgba(238, 242, 248, 0.11)';
      ctx.lineWidth = 1;
      ctx.stroke();

      // Title bar
      ctx.fillStyle = 'rgba(24, 30, 44, 0.96)';
      this._roundRectTop(ctx, win.x, win.y, win.w, 30, 10);
      ctx.fill();
      ctx.strokeStyle = 'rgba(238, 242, 248, 0.07)';
      ctx.beginPath();
      ctx.moveTo(win.x, win.y + 30);
      ctx.lineTo(win.x + win.w, win.y + 30);
      ctx.stroke();

      // Title text & minimal Win11 caption controls
      ctx.fillStyle = 'rgba(220, 228, 240, 0.84)';
      ctx.font = '500 11px "Instrument Sans", "Segoe UI", sans-serif';
      const title = win.id === 'code'
        ? (this.lang === 'tr' ? 'weather_engine.cpp — Rime' : 'weather_engine.cpp — Rime')
        : (this.lang === 'tr' ? 'Odak notları' : 'Focus notes');
      ctx.fillText(title, win.x + 12, win.y + 19);

      // Subtle Win11 window control marks (minimize, maximize, close)
      ctx.strokeStyle = 'rgba(158, 168, 188, 0.55)';
      ctx.lineWidth = 1.1;
      const cx = win.x + win.w - 16;
      const cy = win.y + 15;
      // close x
      ctx.beginPath();
      ctx.moveTo(cx - 3, cy - 3); ctx.lineTo(cx + 3, cy + 3);
      ctx.moveTo(cx + 3, cy - 3); ctx.lineTo(cx - 3, cy + 3);
      ctx.stroke();
      // maximize square
      ctx.strokeRect(cx - 23, cy - 3.5, 7, 7);
      // minimize line
      ctx.beginPath();
      ctx.moveTo(cx - 41, cy); ctx.lineTo(cx - 34, cy);
      ctx.stroke();

      // Window interior content
      ctx.beginPath();
      ctx.rect(win.x + 1, win.y + 31, win.w - 2, win.h - 32);
      ctx.clip();

      if (win.id === 'code') {
        const lines = [
          ['// DirectComposition 2px snow heightmap', '#64748b'],
          ['void WeatherEngine::SyncSurfaces(', '#7dd3fc'],
          ['    const TrackedSurface* surf,', '#cbd5e1'],
          ['    uint32_t count, float dt) {', '#cbd5e1'],
          ['  for (uint32_t i = 0; i < count; ++i) {', '#94a3b8'],
          ['    RelaxHeightmap(slot.topHeights);', '#e2e8f0'],
          ['    if (slot.moved) ShedClumps(slot);', '#a5f3fc'],
          ['  }', '#94a3b8'],
          ['  // 0% GPU when idle · ~1.05 MB binary', '#64748b'],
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
          ? ['Başlıktan tutup pencereyi sürükle', 'Üstteki kar kütleleri dökülür', 'Alt kenardaki sarkıta tıkla', 'Köşelerdeki buzu imleçle sil']
          : ['Drag window by its title bar', 'Snow sheds into real clumps', 'Click any hanging icicle', 'Wipe frosted glass corners'];
        items.forEach((line, idx) => {
          const ly = win.y + 54 + idx * 26;
          ctx.fillStyle = '#7dd3fc';
          ctx.fillRect(win.x + 14, ly - 5, 4, 4);
          ctx.fillStyle = 'rgba(220, 228, 240, 0.85)';
          ctx.fillText(line, win.x + 26, ly);
        });
      }
      ctx.restore();

      // Draw hanging icicles under window bottom edge
      if (this.state && this.state.icicles && this.state.kind === 0) {
        ctx.save();
        for (const ic of win.icicles) {
          if (ic.snapped || ic.len < 2) continue;
          const ix = win.x + ic.relX;
          const iy = win.y + win.h;
          const ig = ctx.createLinearGradient(ix, iy, ix, iy + ic.len);
          ig.addColorStop(0, 'rgba(224, 242, 254, 0.88)');
          ig.addColorStop(1, 'rgba(125, 211, 252, 0.45)');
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

      // Draw 2px snow pile sitting on top edge of this window
      this._drawSnowRidge(ctx, win.x + 3, win.y + 1, win.w - 6, win.snow);
    }
  }

  _drawSnowRidge(ctx, startX, baseY, width, heights) {
    let maxH = 0;
    for (let i = 0; i < heights.length; i++) if (heights[i] > maxH) maxH = heights[i];
    if (maxH < 0.35) return;

    ctx.save();
    const grad = ctx.createLinearGradient(0, baseY - maxH - 2, 0, baseY + 2);
    grad.addColorStop(0, 'rgba(248, 252, 255, 0.96)');
    grad.addColorStop(1, 'rgba(196, 224, 246, 0.88)');
    ctx.fillStyle = grad;
    ctx.beginPath();
    ctx.moveTo(startX, baseY + 1);
    const step = width / Math.max(1, heights.length - 1);
    for (let i = 0; i < heights.length; i++) {
      ctx.lineTo(startX + i * step, baseY - heights[i]);
    }
    ctx.lineTo(startX + width, baseY + 1);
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
        // Snowflakes
        ctx.fillStyle = `rgba(240, 248, 255, ${opa * (0.45 + p.depth * 0.5)})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.size * szMul * 0.82, 0, Math.PI * 2);
        ctx.fill();
      } else if (k === 1) {
        // Rain streaks
        const vx = this.state.windDirection * 12 * p.depth;
        const len = (10 + p.depth * 10) * szMul;
        ctx.strokeStyle = `rgba(186, 230, 253, ${opa * (0.28 + p.depth * 0.35)})`;
        ctx.lineWidth = 0.9 + p.depth * 0.45;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y);
        ctx.lineTo(p.x - vx * 0.4, p.y - len);
        ctx.stroke();
      } else if (k === 2 || k === 3) {
        // Leaves / Sakura petals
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
        // Rising embers
        const flick = 0.55 + 0.45 * Math.sin(this.time * 9 + p.phase);
        ctx.fillStyle = p.hueShift < 0.4 ? `rgba(253, 224, 71, ${opa * flick})` : `rgba(249, 115, 22, ${opa * flick})`;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.size * 0.72 * szMul, 0, Math.PI * 2);
        ctx.fill();
      } else if (k === 7) {
        // Fireflies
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
        // Dandelion fluff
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
        // Lo-Fi Bokeh circles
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
        // Starfall / Aurora sparkle dust
        const tw = 0.35 + 0.65 * Math.abs(Math.sin(this.time * 2.5 + p.phase));
        ctx.fillStyle = `rgba(224, 242, 254, ${opa * tw * 0.7})`;
        ctx.fillRect(p.x, p.y, 1.6, 1.6);
      }
    }

    // Starfall meteors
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

    // Shed clumps & shards & splashes & ripples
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
      ctx.strokeStyle = `rgba(186, 230, 253, ${rp.alpha * 0.7})`;
      ctx.lineWidth = 1.25;
      ctx.beginPath();
      ctx.arc(rp.x, rp.y, rp.r, 0, Math.PI * 2);
      ctx.stroke();
    }

    // Rain glass condensation droplets
    if (this.state.windowDroplets && k === 1) {
      for (const d of this.droplets) {
        ctx.fillStyle = 'rgba(203, 232, 252, 0.28)';
        ctx.beginPath();
        ctx.arc(d.x, d.y, d.r, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillStyle = 'rgba(255, 255, 255, 0.55)';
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
    const corners = [
      [0, 0], [this.w, 0], [0, floorY], [this.w, floorY]
    ];
    for (const [cx, cy] of corners) {
      const r = 152;
      const g = fctx.createRadialGradient(cx, cy, 4, cx, cy, r);
      if (this.state.kind === 1) {
        g.addColorStop(0, 'rgba(186, 224, 248, 0.26)');
        g.addColorStop(0.55, 'rgba(165, 210, 242, 0.10)');
        g.addColorStop(1, 'rgba(165, 210, 242, 0)');
      } else {
        g.addColorStop(0, 'rgba(226, 244, 255, 0.44)');
        g.addColorStop(0.45, 'rgba(186, 230, 253, 0.18)');
        g.addColorStop(1, 'rgba(186, 230, 253, 0)');
      }
      fctx.fillStyle = g;
      fctx.beginPath();
      fctx.arc(cx, cy, r, 0, Math.PI * 2);
      fctx.fill();

      // Delicate dendritic frost veins on Snow/Aurora
      if (this.state.kind !== 1) {
        fctx.strokeStyle = 'rgba(224, 242, 254, 0.24)';
        fctx.lineWidth = 1;
        const dirX = cx === 0 ? 1 : -1;
        const dirY = cy === 0 ? 1 : -1;
        for (let b = 0; b < 5; b++) {
          const ang = (b * 0.22 + 0.12);
          const len = 54 + (b % 3) * 24;
          const ex = cx + Math.cos(ang) * len * dirX;
          const ey = cy + Math.sin(ang) * len * dirY;
          fctx.beginPath();
          fctx.moveTo(cx, cy);
          fctx.lineTo(ex, ey);
          fctx.stroke();
        }
      }
    }

    // Carve wiped cursor trails that gradually recrystallize over 10s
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
    if (this.lightningFlash <= 0.01) return;
    ctx.save();
    ctx.fillStyle = `rgba(219, 240, 255, ${this.lightningFlash * 0.22})`;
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
    if (!this.zenMode) return;
    const cx = this.w * 0.5;
    const cy = (this.h - TASKBAR_H) * 0.48;
    const p = this.pomodoro;
    const mins = String(Math.floor(p.remainingSec / 60)).padStart(2, '0');
    const secs = String(p.remainingSec % 60).padStart(2, '0');

    ctx.save();
    // Subtle dark scrim for calm focus legibility
    ctx.fillStyle = 'rgba(7, 9, 14, 0.34)';
    ctx.fillRect(0, 0, this.w, this.h - TASKBAR_H);

    // 4-4-4-4 Box Breathing Pacer halo during Break (or subtle focus ring)
    const cycle = this.time % 16;
    let breathR = 112;
    let breathPhaseKey = 'breathInhale';
    if (cycle < 4) {
      breathR = 96 + (cycle / 4) * 34;
      breathPhaseKey = 'breathInhale';
    } else if (cycle < 8) {
      breathR = 130;
      breathPhaseKey = 'breathHold';
    } else if (cycle < 12) {
      breathR = 130 - ((cycle - 8) / 4) * 34;
      breathPhaseKey = 'breathExhale';
    } else {
      breathR = 96;
      breathPhaseKey = 'breathRest';
    }

    ctx.strokeStyle = 'rgba(125, 211, 252, 0.28)';
    ctx.lineWidth = 1.5;
    ctx.beginPath();
    ctx.arc(cx, cy, p.phase === 'break' ? breathR : 114, 0, Math.PI * 2);
    ctx.stroke();

    // Editorial Zen Timer
    ctx.textAlign = 'center';
    ctx.fillStyle = 'rgba(238, 242, 248, 0.96)';
    ctx.font = '400 62px "Instrument Sans", "Segoe UI", sans-serif';
    ctx.fillText(`${mins}:${secs}`, cx, cy + 16);

    ctx.fillStyle = 'rgba(158, 168, 188, 0.88)';
    ctx.font = '400 12.5px "JetBrains Mono", monospace';
    const phaseLabel = p.phase === 'break'
      ? (this.callbacks.t ? `${this.callbacks.t('zenBreakLabel')} · ${this.callbacks.t(breathPhaseKey)}` : 'Break')
      : (this.callbacks.t ? this.callbacks.t('zenFocusLabel') : 'Focus session');
    ctx.fillText(phaseLabel, cx, cy - 42);

    // Progress hairline & 4 session dots
    const prog = 1 - p.remainingSec / Math.max(1, p.totalSec);
    ctx.fillStyle = 'rgba(238, 242, 248, 0.14)';
    ctx.fillRect(cx - 88, cy + 38, 176, 2);
    ctx.fillStyle = '#7dd3fc';
    ctx.fillRect(cx - 88, cy + 38, 176 * clamp(prog, 0, 1), 2);

    for (let d = 0; d < 4; d++) {
      const dx = cx + (d - 1.5) * 14;
      ctx.fillStyle = d < p.completed ? '#7dd3fc' : 'rgba(238, 242, 248, 0.22)';
      ctx.beginPath();
      ctx.arc(dx, cy + 56, 3, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();
  }

  _drawTaskbar(ctx) {
    const y = this.h - TASKBAR_H;
    // Taskbar snow ridge above taskbar
    this._drawSnowRidge(ctx, 0, y + 1, this.w, this.floorSnow);

    // Taskbar pixel-art diorama perched cleanly on the taskbar floor
    if (this.state && this.state.dioramaScene > 0) {
      const scale = this.w < 640 ? 1.5 : 2;
      const dx = 22;
      const dy = y - 64 * scale + 2;
      this.dioramaBounds = this.diorama.draw(ctx, this.state.dioramaScene, dx, dy, scale, this.time, this.lightningFlash);
    } else {
      this.dioramaBounds = null;
    }

    // Windows 11 Acrylic dark taskbar
    ctx.save();
    ctx.fillStyle = 'rgba(13, 17, 26, 0.90)';
    ctx.fillRect(0, y, this.w, TASKBAR_H);
    ctx.strokeStyle = 'rgba(238, 242, 248, 0.08)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(0, y + 0.5);
    ctx.lineTo(this.w, y + 0.5);
    ctx.stroke();

    // Centered minimal Win11 taskbar icons
    const mid = this.w * 0.5;
    const iy = y + 11;
    // Start 4-pane glyph
    ctx.fillStyle = '#7dd3fc';
    ctx.fillRect(mid - 42, iy, 7, 7);
    ctx.fillRect(mid - 33, iy, 7, 7);
    ctx.fillRect(mid - 42, iy + 9, 7, 7);
    ctx.fillRect(mid - 33, iy + 9, 7, 7);

    // Quiet app icon indicators
    ctx.fillStyle = 'rgba(238, 242, 248, 0.22)';
    this._roundRect(ctx, mid - 12, iy, 16, 16, 4); ctx.fill();
    this._roundRect(ctx, mid + 14, iy, 16, 16, 4); ctx.fill();
    this._roundRect(ctx, mid + 40, iy, 16, 16, 4); ctx.fill();

    // Active indicator underline
    ctx.fillStyle = '#7dd3fc';
    ctx.fillRect(mid - 8, y + TASKBAR_H - 4, 8, 2);

    // Right system tray: Rime snowflake + live clock
    const now = new Date();
    const tStr = `${String(now.getHours()).padStart(2, '0')}:${String(now.getMinutes()).padStart(2, '0')}`;
    ctx.fillStyle = 'rgba(220, 228, 240, 0.85)';
    ctx.font = '400 11px "JetBrains Mono", monospace';
    ctx.textAlign = 'right';
    ctx.fillText(tStr, this.w - 14, y + 23);

    // Tiny Rime tray snowflake glyph
    const sx = this.w - 66;
    const sy = y + 19;
    ctx.strokeStyle = '#7dd3fc';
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

    this._drawWallpaper(ctx);
    if (this.state && this.state.kind === 6) {
      this._drawAurora(ctx);
    }
    this._drawDesktopWidget(ctx);
    this._drawSimulatedWindows(ctx);
    this._drawParticles(ctx);
    this._drawCornerFrost(ctx);
    this._drawLightning(ctx);
    this._drawZenHud(ctx);
    this._drawTaskbar(ctx);

    ctx.restore();
  }
}
