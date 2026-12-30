// Procedural 96x64 pixel-art desktop dioramas matching Rime's 8 taskbar scenes.
// Crisp nearest-neighbor scaling with live flames, smoke, steam, lighthouse beam & click burst.

export class PixelDioramaRenderer {
  constructor() {
    this.w = 96;
    this.h = 64;
    this.off = document.createElement('canvas');
    this.off.width = this.w;
    this.off.height = this.h;
    this.octx = this.off.getContext('2d');
    this.burst = 0;
  }

  triggerReaction() {
    this.burst = 1.0;
  }

  _px(x, y, w, h, color) {
    this.octx.fillStyle = color;
    this.octx.fillRect(Math.round(x), Math.round(y), Math.round(w), Math.round(h));
  }

  draw(targetCtx, sceneId, dx, dy, scale, time, lightningFlash = 0) {
    if (!sceneId || sceneId === 0) return null;
    if (this.burst > 0) this.burst = Math.max(0, this.burst - 0.025);

    const ctx = this.octx;
    ctx.clearRect(0, 0, this.w, this.h);

    switch (sceneId) {
      case 2: this._drawCampfire(time); break;
      case 3: this._drawWinterCabin(time); break;
      case 4: this._drawRainyLamp(time); break;
      case 5: this._drawSakuraShrine(time); break;
      case 6: this._drawStargazer(time); break;
      case 7: this._drawRamenStall(time); break;
      case 8: this._drawCoffeeWindow(time); break;
      case 9: this._drawLighthouse(time, lightningFlash); break;
      default: this._drawWinterCabin(time); break;
    }

    const drawW = this.w * scale;
    const drawH = this.h * scale;
    targetCtx.save();
    targetCtx.imageSmoothingEnabled = false;
    targetCtx.drawImage(this.off, Math.round(dx), Math.round(dy), drawW, drawH);
    targetCtx.restore();
    return { x: dx, y: dy, w: drawW, h: drawH };
  }

  _drawWinterCabin(t) {
    // Snowy ground mound
    this._px(4, 58, 88, 6, '#dbeafe');
    this._px(10, 56, 76, 3, '#eff6ff');

    // Pine trees
    const drawPine = (bx, by, h) => {
      this._px(bx - 1, by, 3, 5, '#473123');
      for (let i = 0; i < h; i++) {
        const w = 3 + i * 2;
        this._px(bx - Math.floor(w / 2), by - h + i, w, 1, i % 3 === 0 ? '#1e3a34' : '#142b27');
      }
      this._px(bx - 2, by - h, 5, 2, '#e2e8f0');
    };
    drawPine(15, 55, 13);
    drawPine(82, 55, 11);

    // Cabin timber walls
    this._px(30, 36, 36, 22, '#543522');
    for (let y = 38; y < 57; y += 3) {
      this._px(30, y, 36, 1, '#3d2517');
    }

    // Chimney + rising smoke puffs
    this._px(55, 20, 6, 14, '#475569');
    this._px(54, 19, 8, 2, '#e2e8f0');
    const puffCount = 5 + Math.round(this.burst * 3);
    for (let i = 0; i < puffCount; i++) {
      const p = ((t * 0.55 + i / puffCount) % 1);
      const sx = 57 + Math.sin(t * 2 + i * 1.4) * 3 + p * 7;
      const sy = 18 - p * 17;
      const sz = 2 + Math.floor(p * 3);
      this.octx.globalAlpha = (1 - p) * 0.55;
      this._px(sx, sy, sz, sz, '#cbd5e1');
    }
    this.octx.globalAlpha = 1;

    // Pitched snowy roof
    for (let i = 0; i < 12; i++) {
      this._px(26 + i * 1.5, 36 - i, 44 - i * 3, 2, '#1e293b');
    }
    for (let i = 0; i < 11; i++) {
      this._px(27 + i * 1.5, 34 - i, 42 - i * 3, 2, '#f1f5f9');
    }

    // Warm hearth window glow
    const flicker = 0.85 + 0.15 * Math.sin(t * 7.5) + this.burst * 0.15;
    this.octx.globalAlpha = Math.min(1, 0.22 * flicker);
    this._px(33, 41, 14, 12, '#fbbf24');
    this.octx.globalAlpha = 1;
    this._px(35, 43, 10, 8, '#f59e0b');
    this._px(36, 44, 8, 6, '#fde68a');
    this._px(39, 43, 2, 8, '#451a03');
    this._px(35, 46, 10, 2, '#451a03');

    // Cabin door
    this._px(51, 44, 8, 14, '#3b2214');
    this._px(57, 50, 1, 1, '#fbbf24');
  }

