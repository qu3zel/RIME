// Pure Web Audio API 6-channel procedural ambient soundscape, 28-band FFT analyser & interactive SFX.
// Zero external audio files — mirrors Rime's pure C++17 WASAPI DSP + AudioReactor design.

export class WebAmbientDsp {
  constructor() {
    this.ctx = null;
    this.running = false;
    this.masterGain = null;
    this.analyser = null;
    this.fftBins = null;
    this.channels = {};
    this.state = {
      volume: 0.52,
      rain: 0.0,
      fire: 0.72,
      wind: 0.36,
      crickets: 0.0,
      ocean: 0.0,
      focus: 0.28,
      sfxFrostWipe: true,
      sfxIcicleSnap: true,
      sfxClickRipple: true,
      sfxDiorama: true
    };
    this.modTimer = null;
    this.crackleTimer = null;
    this.cricketTimer = null;
    this.lastFrostSfxAt = 0;
  }

  _createNoiseBuffer(ctx, type = 'white', durationSec = 4) {
    const sampleRate = ctx.sampleRate;
    const length = Math.floor(sampleRate * durationSec);
    const buffer = ctx.createBuffer(2, length, sampleRate);

    for (let ch = 0; ch < 2; ch++) {
      const data = buffer.getChannelData(ch);
      let b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
      let lastOut = 0;
      for (let i = 0; i < length; i++) {
        const white = Math.random() * 2 - 1;
        if (type === 'white') {
          data[i] = white * 0.45;
        } else if (type === 'pink') {
          b0 = 0.99886 * b0 + white * 0.0555179;
          b1 = 0.99332 * b1 + white * 0.0750759;
          b2 = 0.96900 * b2 + white * 0.1538520;
          b3 = 0.86650 * b3 + white * 0.3104856;
          b4 = 0.55000 * b4 + white * 0.5329522;
          b5 = -0.7616 * b5 - white * 0.0168980;
          data[i] = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + white * 0.5362) * 0.09;
          b6 = white * 0.115926;
        } else {
          lastOut = (lastOut + 0.02 * white) / 1.02;
          data[i] = lastOut * 2.4;
        }
      }
    }
    return buffer;
  }

  _initContext() {
    if (this.ctx) return;
    const AudioCtx = window.AudioContext || window.webkitAudioContext;
    if (!AudioCtx) return;
    const ctx = new AudioCtx();
    this.ctx = ctx;

    const master = ctx.createGain();
    master.gain.value = 0.0001;

    const comp = ctx.createDynamicsCompressor();
    comp.threshold.value = -10;
    comp.knee.value = 18;
    comp.ratio.value = 4;
    comp.attack.value = 0.01;
    comp.release.value = 0.18;

    const analyser = ctx.createAnalyser();
    analyser.fftSize = 256;
    analyser.smoothingTimeConstant = 0.78;
    this.analyser = analyser;
    this.fftBins = new Uint8Array(analyser.frequencyBinCount);

    master.connect(comp);
    comp.connect(analyser);
    analyser.connect(ctx.destination);
    this.masterGain = master;

    const pinkBuf = this._createNoiseBuffer(ctx, 'pink', 5);
    const brownBuf = this._createNoiseBuffer(ctx, 'brown', 5);
    const whiteBuf = this._createNoiseBuffer(ctx, 'white', 4);

    // 1. Rain
    const rainGain = ctx.createGain();
    rainGain.gain.value = 0;
    const rainSrc = ctx.createBufferSource();
    rainSrc.buffer = pinkBuf;
    rainSrc.loop = true;
    const rainBp = ctx.createBiquadFilter();
    rainBp.type = 'bandpass';
    rainBp.frequency.value = 1450;
    rainBp.Q.value = 0.55;
    const rainShelf = ctx.createBiquadFilter();
    rainShelf.type = 'highshelf';
    rainShelf.frequency.value = 3800;
    rainShelf.gain.value = 3.5;
    rainSrc.connect(rainBp).connect(rainShelf).connect(rainGain).connect(master);
    rainSrc.start();

    // 2. Fireplace
    const fireGain = ctx.createGain();
    fireGain.gain.value = 0;
    const fireSrc = ctx.createBufferSource();
    fireSrc.buffer = brownBuf;
    fireSrc.loop = true;
    const fireLp = ctx.createBiquadFilter();
    fireLp.type = 'lowpass';
    fireLp.frequency.value = 240;
    fireSrc.connect(fireLp).connect(fireGain).connect(master);
    fireSrc.start();

    // 3. Wind
    const windGain = ctx.createGain();
    windGain.gain.value = 0;
    const windSrc = ctx.createBufferSource();
    windSrc.buffer = pinkBuf;
    windSrc.loop = true;
    const windBp = ctx.createBiquadFilter();
    windBp.type = 'bandpass';
    windBp.frequency.value = 380;
    windBp.Q.value = 2.4;
    windSrc.connect(windBp).connect(windGain).connect(master);
    windSrc.start();

    // 4. Ocean
    const oceanGain = ctx.createGain();
    oceanGain.gain.value = 0;
    const oceanModGain = ctx.createGain();
    oceanModGain.gain.value = 0.65;
    const oceanSrc = ctx.createBufferSource();
    oceanSrc.buffer = brownBuf;
    oceanSrc.loop = true;
    const oceanLp = ctx.createBiquadFilter();
    oceanLp.type = 'lowpass';
    oceanLp.frequency.value = 520;
    oceanSrc.connect(oceanLp).connect(oceanModGain).connect(oceanGain).connect(master);
    oceanSrc.start();

    const foamSrc = ctx.createBufferSource();
    foamSrc.buffer = whiteBuf;
    foamSrc.loop = true;
    const foamBp = ctx.createBiquadFilter();
    foamBp.type = 'bandpass';
    foamBp.frequency.value = 1800;
    foamBp.Q.value = 0.8;
    const foamGain = ctx.createGain();
    foamGain.gain.value = 0.14;
    foamSrc.connect(foamBp).connect(foamGain).connect(oceanModGain);
    foamSrc.start();

    // 5. Focus Noise
    const focusGain = ctx.createGain();
    focusGain.gain.value = 0;
    const focusSrc = ctx.createBufferSource();
    focusSrc.buffer = brownBuf;
    focusSrc.loop = true;
    const focusLp = ctx.createBiquadFilter();
    focusLp.type = 'lowpass';
    focusLp.frequency.value = 360;
    focusSrc.connect(focusLp).connect(focusGain).connect(master);
    focusSrc.start();

    // 6. Night crickets
    const cricketsGain = ctx.createGain();
    cricketsGain.gain.value = 0;
    cricketsGain.connect(master);

    this.channels = {
      rain: { gain: rainGain },
      fire: { gain: fireGain },
      wind: { gain: windGain, filter: windBp },
      ocean: { gain: oceanGain, mod: oceanModGain, filter: oceanLp },
      focus: { gain: focusGain },
      crickets: { gain: cricketsGain }
    };

    let phase = 0;
    this.modTimer = window.setInterval(() => {
      if (!this.running || !this.ctx) return;
      phase += 0.18;
      const now = this.ctx.currentTime;
      const windFreq = 260 + Math.sin(phase * 0.45) * 140 + Math.sin(phase * 1.1) * 55;
      windBp.frequency.setTargetAtTime(Math.max(150, windFreq), now, 0.35);

      const wave = 0.45 + 0.55 * Math.pow(0.5 + 0.5 * Math.sin(phase * 0.38), 1.6);
      oceanModGain.gain.setTargetAtTime(0.28 + wave * 0.85, now, 0.45);
      oceanLp.frequency.setTargetAtTime(280 + wave * 640, now, 0.45);
    }, 220);

    this.crackleTimer = window.setInterval(() => {
      if (!this.running || !this.ctx || this.state.fire < 0.08) return;
      if (Math.random() > 0.42 + this.state.fire * 0.4) return;
      this._spawnFireCrackle(this.state.fire);
    }, 160);

    this.cricketTimer = window.setInterval(() => {
      if (!this.running || !this.ctx || this.state.crickets < 0.08) return;
      if (Math.random() > 0.45) return;
      this._spawnCricketChirp(this.state.crickets);
    }, 420);
  }

  sampleSpectrum28(outBands, time, fallbackPulse = false) {
    if (this.running && this.analyser && this.fftBins) {
      this.analyser.getByteFrequencyData(this.fftBins);
      for (let i = 0; i < 28; i++) {
        const idx = Math.min(this.fftBins.length - 1, Math.floor(Math.pow(i / 27, 1.35) * 54) + 1);
        const v = (this.fftBins[idx] / 255) * 1.35;
        outBands[i] = outBands[i] * 0.55 + Math.min(1, v) * 0.45;
      }
      return;
    }
    if (fallbackPulse) {
      // Realistic rhythmic lo-fi / ambient beat envelope when user enables Audio Sync before unmuting
      const beat = Math.pow(0.5 + 0.5 * Math.sin(time * 4.4), 5);
      const sub = Math.pow(0.5 + 0.5 * Math.sin(time * 2.2 + 0.6), 3);
      for (let i = 0; i < 28; i++) {
        const nx = i / 27;
        const bassWeight = Math.exp(-nx * 4.2) * (0.42 + beat * 0.55);
        const midWeight = Math.exp(-Math.pow((nx - 0.36) * 4.5, 2)) * (0.28 + sub * 0.45 + 0.2 * Math.sin(time * 6.5 + i * 0.7));
        const hiWeight = Math.exp(-Math.pow((nx - 0.75) * 4.0, 2)) * (0.14 + 0.16 * Math.abs(Math.sin(time * 9.2 + i * 1.3)));
        const target = Math.min(1, Math.max(0.05, bassWeight + midWeight + hiWeight));
        outBands[i] = outBands[i] * 0.68 + target * 0.32;
      }
      return;
    }
    for (let i = 0; i < 28; i++) outBands[i] *= 0.85;
  }

  _spawnFireCrackle(level) {
    const ctx = this.ctx;
    const now = ctx.currentTime;
    const osc = ctx.createOscillator();
    const g = ctx.createGain();
    const bp = ctx.createBiquadFilter();
    osc.type = 'triangle';
    osc.frequency.setValueAtTime(1600 + Math.random() * 2800, now);
    osc.frequency.exponentialRampToValueAtTime(280, now + 0.022);
    bp.type = 'highpass';
    bp.frequency.value = 1100;
    const amp = (0.04 + Math.random() * 0.1) * level;
    g.gain.setValueAtTime(0.0001, now);
    g.gain.linearRampToValueAtTime(amp, now + 0.003);
    g.gain.exponentialRampToValueAtTime(0.0001, now + 0.024);
    osc.connect(bp).connect(g).connect(this.masterGain);
    osc.start(now);
    osc.stop(now + 0.028);
  }

  _spawnCricketChirp(level) {
    const ctx = this.ctx;
    const now = ctx.currentTime;
    const baseFreq = 4150 + Math.random() * 420;
    const pulses = 3 + Math.floor(Math.random() * 2);
    for (let p = 0; p < pulses; p++) {
      const t = now + p * 0.046;
      const osc = ctx.createOscillator();
      const g = ctx.createGain();
      osc.type = 'sine';
      osc.frequency.setValueAtTime(baseFreq, t);
      g.gain.setValueAtTime(0.0001, t);
      g.gain.linearRampToValueAtTime(0.028 * level, t + 0.008);
      g.gain.exponentialRampToValueAtTime(0.0001, t + 0.036);
      osc.connect(g).connect(this.channels.crickets.gain);
      osc.start(t);
      osc.stop(t + 0.04);
    }
  }

  async setEnabled(enabled) {
    this.running = !!enabled;
    if (this.running) {
      this._initContext();
      if (!this.ctx) return false;
      if (this.ctx.state === 'suspended') {
        await this.ctx.resume();
      }
      this.applyState(this.state);
      const now = this.ctx.currentTime;
      this.masterGain.gain.setTargetAtTime(this.state.volume * 0.72, now, 0.25);
      return true;
    } else if (this.ctx && this.masterGain) {
      const now = this.ctx.currentTime;
      this.masterGain.gain.setTargetAtTime(0.0001, now, 0.16);
      return false;
    }
    return false;
  }

  applyState(next) {
    this.state = { ...this.state, ...next };
    if (!this.ctx || !this.channels.rain) return;
    const now = this.ctx.currentTime;
    const t = 0.22;
    this.channels.rain.gain.gain.setTargetAtTime(this.state.rain * 0.58, now, t);
    this.channels.fire.gain.gain.setTargetAtTime(this.state.fire * 0.85, now, t);
    this.channels.wind.gain.gain.setTargetAtTime(this.state.wind * 0.52, now, t);
    this.channels.ocean.gain.gain.setTargetAtTime(this.state.ocean * 0.72, now, t);
    this.channels.focus.gain.gain.setTargetAtTime(this.state.focus * 0.50, now, t);
    this.channels.crickets.gain.gain.setTargetAtTime(this.state.crickets * 0.75, now, t);
    if (this.running) {
      this.masterGain.gain.setTargetAtTime(this.state.volume * 0.72, now, t);
    }
  }

  playThunder() {
    if (!this.running || !this.ctx) return;
    const ctx = this.ctx;
    const now = ctx.currentTime;
    const src = ctx.createBufferSource();
    src.buffer = this._createNoiseBuffer(ctx, 'brown', 2.4);
    const lp = ctx.createBiquadFilter();
    lp.type = 'lowpass';
    lp.frequency.setValueAtTime(190, now);
    lp.frequency.exponentialRampToValueAtTime(48, now + 2.1);
    const g = ctx.createGain();
    g.gain.setValueAtTime(0.0001, now);
    g.gain.linearRampToValueAtTime(0.75, now + 0.08);
    g.gain.exponentialRampToValueAtTime(0.0001, now + 2.2);
    src.connect(lp).connect(g).connect(this.masterGain);
    src.start(now);
    src.stop(now + 2.3);
  }

  playIcicleSnap() {
    if (!this.running || !this.ctx || !this.state.sfxIcicleSnap) return;
    const ctx = this.ctx;
    const now = ctx.currentTime;
    [2200, 3180, 4420].forEach((freq, idx) => {
      const osc = ctx.createOscillator();
      const g = ctx.createGain();
      osc.type = 'triangle';
      osc.frequency.setValueAtTime(freq + Math.random() * 140, now + idx * 0.012);
      osc.frequency.exponentialRampToValueAtTime(freq * 0.62, now + 0.09);
      g.gain.setValueAtTime(0.0001, now + idx * 0.012);
      g.gain.linearRampToValueAtTime(0.075 / (idx + 1), now + idx * 0.012 + 0.004);
      g.gain.exponentialRampToValueAtTime(0.0001, now + 0.11);
      osc.connect(g).connect(this.masterGain);
      osc.start(now + idx * 0.012);
      osc.stop(now + 0.12);
    });
  }

  playFrostBrush() {
    if (!this.running || !this.ctx || !this.state.sfxFrostWipe) return;
    const ts = performance.now();
    if (ts - this.lastFrostSfxAt < 110) return;
    this.lastFrostSfxAt = ts;
    const ctx = this.ctx;
    const now = ctx.currentTime;
    const src = ctx.createBufferSource();
    src.buffer = this._createNoiseBuffer(ctx, 'white', 0.14);
    const bp = ctx.createBiquadFilter();
    bp.type = 'bandpass';
    bp.frequency.setValueAtTime(3400 + Math.random() * 900, now);
    bp.Q.value = 3.2;
    const g = ctx.createGain();
    g.gain.setValueAtTime(0.0001, now);
    g.gain.linearRampToValueAtTime(0.055, now + 0.02);
    g.gain.exponentialRampToValueAtTime(0.0001, now + 0.12);
    src.connect(bp).connect(g).connect(this.masterGain);
    src.start(now);
    src.stop(now + 0.13);
  }

  playClickRipple(kind = 0) {
    if (!this.running || !this.ctx || !this.state.sfxClickRipple) return;
    const ctx = this.ctx;
    const now = ctx.currentTime;
    const osc = ctx.createOscillator();
    const g = ctx.createGain();
    osc.type = 'sine';
    const f0 = kind === 1 ? 760 : 1180;
    osc.frequency.setValueAtTime(f0 + Math.random() * 140, now);
    osc.frequency.exponentialRampToValueAtTime(f0 * 0.55, now + 0.16);
    g.gain.setValueAtTime(0.0001, now);
    g.gain.linearRampToValueAtTime(0.048, now + 0.01);
    g.gain.exponentialRampToValueAtTime(0.0001, now + 0.18);
    osc.connect(g).connect(this.masterGain);
    osc.start(now);
    osc.stop(now + 0.19);
  }

  playChime(isDiorama = false) {
    if (!this.running || !this.ctx) return;
    if (isDiorama && !this.state.sfxDiorama) return;
    const ctx = this.ctx;
    const now = ctx.currentTime;
    [528, 792, 1056].forEach((freq, i) => {
      const osc = ctx.createOscillator();
      const g = ctx.createGain();
      osc.type = 'sine';
      osc.frequency.setValueAtTime(freq, now + i * 0.06);
      g.gain.setValueAtTime(0.0001, now + i * 0.06);
      g.gain.linearRampToValueAtTime(0.08 / (i + 1), now + i * 0.06 + 0.015);
      g.gain.exponentialRampToValueAtTime(0.0001, now + 1.45);
      osc.connect(g).connect(this.masterGain);
      osc.start(now + i * 0.06);
      osc.stop(now + 1.5);
    });
  }
}