  _drawCampfire(t) {
    // Ground & stones
    this._px(8, 59, 80, 5, '#1e293b');
    this._px(16, 57, 64, 3, '#334155');
    // Tent silhouette on left
    for (let i = 0; i < 18; i++) {
      this._px(12 + i * 0.7, 57 - i, 26 - i * 1.4, 2, '#2d3a4b');
    }
    this._px(21, 47, 8, 10, '#111827');
    this._px(23, 50, 4, 7, '#78350f');

    // Warm ground glow
    const fl = 0.8 + 0.2 * Math.sin(t * 11) + this.burst * 0.3;
    this.octx.globalAlpha = 0.2 * fl;
    this._px(44, 48, 28, 11, '#f97316');
    this.octx.globalAlpha = 1;

    // Logs & stones
    this._px(50, 55, 16, 3, '#5c341d');
    this._px(52, 54, 12, 2, '#7c4424');
    this._px(48, 57, 4, 2, '#64748b');
    this._px(64, 57, 4, 2, '#64748b');

    // Animated layered pixel flame
    const hBoost = Math.round(Math.sin(t * 13) * 2 + this.burst * 5);
    this._px(53, 46 - hBoost, 10, 9 + hBoost, '#ea580c');
    this._px(55, 43 - hBoost, 6, 11 + hBoost, '#f59e0b');
    this._px(56, 48 - Math.floor(hBoost / 2), 4, 6, '#fef08a');

    // Rising sparks
    for (let i = 0; i < 6; i++) {
      const p = (t * 0.8 + i * 0.17) % 1;
      const sx = 57 + Math.sin(t * 4 + i * 2.1) * 5;
      const sy = 44 - p * 26;
      this.octx.globalAlpha = 1 - p;
      this._px(sx, sy, 1, 1, i % 2 === 0 ? '#fde047' : '#fb923c');
    }
    this.octx.globalAlpha = 1;

    // Steaming mug on right
    this._px(74, 52, 6, 6, '#e2e8f0');
    this._px(80, 53, 2, 3, '#cbd5e1');
    this._px(75, 53, 4, 1, '#78350f');
    const stY = 49 - Math.round((t * 6) % 5);
    this.octx.globalAlpha = 0.5;
    this._px(76, stY, 1, 3, '#e2e8f0');
    this.octx.globalAlpha = 1;
  }

  _drawRamenStall(t) {
    // Wet pavement & neon reflection
    this._px(6, 59, 84, 5, '#0f172a');
    this.octx.globalAlpha = 0.28;
    this._px(22, 60, 48, 2, '#f43f5e');
    this._px(34, 62, 26, 1, '#38bdf8');
    this.octx.globalAlpha = 1;

    // Wooden cart frame & roof
    this._px(20, 32, 56, 27, '#2e1d17');
    this._px(16, 26, 64, 7, '#1e293b');
    this._px(18, 25, 60, 2, '#334155');
    this._px(22, 47, 52, 12, '#472b20');

    // Warm interior counter glow
    this._px(24, 34, 48, 13, '#7c2d12');
    this._px(26, 36, 44, 10, '#f59e0b');
    this._px(28, 37, 40, 8, '#fde68a');

    // Noren curtains swaying gently
    const sway = Math.round(Math.sin(t * 2.4));
    for (let i = 0; i < 4; i++) {
      this._px(25 + i * 12 + (i % 2 === 0 ? 0 : sway), 33, 9, 6, '#be123c');
      this._px(28 + i * 12, 35, 3, 2, '#fecdd3');
    }

    // Hanging red lantern
    const lGlow = 0.85 + 0.15 * Math.sin(t * 6) + this.burst * 0.2;
    this.octx.globalAlpha = Math.min(1, 0.25 * lGlow);
    this._px(12, 33, 12, 14, '#fb7185');
    this.octx.globalAlpha = 1;
    this._px(16, 33, 4, 2, '#1e293b');
    this._px(15, 35, 6, 8, '#e11d48');
    this._px(16, 36, 4, 6, '#fda4af');

    // Steaming ramen bowls on counter
    this._px(34, 45, 7, 3, '#f8fafc');
    this._px(54, 45, 7, 3, '#f8fafc');
    for (let i = 0; i < 4; i++) {
      const p = (t * 0.7 + i * 0.25) % 1;
      this.octx.globalAlpha = (1 - p) * 0.6;
      this._px(36 + Math.sin(t * 3 + i) * 1.5, 44 - p * 11, 2, 2, '#ffffff');
      this._px(56 + Math.cos(t * 3 + i) * 1.5, 44 - p * 11, 2, 2, '#ffffff');
    }
    this.octx.globalAlpha = 1;

    // Bar stools
    this._px(30, 53, 6, 6, '#64748b');
    this._px(45, 53, 6, 6, '#64748b');
    this._px(60, 53, 6, 6, '#64748b');
  }

  _drawSakuraShrine(t) {
    // Stone path
    this._px(8, 58, 80, 6, '#334155');
    this._px(16, 56, 64, 2, '#475569');

    // Vermilion Torii gate
    this._px(26, 26, 5, 32, '#dc2626');
    this._px(65, 26, 5, 32, '#dc2626');
    this._px(24, 54, 9, 4, '#1e293b');
    this._px(63, 54, 9, 4, '#1e293b');
    this._px(18, 22, 60, 4, '#b91c1c');
    this._px(16, 20, 64, 3, '#1e293b');
    this._px(22, 30, 52, 3, '#dc2626');
    this._px(46, 25, 4, 6, '#fbbf24');

    // Stone lantern with warm flicker
    this._px(13, 46, 6, 12, '#64748b');
    this._px(11, 44, 10, 3, '#475569');
    const fl = 0.8 + 0.2 * Math.sin(t * 7) + this.burst * 0.2;
    this.octx.globalAlpha = Math.min(1, 0.28 * fl);
    this._px(10, 44, 12, 10, '#fcd34d');
    this.octx.globalAlpha = 1;
    this._px(14, 48, 4, 4, '#fde68a');

    // Blossoming sakura branches on right
    this._px(76, 36, 4, 22, '#4a2e22');
    this._px(64, 28, 24, 12, '#f472b6');
    this._px(68, 25, 18, 9, '#fbcfe8');
    // Drifting petals
    for (let i = 0; i < 6; i++) {
      const p = (t * 0.45 + i * 0.16) % 1;
      const px = 80 - p * 46 + Math.sin(t * 3 + i) * 3;
      const py = 28 + p * 29;
      this._px(px, py, 2, 1, '#f9a8d4');
    }
  }

  _drawLighthouse(t, lightningFlash) {
    // Sea & rocky cliff
    this._px(0, 57, 96, 7, '#0f2942');
    for (let x = 2; x < 94; x += 10) {
      const wy = 57 + Math.round(Math.sin(t * 3 + x * 0.2));
      this._px(x, wy, 5, 1, '#7dd3fc');
    }
    this._px(26, 48, 44, 11, '#1e293b');
    this._px(30, 45, 34, 4, '#334155');

    // Rotating volumetric beam
    const sweep = Math.sin(t * 1.45);
    const beamDir = sweep >= 0 ? 1 : -1;
    const beamLen = Math.abs(sweep) * 44 + 8 + this.burst * 14;
    this.octx.save();
    this.octx.fillStyle = `rgba(254, 240, 138, ${0.18 + Math.abs(sweep) * 0.14})`;
    this.octx.beginPath();
    this.octx.moveTo(48, 21);
    this.octx.lineTo(48 + beamDir * beamLen, 10);
    this.octx.lineTo(48 + beamDir * beamLen, 31);
    this.octx.closePath();
    this.octx.fill();
    this.octx.restore();

    // Striped lighthouse tower
    this._px(43, 25, 10, 21, '#f8fafc');
    this._px(43, 29, 10, 4, '#dc2626');
    this._px(43, 37, 10, 4, '#dc2626');
    // Lantern room & dome
    this._px(42, 24, 12, 2, '#1e293b');
    this._px(44, 18, 8, 6, '#fef08a');
    this._px(43, 16, 10, 3, '#b91c1c');
    this._px(47, 13, 2, 3, '#cbd5e1');

    // Keeper cottage
    this._px(55, 38, 12, 8, '#cbd5e1');
    this._px(54, 36, 14, 3, '#334155');
    this._px(59, 40, 4, 4, '#fbbf24');

    if (lightningFlash > 0.15) {
      this.octx.fillStyle = `rgba(224, 242, 254, ${lightningFlash * 0.35})`;
      this.octx.fillRect(0, 0, this.w, this.h);
    }
  }

  _drawCoffeeWindow(t) {
    // Café window frame
    this._px(16, 14, 64, 46, '#2b1d15');
    this._px(20, 18, 56, 36, '#1e293b');
    // Warm interior glow inside window panes
    this._px(22, 20, 25, 32, '#451a03');
    this._px(49, 20, 25, 32, '#451a03');
    this._px(24, 22, 21, 28, '#92400e');
    this._px(51, 22, 21, 28, '#78350f');

    // Hanging warm pendant lamp
    this._px(34, 20, 1, 7, '#1c1917');
    this._px(31, 27, 7, 3, '#fbbf24');
    this.octx.globalAlpha = 0.25 + 0.08 * Math.sin(t * 4);
    this._px(26, 30, 17, 14, '#fde68a');
    this.octx.globalAlpha = 1;

    // Steaming coffee cup on windowsill
    this._px(14, 54, 68, 4, '#5c3a25');
    this._px(55, 47, 8, 7, '#f8fafc');
    this._px(63, 49, 2, 3, '#cbd5e1');
    for (let i = 0; i < 4; i++) {
      const p = (t * 0.65 + i * 0.25) % 1;
      this.octx.globalAlpha = (1 - p) * 0.65;
      this._px(58 + Math.sin(t * 3 + i) * 1.5, 46 - p * 12, 2, 2, '#fef3c7');
    }
    this.octx.globalAlpha = 1;

    // Potted plant on left sill
    this._px(25, 49, 7, 5, '#b45309');
    this._px(26, 44, 5, 5, '#15803d');
    this._px(24, 46, 3, 3, '#22c55e');
  }

  _drawStargazer(t) {
    // Hilltop silhouette
    this._px(6, 56, 84, 8, '#0f172a');
    this._px(16, 52, 64, 5, '#1e293b');
    this._px(26, 49, 44, 4, '#273549');

    // Brass telescope on tripod
    this._px(44, 49, 2, 8, '#64748b');
    this._px(49, 49, 2, 8, '#64748b');
    this._px(46, 46, 4, 4, '#94a3b8');
    for (let i = 0; i < 12; i++) {
      this._px(42 + i, 44 - Math.floor(i * 0.6), 3, 3, i > 9 ? '#fde047' : '#cbd5e1');
    }

    // Small lantern beside observer
    const glow = 0.8 + 0.2 * Math.sin(t * 5) + this.burst * 0.2;
    this.octx.globalAlpha = Math.min(1, 0.28 * glow);
    this._px(28, 43, 12, 12, '#34d399');
    this.octx.globalAlpha = 1;
    this._px(33, 47, 3, 5, '#a7f3d0');

    // Twinkling constellations above
    const stars = [[18, 18], [32, 12], [58, 15], [74, 22], [66, 30], [24, 30]];
    stars.forEach(([sx, sy], idx) => {
      const a = 0.35 + 0.65 * Math.abs(Math.sin(t * 1.8 + idx * 1.3));
      this.octx.globalAlpha = a;
      this._px(sx, sy, 2, 2, '#e0f2fe');
    });
    this.octx.globalAlpha = 1;
  }

  _drawRainyLamp(t) {
    // Street curb & puddle reflection
    this._px(4, 58, 88, 6, '#0f172a');
    this.octx.globalAlpha = 0.26 + 0.08 * Math.sin(t * 5);
    this._px(36, 59, 24, 3, '#fbbf24');
    this.octx.globalAlpha = 1;

    // Iron lamppost
    this._px(46, 22, 4, 36, '#334155');
    this._px(44, 54, 8, 4, '#1e293b');
    this._px(43, 18, 10, 4, '#1e293b');
    this._px(45, 22, 6, 6, '#fde68a');

    // Warm volumetric light cone
    this.octx.save();
    this.octx.fillStyle = `rgba(253, 224, 71, ${0.14 + this.burst * 0.1})`;
    this.octx.beginPath();
    this.octx.moveTo(45, 26);
    this.octx.lineTo(51, 26);
    this.octx.lineTo(70, 58);
    this.octx.lineTo(26, 58);
    this.octx.closePath();
    this.octx.fill();
    this.octx.restore();

    // Park bench on right
    this._px(60, 50, 18, 2, '#64748b');
    this._px(60, 53, 18, 2, '#475569');
    this._px(62, 50, 2, 8, '#334155');
    this._px(74, 50, 2, 8, '#334155');
  }
}
