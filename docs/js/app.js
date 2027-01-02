import {
  WEATHER_KINDS,
  PRESETS,
  DIORAMA_SCENES,
  THEME_PALETTES,
  MOOD_SCENES,
  encodeSceneCode,
  decodeSceneCode
} from './codec.js';
import { STRINGS } from './i18n.js';
import { WebAmbientDsp } from './audio-dsp.js';
import { RimeDesktopSim } from './weather-sim.js';

const $ = (id) => document.getElementById(id);

let currentLang = (navigator.language && navigator.language.toLowerCase().startsWith('tr')) ? 'tr' : 'en';
let activeMoodId = 'alpine';
let activePresetId = 'heavy_snow';
let flyoutTheme = 'dark';
let autoCycleTimer = null;
let paused = false;

let state = {
  ...MOOD_SCENES[0].state,
  targetMode: 0,
  typingBreeze: true,
  widgetStyle: 0,
  pomoBreakAtmosphere: true,
  zenDimWallpaper: true,
  zenShowDiorama: true,
  zenBreathingPacer: true,
  sfxFrostWipe: true,
  sfxIcicleSnap: true,
  sfxClickRipple: true,
  sfxDiorama: true
};

let preBreakSnapshot = null;
let pomoPreset = 'classic';
let pomoTimer = null;

const dsp = new WebAmbientDsp();
const t = (key) => (STRINGS[currentLang] && STRINGS[currentLang][key]) || STRINGS.en[key] || key;

const sim = new RimeDesktopSim($('rimeCanvas'), dsp, {
  t,
  onTogglePomo: () => togglePomoRunning(),
  onSkipPhase: () => advancePomodoroPhase(true),
  onExitZen: () => syncZenUi(false),
  onTrayClick: () => {
    const fly = $('rimeFlyout');
    if (fly) {
      fly.classList.add('is-highlighted');
      window.setTimeout(() => fly.classList.remove('is-highlighted'), 700);
    }
  }
});

// ============================================================================
// Living Hero Card Mini-Particle Canvas (mirrors headerParticles_ in tray_ui.cpp)
// ============================================================================
const heroCanvas = $('flyoutHeroCanvas');
const heroCtx = heroCanvas.getContext('2d');
const heroParticles = Array.from({ length: 28 }, (_, i) => ({
  x: (i * 19) % 340,
  y: (i * 13) % 82,
  vx: (Math.random() - 0.5) * 14,
  vy: 14 + Math.random() * 20,
  size: 1.2 + Math.random() * 1.8,
  alpha: 0.35 + Math.random() * 0.55,
  phase: Math.random() * 6.28
}));

function getHeroIconSvg(kind, lightning) {
  if (kind === 1) {
    return lightning
      ? '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M6 16.3A4.5 4.5 0 0 1 7.5 8a5.5 5.5 0 0 1 10.6 1.5A3.5 3.5 0 0 1 17.5 16"/><path d="M13 12l-2.5 5H14l-2 4.5"/></svg>'
      : '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M6 15.5A4.5 4.5 0 0 1 7.5 7a5.5 5.5 0 0 1 10.6 1.5A3.5 3.5 0 0 1 17.5 15.5"/><path d="M8 18v3"/><path d="M12 18v3"/><path d="M16 18v3"/></svg>';
  }
  if (kind === 2) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M11 20A7 7 0 0 1 4 13c0-5 7-9 15-9 0 8-4 16-8 16z"/><path d="M4 20l9-9"/></svg>';
  }
  if (kind === 3) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="2.2"/><circle cx="12" cy="6.8" r="2.6"/><circle cx="17" cy="10.4" r="2.6"/><circle cx="15.1" cy="16.2" r="2.6"/><circle cx="8.9" cy="16.2" r="2.6"/><circle cx="7" cy="10.4" r="2.6"/></svg>';
  }
  if (kind === 4) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3q1 4 4 6.5t3 5.5a7 7 0 1 1-14 0c0-2 1-3.5 2.5-5 0 1.5 1 2.5 2 2.5.5-2.5 1.5-5.5 2.5-9.5z"/></svg>';
  }
  if (kind === 6) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M3 15c3-4 6-4 9 0s6 4 9 0"/><path d="M3 10c3-4 6-4 9 0s6 4 9 0"/></svg>';
  }
  if (kind === 7 || kind === 9) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6"><circle cx="9.5" cy="10.5" r="4.5"/><circle cx="16.5" cy="15.5" r="3"/></svg>';
  }
  if (kind === 5) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"><path d="M12 3v18"/><path d="M3 12h18"/><circle cx="12" cy="12" r="2.5"/></svg>';
  }
  // Snow / Dandelion crystal
  return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"><line x1="12" y1="3.5" x2="12" y2="20.5"/><line x1="4.6" y1="7.75" x2="19.4" y2="16.25"/><line x1="19.4" y1="7.75" x2="4.6" y2="16.25"/><circle cx="12" cy="12" r="2"/></svg>';
}

function updateHeroGradient(kind) {
  const darkMap = {
    0: 'linear-gradient(145deg, rgba(32, 62, 96, 0.88) 0%, rgba(20, 23, 30, 0.90) 100%)',
    1: 'linear-gradient(145deg, rgba(24, 52, 86, 0.90) 0%, rgba(18, 22, 32, 0.92) 100%)',
    2: 'linear-gradient(145deg, rgba(84, 42, 22, 0.86) 0%, rgba(24, 21, 22, 0.90) 100%)',
    3: 'linear-gradient(145deg, rgba(86, 36, 62, 0.86) 0%, rgba(24, 20, 28, 0.90) 100%)',
    4: 'linear-gradient(145deg, rgba(92, 38, 16, 0.88) 0%, rgba(24, 19, 18, 0.92) 100%)',
    5: 'linear-gradient(145deg, rgba(38, 44, 88, 0.88) 0%, rgba(18, 20, 30, 0.92) 100%)',
    6: 'linear-gradient(145deg, rgba(16, 78, 66, 0.88) 0%, rgba(18, 24, 30, 0.92) 100%)',
    7: 'linear-gradient(145deg, rgba(46, 68, 28, 0.86) 0%, rgba(20, 23, 22, 0.92) 100%)',
    8: 'linear-gradient(145deg, rgba(48, 62, 74, 0.86) 0%, rgba(22, 24, 28, 0.92) 100%)',
    9: 'linear-gradient(145deg, rgba(78, 52, 26, 0.86) 0%, rgba(24, 20, 18, 0.92) 100%)'
  };
  const lightMap = {
    0: 'linear-gradient(145deg, rgba(196, 224, 248, 0.94) 0%, rgba(248, 250, 252, 0.92) 100%)',
    1: 'linear-gradient(145deg, rgba(186, 212, 242, 0.94) 0%, rgba(245, 248, 252, 0.92) 100%)',
    2: 'linear-gradient(145deg, rgba(248, 216, 188, 0.94) 0%, rgba(252, 248, 244, 0.92) 100%)',
    3: 'linear-gradient(145deg, rgba(248, 206, 228, 0.94) 0%, rgba(252, 247, 250, 0.92) 100%)',
    4: 'linear-gradient(145deg, rgba(250, 212, 184, 0.94) 0%, rgba(252, 247, 244, 0.92) 100%)',
    5: 'linear-gradient(145deg, rgba(208, 214, 248, 0.94) 0%, rgba(247, 248, 252, 0.92) 100%)',
    6: 'linear-gradient(145deg, rgba(184, 236, 222, 0.94) 0%, rgba(245, 252, 250, 0.92) 100%)',
    7: 'linear-gradient(145deg, rgba(220, 238, 192, 0.94) 0%, rgba(248, 252, 244, 0.92) 100%)',
    8: 'linear-gradient(145deg, rgba(214, 226, 236, 0.94) 0%, rgba(248, 250, 252, 0.92) 100%)',
    9: 'linear-gradient(145deg, rgba(248, 226, 194, 0.94) 0%, rgba(252, 249, 244, 0.92) 100%)'
  };
  const card = $('flyoutHeroCard');
  if (card) {
    card.style.background = (flyoutTheme === 'light' ? lightMap : darkMap)[kind] || darkMap[0];
  }
}

function tickHeroAndVu() {
  // 1. Animate mini particles inside Living Hero Card
  const rect = heroCanvas.getBoundingClientRect();
  if (rect.width > 10 && rect.height > 10) {
    const w = Math.round(rect.width);
    const h = Math.round(rect.height);
    if (heroCanvas.width !== w || heroCanvas.height !== h) {
      heroCanvas.width = w;
      heroCanvas.height = h;
    }
    heroCtx.clearRect(0, 0, w, h);
    const k = state.kind;
    const isLight = flyoutTheme === 'light';
    const dt = paused ? 0 : 0.016;

    for (const p of heroParticles) {
      if (k === 4) {
        p.y -= p.vy * dt * 0.9;
        p.x += (state.windDirection * 18 + Math.sin(sim.time * 2 + p.phase) * 8) * dt;
        if (p.y < -4) { p.y = h + 4; p.x = Math.random() * w; }
      } else if (k === 7 || k === 9) {
        p.x += Math.sin(sim.time + p.phase) * 10 * dt;
        p.y += Math.cos(sim.time * 0.8 + p.phase) * 8 * dt;
        if (p.x < -8) p.x = w + 8; if (p.x > w + 8) p.x = -8;
        if (p.y < -8) p.y = h + 8; if (p.y > h + 8) p.y = -8;
      } else {
        p.x += (state.windDirection * 32 + Math.sin(sim.time * 1.5 + p.phase) * 9) * dt;
        p.y += (k === 1 ? p.vy * 4.2 : p.vy * 0.95) * dt;
        if (p.y > h + 6) { p.y = -6; p.x = Math.random() * w; }
        if (p.x > w + 8) p.x = -6; if (p.x < -8) p.x = w + 6;
      }

      const opa = (paused ? 0.25 : 0.68) * p.alpha;
      if (k === 1) {
        heroCtx.strokeStyle = isLight ? `rgba(38, 108, 198, ${opa})` : `rgba(186, 230, 253, ${opa})`;
        heroCtx.lineWidth = 1;
        heroCtx.beginPath();
        heroCtx.moveTo(p.x, p.y);
        heroCtx.lineTo(p.x - state.windDirection * 4, p.y - 8);
        heroCtx.stroke();
      } else if (k === 3) {
        heroCtx.fillStyle = `rgba(244, 114, 182, ${opa})`;
        heroCtx.beginPath(); heroCtx.ellipse(p.x, p.y, p.size * 1.3, p.size * 0.75, p.phase, 0, Math.PI * 2); heroCtx.fill();
      } else if (k === 2) {
        heroCtx.fillStyle = `rgba(234, 88, 12, ${opa})`;
        heroCtx.beginPath(); heroCtx.ellipse(p.x, p.y, p.size * 1.4, p.size * 0.8, p.phase, 0, Math.PI * 2); heroCtx.fill();
      } else if (k === 4) {
        heroCtx.fillStyle = `rgba(249, 115, 22, ${opa})`;
        heroCtx.beginPath(); heroCtx.arc(p.x, p.y, p.size, 0, Math.PI * 2); heroCtx.fill();
      } else if (k === 6) {
        heroCtx.fillStyle = `rgba(52, 211, 153, ${opa * 0.7})`;
        heroCtx.beginPath(); heroCtx.ellipse(p.x, p.y, p.size * 2.2, p.size, 0, 0, Math.PI * 2); heroCtx.fill();
      } else if (k === 7) {
        const fl = 0.35 + 0.65 * Math.abs(Math.sin(sim.time * 2 + p.phase));
        heroCtx.fillStyle = `rgba(190, 242, 100, ${opa * fl})`;
        heroCtx.beginPath(); heroCtx.arc(p.x, p.y, p.size * 1.3, 0, Math.PI * 2); heroCtx.fill();
      } else if (k === 9) {
        heroCtx.fillStyle = `rgba(253, 186, 116, ${opa * 0.42})`;
        heroCtx.beginPath(); heroCtx.arc(p.x, p.y, p.size * 2.8, 0, Math.PI * 2); heroCtx.fill();
      } else {
        heroCtx.fillStyle = isLight ? `rgba(56, 128, 206, ${opa * 0.8})` : `rgba(240, 248, 255, ${opa})`;
        heroCtx.beginPath(); heroCtx.arc(p.x, p.y, p.size, 0, Math.PI * 2); heroCtx.fill();
      }
    }
  }

  // 2. Live 8-bar mini VU meter inside Effects -> Audio card
  const vuBars = $('miniVuMeter') ? $('miniVuMeter').children : [];
  if (vuBars.length === 8) {
    for (let i = 0; i < 8; i++) {
      const lvl = state.audioReactive ? (sim.audioBands[i * 3] || 0.12) : 0.12;
      vuBars[i].style.height = `${Math.round(2 + lvl * 11)}px`;
      vuBars[i].style.opacity = state.audioReactive ? String(0.55 + lvl * 0.45) : '0.25';
    }
  }

  requestAnimationFrame(tickHeroAndVu);
}

function updateRangeFill(input) {
  if (!input) return;
  const min = Number(input.min || 0);
  const max = Number(input.max || 100);
  const val = Number(input.value || 0);
  const pct = max > min ? ((val - min) / (max - min)) * 100 : 0;
  input.style.setProperty('--pct', `${Math.max(0, Math.min(100, pct)).toFixed(1)}%`);
}

function applyAccentColor(paletteId) {
  const pal = THEME_PALETTES.find((p) => p.id === paletteId) || THEME_PALETTES[0];
  document.documentElement.style.setProperty('--accent', pal.accent);
}

function updateLiveReadout() {
  const kindObj = WEATHER_KINDS.find((w) => w.id === state.kind) || WEATHER_KINDS[0];
  const presetObj = PRESETS.find((p) => p.id === activePresetId);
  const moodObj = MOOD_SCENES.find((m) => m.id === activeMoodId);
  const kindLabel = currentLang === 'tr' ? kindObj.tr : kindObj.en;
  const heroLabel = presetObj
    ? (currentLang === 'tr' ? presetObj.tr : presetObj.en)
    : (moodObj ? (currentLang === 'tr' ? moodObj.tr : moodObj.en) : kindLabel);
  const moodLabel = moodObj ? (currentLang === 'tr' ? moodObj.tr : moodObj.en) : heroLabel;
  const modeSuffix = state.targetMode === 2
    ? ` · ${t('modeDesktopOnly')}`
    : (state.targetMode === 1 ? ` · ${t('modeSingleWin')}` : '');
  const fps = Math.max(30, Math.min(240, Math.round(sim.fpsSmoothed)));

  $('monitorReadout').textContent = `${moodLabel} · ${kindLabel}${modeSuffix}`;
  $('flyoutActiveMode').textContent = heroLabel;
  $('flyoutHeroIcon').innerHTML = getHeroIconSvg(state.kind, state.stormLightning);

  if (paused) {
    $('flyoutHeroSub').textContent = currentLang === 'tr' ? 'Duraklatıldı' : 'Paused';
  } else if (state.targetMode === 2) {
    $('flyoutHeroSub').textContent = currentLang === 'tr'
      ? `${Math.round(state.particleCount)} parçacık · Arkada · ${fps} FPS`
      : `${Math.round(state.particleCount)} flakes · Behind windows · ${fps} FPS`;
  } else {
    $('flyoutHeroSub').textContent = currentLang === 'tr'
      ? `${Math.round(state.particleCount)} parçacık · Akıcı ${fps} FPS`
      : `${Math.round(state.particleCount)} flakes · Smooth ${fps} FPS`;
  }
  updateHeroGradient(state.kind);
  $('btnStrikeLightning').hidden = !state.stormLightning;
}

function syncControlsFromState() {
  document.querySelectorAll('#weatherPresetGrid .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', btn.dataset.preset === activePresetId);
  });
  document.querySelectorAll('#moodScenesGrid .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', btn.dataset.mood === activeMoodId);
  });
  document.querySelectorAll('#targetModeSwitch .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.targetMode) === (state.targetMode ?? 0));
  });
  document.querySelectorAll('#dioramaGrid .dio-card').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.diorama) === state.dioramaScene);
  });
  document.querySelectorAll('#dioramaPosSwitch .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.dioPos) === (state.dioramaPos ?? 0));
  });
  document.querySelectorAll('#widgetStyleSwitch .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.widgetStyle) === (state.widgetStyle ?? 0));
  });
  document.querySelectorAll('#vizStyleSwitch .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.vizStyle) === (state.audioVizStyle ?? 0));
  });
  document.querySelectorAll('#paletteGrid .swatch-btn').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.palette) === state.themePalette);
  });
  document.querySelectorAll('#flyoutThemeSwitch .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', btn.dataset.flyTheme === flyoutTheme);
  });
  document.querySelectorAll('#flyoutLangSwitch .f-pill').forEach((btn) => {
    btn.classList.toggle('is-active', btn.dataset.flyLang === currentLang);
  });

  // Sliders + filled accent tracks
  const setSlider = (id, val, labelId, text) => {
    const el = $(id);
    if (!el) return;
    el.value = val;
    updateRangeFill(el);
    if (labelId && $(labelId)) $(labelId).textContent = text;
  };
  setSlider('rngDensity', state.particleCount, 'valDensity', String(Math.round(state.particleCount)));
  setSlider('rngSpeed', state.fallSpeed.toFixed(2), 'valSpeed', `${state.fallSpeed.toFixed(2)}×`);
  setSlider('rngWind', state.windDirection.toFixed(2), 'valWind', `${state.windDirection >= 0 ? '+' : ''}${state.windDirection.toFixed(2)}`);
  setSlider('rngGust', (state.gustiness ?? 0.26).toFixed(2), 'valGust', `${Math.round((state.gustiness ?? 0.26) * 100)}%`);
  setSlider('rngSize', (state.particleSize ?? 1.0).toFixed(2), 'valSize', `${(state.particleSize ?? 1.0).toFixed(2)}×`);
  setSlider('rngOpacity', (state.particleOpacity ?? 0.92).toFixed(2), 'valOpacity', `${Math.round((state.particleOpacity ?? 0.92) * 100)}%`);
  setSlider('rngAccum', (state.accumSpeed ?? 1.15).toFixed(2), 'valAccum', `${(state.accumSpeed ?? 1.15).toFixed(2)}×`);

  setSlider('rngVol', state.ambientSoundVolume.toFixed(2), 'valVol', `${Math.round(state.ambientSoundVolume * 100)}%`);
  setSlider('rngMixRain', state.ambientMixRain.toFixed(2), 'valMixRain', `${Math.round(state.ambientMixRain * 100)}%`);
  setSlider('rngMixFire', state.ambientMixFire.toFixed(2), 'valMixFire', `${Math.round(state.ambientMixFire * 100)}%`);
  setSlider('rngMixWind', state.ambientMixWind.toFixed(2), 'valMixWind', `${Math.round(state.ambientMixWind * 100)}%`);
  setSlider('rngMixCrickets', state.ambientMixCrickets.toFixed(2), 'valMixCrickets', `${Math.round(state.ambientMixCrickets * 100)}%`);
  setSlider('rngMixOcean', state.ambientMixOcean.toFixed(2), 'valMixOcean', `${Math.round(state.ambientMixOcean * 100)}%`);
  setSlider('rngMixFocus', state.ambientMixFocus.toFixed(2), 'valMixFocus', `${Math.round(state.ambientMixFocus * 100)}%`);

  // Switches
  $('chkFrost').checked = !!state.rimeFrost;
  $('chkBottomSnow').checked = !!state.bottomEdgeSnow;
  $('chkIcicles').checked = !!state.icicles;
  $('chkDroplets').checked = !!state.windowDroplets;
  $('chkLightning').checked = !!state.stormLightning;
  $('chkCursorWind').checked = !!state.cursorWind;
  $('chkClickRipple').checked = !!state.clickRipple;
  $('chkTypingBreeze').checked = !!state.typingBreeze;
  $('chkDayNight').checked = !!state.dayNightTint;
  $('chkAudioReact').checked = !!state.audioReactive;
  $('chkWidget').checked = !!state.desktopWidget;
  $('chkBreakAtmo').checked = !!state.pomoBreakAtmosphere;
  $('chkZenDim').checked = !!state.zenDimWallpaper;
  $('chkZenDio').checked = !!state.zenShowDiorama;
  $('chkZenBreath').checked = !!state.zenBreathingPacer;

  $('chkSfxFrost').checked = !!state.sfxFrostWipe;
  $('chkSfxIcicle').checked = !!state.sfxIcicleSnap;
  $('chkSfxRipple').checked = !!state.sfxClickRipple;
  $('chkSfxDiorama').checked = !!state.sfxDiorama;

  applyAccentColor(state.themePalette);
  sim.setState(state);
  dsp.applyState({
    volume: state.ambientSoundVolume,
    rain: state.ambientMixRain,
    fire: state.ambientMixFire,
    wind: state.ambientMixWind,
    crickets: state.ambientMixCrickets,
    ocean: state.ambientMixOcean,
    focus: state.ambientMixFocus,
    sfxFrostWipe: state.sfxFrostWipe,
    sfxIcicleSnap: state.sfxIcicleSnap,
    sfxClickRipple: state.sfxClickRipple,
    sfxDiorama: state.sfxDiorama
  });
  $('liveSceneCode').textContent = encodeSceneCode(state);
  updateLiveReadout();
}

function buildDynamicGrids() {
  // 13 real Rime Presets in Weather tab
  const pGrid = $('weatherPresetGrid');
  pGrid.innerHTML = '';
  for (const pr of PRESETS) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'f-pill f-pill-left';
    btn.dataset.preset = pr.id;
    btn.innerHTML = `<span class="mood-dot" style="background:${pr.dot}"></span><span>${currentLang === 'tr' ? pr.tr : pr.en}</span>`;
    btn.addEventListener('click', () => {
      activePresetId = pr.id;
      activeMoodId = '';
      preBreakSnapshot = null;
      state = { ...state, ...pr.patch };
      syncControlsFromState();
    });
    pGrid.appendChild(btn);
  }

  // 7 Color Mood Swatches in Effects tab
  const palGrid = $('paletteGrid');
  palGrid.innerHTML = '';
  for (const p of THEME_PALETTES) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'swatch-btn';
    btn.dataset.palette = String(p.id);
    btn.innerHTML = `<span class="swatch-dot" style="background:${p.accent}"></span><span>${currentLang === 'tr' ? p.shortTr : p.shortEn}</span>`;
    btn.addEventListener('click', () => {
      state.themePalette = p.id;
      syncControlsFromState();
    });
    palGrid.appendChild(btn);
  }

  // 6 Signature Mood Scenes in Scene tab
  const moodGrid = $('moodScenesGrid');
  moodGrid.innerHTML = '';
  for (const m of MOOD_SCENES) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'f-pill f-pill-left';
    btn.dataset.mood = m.id;
    btn.innerHTML = `<span class="mood-dot" style="background:${m.dot}"></span><span>${currentLang === 'tr' ? m.tr : m.en}</span>`;
    btn.addEventListener('click', () => {
      activeMoodId = m.id;
      activePresetId = '';
      preBreakSnapshot = null;
      state = {
        ...state,
        ...m.state,
        ambientSound: dsp.running,
        targetMode: state.targetMode,
        typingBreeze: state.typingBreeze,
        widgetStyle: state.widgetStyle,
        pomoBreakAtmosphere: state.pomoBreakAtmosphere
      };
      syncControlsFromState();
    });
    moodGrid.appendChild(btn);
  }

  // 2-Col Rich Taskbar Diorama Cards in Scene tab
  const dioGrid = $('dioramaGrid');
  dioGrid.innerHTML = '';
  for (const d of DIORAMA_SCENES) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'dio-card';
    btn.dataset.diorama = String(d.id);
    btn.style.setProperty('--dio-dot', d.dot);
    btn.innerHTML = `
      <span class="dio-card-top"><span class="mood-dot" style="background:${d.dot}"></span><span>${currentLang === 'tr' ? d.tr : d.en}</span></span>
      <span class="dio-card-desc">${currentLang === 'tr' ? d.descTr : d.descEn}</span>
    `;
    btn.addEventListener('click', () => {
      activeMoodId = '';
      state.dioramaScene = d.id;
      syncControlsFromState();
    });
    dioGrid.appendChild(btn);
  }
}

function switchTab(targetName) {
  const rail = document.querySelector('.flyout-tabs');
  document.querySelectorAll('.tab-btn').forEach((b) => {
    const active = b.dataset.tab === targetName;
    b.classList.toggle('is-active', active);
    b.setAttribute('aria-selected', String(active));
    if (active && rail) {
      rail.style.setProperty('--tab-idx', b.dataset.tabIdx || '0');
    }
  });
  document.querySelectorAll('.tab-panel').forEach((p) => {
    p.classList.toggle('is-active', p.dataset.panel === targetName);
  });
}

function setFlyoutTheme(mode) {
  flyoutTheme = mode;
  $('rimeFlyout').classList.toggle('is-light', mode === 'light');
  $('btnHeroTheme').classList.toggle('is-active', mode === 'light');
  updateHeroGradient(state.kind);
  syncControlsFromState();
}

function applyLanguage(lang) {
  currentLang = lang;
  document.documentElement.lang = lang;
  sim.setLang(lang);

  document.querySelectorAll('.lang-btn').forEach((btn) => {
    btn.classList.toggle('is-active', btn.dataset.lang === lang);
  });
  document.querySelectorAll('[data-i18n]').forEach((el) => {
    const key = el.getAttribute('data-i18n');
    if (key) el.textContent = t(key);
  });

  $('inpSceneCode').placeholder = t('sharePlaceholder');
  $('lblSoundBtn').textContent = dsp.running ? t('demoSoundOn') : t('demoSoundOff');
  $('lblZenBtn').textContent = sim.zenMode ? t('demoExitZen') : t('demoZenBtn');
  $('btnFlyoutZen').textContent = sim.zenMode ? t('lblExitZenFull') : t('lblEnterZen');
  $('btnPomoStart').textContent = sim.pomodoro.running ? t('lblPauseTimer') : t('lblStartTimer');

  buildDynamicGrids();
  updatePomoDisplay();
  syncControlsFromState();
}

function syncSoundUi(isOn) {
  state.ambientSound = isOn;
  $('chkSoundMaster').checked = isOn;
  $('btnToggleSound').classList.toggle('is-active', isOn);
  $('lblSoundBtn').textContent = isOn ? t('demoSoundOn') : t('demoSoundOff');
  $('liveSceneCode').textContent = encodeSceneCode(state);
}

async function toggleSound(forceState) {
  const target = typeof forceState === 'boolean' ? forceState : !dsp.running;
  const active = await dsp.setEnabled(target);
  syncSoundUi(active);
}

function syncZenUi(enabled) {
  sim.setZenMode(enabled);
  $('btnToggleZen').classList.toggle('is-active', enabled);
  $('lblZenBtn').textContent = enabled ? t('demoExitZen') : t('demoZenBtn');
  $('btnFlyoutZen').textContent = enabled ? t('lblExitZenFull') : t('lblEnterZen');
}

function getPomoDurations() {
  if (pomoPreset === 'deep') return { focus: 50 * 60, breakSec: 10 * 60 };
  if (pomoPreset === 'sprint') return { focus: 15 * 60, breakSec: 3 * 60 };
  return { focus: 25 * 60, breakSec: 5 * 60 };
}

function updatePomoDisplay() {
  const rem = sim.pomodoro.remainingSec;
  const mm = String(Math.floor(rem / 60)).padStart(2, '0');
  const ss = String(rem % 60).padStart(2, '0');
  $('pomoDisplay').textContent = `${mm}:${ss}`;

  const prog = 1 - rem / Math.max(1, sim.pomodoro.totalSec);
  $('pomoProgFill').style.width = `${Math.round(Math.max(0, Math.min(1, prog)) * 100)}%`;

  const dots = $('pomoDots').children;
  for (let i = 0; i < dots.length; i++) {
    dots[i].classList.toggle('is-lit', i < sim.pomodoro.completed);
  }
  const sess = Math.min(4, (sim.pomodoro.completed % 4) + 1);
  $('flyoutFocusKicker').textContent = sim.pomodoro.phase === 'break'
    ? (currentLang === 'tr' ? 'KISA MOLA · DİNLEN' : 'SHORT BREAK · REST')
    : (currentLang === 'tr' ? `DERİN ODAK · OTURUM ${sess} / 4` : `DEEP FOCUS · SESSION ${sess} / 4`);
}

function applyBreakAtmosphereIfEnabled() {
  if (!state.pomoBreakAtmosphere || preBreakSnapshot) return;
  preBreakSnapshot = {
    kind: state.kind,
    particleCount: state.particleCount,
    fallSpeed: state.fallSpeed,
    windDirection: state.windDirection,
    gustiness: state.gustiness,
    stormLightning: state.stormLightning,
    activeMoodId,
    activePresetId
  };
  const hr = new Date().getHours();
  const isDay = hr >= 7 && hr < 19;
  state.kind = isDay ? 3 : 7;
  state.particleCount = isDay ? 220 : 140;
  state.fallSpeed = isDay ? 0.68 : 0.62;
  state.windDirection = isDay ? 0.24 : 0.08;
  state.gustiness = isDay ? 0.36 : 0.24;
  state.stormLightning = false;
  activeMoodId = '';
  activePresetId = isDay ? 'sakura' : 'fireflies';
  syncControlsFromState();
}

function restorePreBreakAtmosphere() {
  if (!preBreakSnapshot) return;
  state.kind = preBreakSnapshot.kind;
  state.particleCount = preBreakSnapshot.particleCount;
  state.fallSpeed = preBreakSnapshot.fallSpeed;
  state.windDirection = preBreakSnapshot.windDirection;
  state.gustiness = preBreakSnapshot.gustiness;
  state.stormLightning = preBreakSnapshot.stormLightning;
  activeMoodId = preBreakSnapshot.activeMoodId;
  activePresetId = preBreakSnapshot.activePresetId;
  preBreakSnapshot = null;
  syncControlsFromState();
}

function setPomoPhase(phase, playBurst = false) {
  const dur = getPomoDurations();
  sim.pomodoro.phase = phase;
  sim.pomodoro.totalSec = phase === 'break' ? dur.breakSec : dur.focus;
  sim.pomodoro.remainingSec = sim.pomodoro.totalSec;
  document.querySelectorAll('#pomoPhaseSwitch .f-pill').forEach((b) => {
    b.classList.toggle('is-active', b.dataset.phase === phase);
  });
  if (phase === 'break') applyBreakAtmosphereIfEnabled();
  else restorePreBreakAtmosphere();
  if (playBurst) sim.triggerCelebrationBurst();
  updatePomoDisplay();
}

function advancePomodoroPhase(playBurst = true) {
  if (sim.pomodoro.phase === 'focus') {
    sim.pomodoro.completed = (sim.pomodoro.completed % 4) + 1;
    setPomoPhase('break', playBurst);
  } else {
    setPomoPhase('focus', playBurst);
  }
}

function togglePomoRunning() {
  if (sim.pomodoro.running) {
    sim.pomodoro.running = false;
    window.clearInterval(pomoTimer);
    pomoTimer = null;
    $('btnPomoStart').textContent = t('lblStartTimer');
  } else {
    sim.pomodoro.running = true;
    $('btnPomoStart').textContent = t('lblPauseTimer');
    pomoTimer = window.setInterval(() => {
      if (sim.pomodoro.remainingSec > 0) {
        sim.pomodoro.remainingSec -= 1;
        updatePomoDisplay();
      } else {
        advancePomodoroPhase(true);
      }
    }, 1000);
  }
}

function bindUi() {
  document.querySelectorAll('.lang-btn').forEach((btn) => {
    btn.addEventListener('click', () => applyLanguage(btn.dataset.lang));
  });
  document.querySelectorAll('#flyoutLangSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => applyLanguage(btn.dataset.flyLang));
  });

  // Hero 4 icon buttons
  $('btnHeroFocus').addEventListener('click', () => switchTab('focus'));
  $('btnHeroPause').addEventListener('click', () => {
    paused = !paused;
    sim.setPaused(paused);
    $('btnHeroPause').classList.toggle('is-active', paused);
    $('icoHeroPause').innerHTML = paused
      ? '<polygon points="7,5 19,12 7,19"/>'
      : '<rect x="6.5" y="5.5" width="3.5" height="13" rx="1"/><rect x="14" y="5.5" width="3.5" height="13" rx="1"/>';
    updateLiveReadout();
  });
  $('btnHeroMelt').addEventListener('click', () => sim.meltSnow());
  $('btnHeroTheme').addEventListener('click', () => setFlyoutTheme(flyoutTheme === 'dark' ? 'light' : 'dark'));

  document.querySelectorAll('#flyoutThemeSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => setFlyoutTheme(btn.dataset.flyTheme));
  });

  // 5-Tab spring navigation
  document.querySelectorAll('.tab-btn').forEach((btn) => {
    btn.addEventListener('click', () => switchTab(btn.dataset.tab));
  });

  // Weather tab actions: Auto-Cycle & Reset
  $('btnAutoCycle').addEventListener('click', () => {
    if (autoCycleTimer) {
      window.clearInterval(autoCycleTimer);
      autoCycleTimer = null;
      $('btnAutoCycle').classList.remove('is-active');
    } else {
      $('btnAutoCycle').classList.add('is-active');
      autoCycleTimer = window.setInterval(() => {
        const idx = PRESETS.findIndex((p) => p.id === activePresetId);
        const next = PRESETS[(idx + 1) % PRESETS.length];
        activePresetId = next.id;
        activeMoodId = '';
        state = { ...state, ...next.patch };
        syncControlsFromState();
      }, 4500);
    }
  });
  $('btnResetPhys').addEventListener('click', () => {
    activeMoodId = 'alpine';
    activePresetId = 'heavy_snow';
    state = { ...state, ...MOOD_SCENES[0].state, ambientSound: dsp.running };
    syncControlsFromState();
  });

  // Physics inline sliders
  const bindNum = (id, field) => {
    $(id).addEventListener('input', (e) => {
      activeMoodId = '';
      state[field] = Number(e.target.value);
      syncControlsFromState();
    });
  };
  bindNum('rngDensity', 'particleCount');
  bindNum('rngSpeed', 'fallSpeed');
  bindNum('rngWind', 'windDirection');
  bindNum('rngGust', 'gustiness');
  bindNum('rngSize', 'particleSize');
  bindNum('rngOpacity', 'particleOpacity');
  bindNum('rngAccum', 'accumSpeed');

  // Effect switches
  $('chkFrost').addEventListener('change', (e) => { state.rimeFrost = e.target.checked; syncControlsFromState(); });
  $('chkBottomSnow').addEventListener('change', (e) => { state.bottomEdgeSnow = e.target.checked; syncControlsFromState(); });
  $('chkIcicles').addEventListener('change', (e) => { state.icicles = e.target.checked; syncControlsFromState(); });
  $('chkDroplets').addEventListener('change', (e) => { state.windowDroplets = e.target.checked; syncControlsFromState(); });
  $('chkLightning').addEventListener('change', (e) => {
    state.stormLightning = e.target.checked;
    if (e.target.checked) sim.triggerLightning();
    syncControlsFromState();
  });
  $('chkCursorWind').addEventListener('change', (e) => { state.cursorWind = e.target.checked; syncControlsFromState(); });
  $('chkClickRipple').addEventListener('change', (e) => { state.clickRipple = e.target.checked; syncControlsFromState(); });
  $('chkTypingBreeze').addEventListener('change', (e) => { state.typingBreeze = e.target.checked; syncControlsFromState(); });
  $('chkDayNight').addEventListener('change', (e) => { state.dayNightTint = e.target.checked; syncControlsFromState(); });
  $('chkAudioReact').addEventListener('change', (e) => { state.audioReactive = e.target.checked; syncControlsFromState(); });

  document.querySelectorAll('#vizStyleSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => {
      state.audioVizStyle = Number(btn.dataset.vizStyle);
      state.audioReactive = true;
      syncControlsFromState();
    });
  });

  // Ambient DSP & Touch SFX expandable drawer
  $('btnToggleSound').addEventListener('click', () => toggleSound());
  $('chkSoundMaster').addEventListener('change', (e) => toggleSound(e.target.checked));
  $('btnSfxPopover').addEventListener('click', () => {
    const dr = $('sfxDrawer');
    dr.hidden = !dr.hidden;
    $('btnSfxPopover').classList.toggle('is-active', !dr.hidden);
  });

  bindNum('rngVol', 'ambientSoundVolume');
  bindNum('rngMixRain', 'ambientMixRain');
  bindNum('rngMixFire', 'ambientMixFire');
  bindNum('rngMixWind', 'ambientMixWind');
  bindNum('rngMixCrickets', 'ambientMixCrickets');
  bindNum('rngMixOcean', 'ambientMixOcean');
  bindNum('rngMixFocus', 'ambientMixFocus');

  $('chkSfxFrost').addEventListener('change', (e) => { state.sfxFrostWipe = e.target.checked; syncControlsFromState(); });
  $('chkSfxIcicle').addEventListener('change', (e) => { state.sfxIcicleSnap = e.target.checked; syncControlsFromState(); });
  $('chkSfxRipple').addEventListener('change', (e) => { state.sfxClickRipple = e.target.checked; syncControlsFromState(); });
  $('chkSfxDiorama').addEventListener('change', (e) => { state.sfxDiorama = e.target.checked; syncControlsFromState(); });

  // Scene tab controls + inline Copy/Paste RIME1 buttons
  $('btnFlyoutCopy').addEventListener('click', async () => {
    try {
      await navigator.clipboard.writeText(encodeSceneCode(state));
      $('flyoutSceneHdr').textContent = currentLang === 'tr' ? 'Kod kopyalandı' : 'Scene code copied';
      window.setTimeout(() => { $('flyoutSceneHdr').textContent = t('lblSigScenes'); }, 1800);
    } catch { /* ignore */ }
  });
  $('btnFlyoutPaste').addEventListener('click', async () => {
    try {
      const txt = await navigator.clipboard.readText();
      const dec = decodeSceneCode(txt);
      if (dec) {
        activeMoodId = '';
        activePresetId = '';
        state = { ...state, ...dec, ambientSound: dsp.running };
        syncControlsFromState();
        $('flyoutSceneHdr').textContent = currentLang === 'tr' ? 'Sahne uygulandı' : 'Scene applied';
      } else {
        $('flyoutSceneHdr').textContent = currentLang === 'tr' ? 'Geçersiz RIME1 kodu' : 'Invalid RIME1 code';
      }
      window.setTimeout(() => { $('flyoutSceneHdr').textContent = t('lblSigScenes'); }, 1800);
    } catch {
      document.getElementById('share')?.scrollIntoView({ behavior: 'smooth' });
      $('inpSceneCode')?.focus();
    }
  });

  document.querySelectorAll('#dioramaPosSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => { state.dioramaPos = Number(btn.dataset.dioPos); syncControlsFromState(); });
  });
  $('chkWidget').addEventListener('change', (e) => { state.desktopWidget = e.target.checked; syncControlsFromState(); });
  document.querySelectorAll('#widgetStyleSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => { state.widgetStyle = Number(btn.dataset.widgetStyle); syncControlsFromState(); });
  });

  // System tab: Target Mode
  document.querySelectorAll('#targetModeSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => { state.targetMode = Number(btn.dataset.targetMode); syncControlsFromState(); });
  });

  // Toolbar & Zen controls
  $('btnToggleZen').addEventListener('click', () => syncZenUi(!sim.zenMode));
  $('btnFlyoutZen').addEventListener('click', () => syncZenUi(!sim.zenMode));
  $('chkZenDim').addEventListener('change', (e) => { state.zenDimWallpaper = e.target.checked; syncControlsFromState(); });
  $('chkZenDio').addEventListener('change', (e) => { state.zenShowDiorama = e.target.checked; syncControlsFromState(); });
  $('chkZenBreath').addEventListener('change', (e) => { state.zenBreathingPacer = e.target.checked; syncControlsFromState(); });
  $('chkBreakAtmo').addEventListener('change', (e) => {
    state.pomoBreakAtmosphere = e.target.checked;
    if (!e.target.checked) restorePreBreakAtmosphere();
  });
  $('btnMeltSnow').addEventListener('click', () => sim.meltSnow());
  $('btnStrikeLightning').addEventListener('click', () => sim.triggerLightning());

  // Pomodoro controls
  document.querySelectorAll('#pomoPresetSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => {
      pomoPreset = btn.dataset.pomoPreset;
      document.querySelectorAll('#pomoPresetSwitch .f-pill').forEach((b) => {
        b.classList.toggle('is-active', b.dataset.pomoPreset === pomoPreset);
      });
      setPomoPhase(sim.pomodoro.phase, false);
    });
  });
  $('btnPomoStart').addEventListener('click', togglePomoRunning);
  $('btnPomoReset').addEventListener('click', () => {
    if (sim.pomodoro.running) togglePomoRunning();
    setPomoPhase(sim.pomodoro.phase, false);
  });
  $('btnPomoSkip').addEventListener('click', () => advancePomodoroPhase(true));
  document.querySelectorAll('#pomoPhaseSwitch .f-pill').forEach((btn) => {
    btn.addEventListener('click', () => setPomoPhase(btn.dataset.phase, false));
  });

  // Keyboard shortcuts + Typing Breeze
  window.addEventListener('keydown', (e) => {
    if (document.activeElement && document.activeElement.tagName === 'INPUT') return;
    if (e.key === 'Escape' && sim.zenMode) { syncZenUi(false); return; }
    if (e.code === 'Space' && sim.zenMode) { e.preventDefault(); togglePomoRunning(); return; }
    if (!e.ctrlKey && !e.altKey && !e.metaKey && (e.key.length === 1 || e.key === 'Backspace')) {
      sim.triggerTypingBreeze(e.key);
    }
  });

  // Share section Copy & Import
  $('btnCopySceneCode').addEventListener('click', async () => {
    try {
      await navigator.clipboard.writeText($('liveSceneCode').textContent);
      $('btnCopySceneCode').textContent = t('shareCopied');
      window.setTimeout(() => { $('btnCopySceneCode').textContent = t('shareCopy'); }, 1600);
    } catch { /* ignore */ }
  });

  const handleLoadCode = () => {
    const dec = decodeSceneCode($('inpSceneCode').value);
    const status = $('shareStatus');
    if (!dec) {
      status.textContent = t('shareInvalid');
      status.className = 'share-status mono is-err';
      return;
    }
    activeMoodId = '';
    activePresetId = '';
    preBreakSnapshot = null;
    state = { ...state, ...dec, ambientSound: dsp.running };
    syncControlsFromState();
    status.textContent = t('shareLoaded');
    status.className = 'share-status mono is-ok';
  };
  $('btnLoadSceneCode').addEventListener('click', handleLoadCode);
  $('inpSceneCode').addEventListener('keydown', (e) => { if (e.key === 'Enter') handleLoadCode(); });

  if ($('btnCopyBuild') && $('buildCmdPre')) {
    $('btnCopyBuild').addEventListener('click', async () => {
      try {
        await navigator.clipboard.writeText($('buildCmdPre').textContent);
        $('btnCopyBuild').textContent = t('footerCopied');
        window.setTimeout(() => { $('btnCopyBuild').textContent = t('footerCopyCmd'); }, 1600);
      } catch { /* ignore */ }
    });
  }

  const ro = new ResizeObserver(() => sim.resize());
  ro.observe($('rimeCanvas').parentElement);
}

async function hydrateGitHubRelease() {
  try {
    const res = await fetch('https://api.github.com/repos/qu3zel/RIME/releases/latest', {
      headers: { Accept: 'application/vnd.github+json' }
    });
    if (!res.ok) return;
    const data = await res.json();
    if (data.tag_name) {
      $('liveVersionTag').textContent = data.tag_name;
      $('heroReleaseVer').textContent = data.tag_name;
    }
    if (Array.isArray(data.assets)) {
      const exe = data.assets.find((a) => /rime\.exe$/i.test(a.name)) || data.assets.find((a) => /\.exe$/i.test(a.name));
      if (exe && exe.browser_download_url) {
        $('headerDownloadLink').href = exe.browser_download_url;
        $('heroDownloadLink').href = exe.browser_download_url;
        $('footerDownloadLink').href = exe.browser_download_url;
        if (exe.size > 0) {
          $('statBinarySize').textContent = `${(exe.size / (1024 * 1024)).toFixed(2)} MB`;
        }
      }
    }
  } catch { /* offline fallback */ }
}

// ============================================================================
// Page-Level Restrained Atmosphere & Fluent Motion Enhancements
// ============================================================================
function initPagePolish() {
  const reduced = window.matchMedia('(prefers-reduced-motion: reduce)').matches;

  // 1. Scroll-aware frosted header & active nav section tracking
  const header = $('siteHeader');
  const navLinks = Array.from(document.querySelectorAll('.main-nav a'));
  const sections = navLinks
    .map((a) => document.querySelector(a.getAttribute('href')))
    .filter(Boolean);

  const onScroll = () => {
    if (header) header.classList.toggle('is-scrolled', window.scrollY > 12);
    let currentId = '';
    const probe = window.scrollY + 140;
    for (const sec of sections) {
      if (sec.offsetTop <= probe) currentId = sec.id;
    }
    navLinks.forEach((a) => {
      a.classList.toggle('is-current', a.getAttribute('href') === `#${currentId}`);
    });
  };
  window.addEventListener('scroll', onScroll, { passive: true });
  onScroll();

  // 2. Smooth scroll-triggered reveals (trigger once, unobserve cleanly)
  const revealEls = document.querySelectorAll('[data-reveal]');
  if (reduced || !('IntersectionObserver' in window)) {
    revealEls.forEach((el) => el.classList.add('is-visible'));
  } else {
    const io = new IntersectionObserver((entries) => {
      for (const entry of entries) {
        if (entry.isIntersecting) {
          entry.target.classList.add('is-visible');
          io.unobserve(entry.target);
        }
      }
    }, { threshold: 0.08, rootMargin: '0px 0px -36px 0px' });
    revealEls.forEach((el) => io.observe(el));
  }

  // 3. Windows 11 Fluent 2 pointer reveal spotlight on cards
  document.querySelectorAll('.fluent-card').forEach((card) => {
    card.addEventListener('pointermove', (e) => {
      const r = card.getBoundingClientRect();
      card.style.setProperty('--mx', `${(e.clientX - r.left).toFixed(1)}px`);
      card.style.setProperty('--my', `${(e.clientY - r.top).toFixed(1)}px`);
    });
  });

  // 4. Tactile live keycap press feedback in Keyboard Controls card
  const setKbdPressed = (key, down) => {
    document.querySelectorAll('kbd[data-key]').forEach((el) => {
      const target = el.getAttribute('data-key');
      if (target && target.toLowerCase() === key.toLowerCase()) {
        el.classList.toggle('is-pressed', down);
      }
    });
  };
  window.addEventListener('keydown', (e) => setKbdPressed(e.key, true));
  window.addEventListener('keyup', (e) => setKbdPressed(e.key, false));

  // 5. Crisp one-shot stat count-up on initial load
  if (!reduced) {
    document.querySelectorAll('[data-count-to]').forEach((el) => {
      const target = Number(el.dataset.countTo);
      const suffix = el.dataset.countSuffix || '';
      const dec = Number(el.dataset.countDec || 0);
      if (!Number.isFinite(target)) return;
      const start = performance.now();
      const dur = 680;
      const step = (now) => {
        const p = Math.min(1, (now - start) / dur);
        const eased = 1 - Math.pow(1 - p, 3);
        const v = target * eased;
        el.textContent = `${dec > 0 ? v.toFixed(dec) : Math.round(v)}${suffix}`;
        if (p < 1) requestAnimationFrame(step);
      };
      requestAnimationFrame(step);
    });
  }

  // 6. Live 10-engine synced Rime background atmosphere canvas (mirrors demo atmosphere!)
  const atmo = $('pageAtmoCanvas');
  const atmoBtn = $('btnPageAtmo');
  if (!atmo) return;
  let pageAtmoOn = !reduced;
  if (atmoBtn) {
    atmoBtn.classList.toggle('is-active', pageAtmoOn);
    atmoBtn.setAttribute('aria-pressed', String(pageAtmoOn));
    atmo.classList.toggle('is-off', !pageAtmoOn);
    atmoBtn.addEventListener('click', () => {
      pageAtmoOn = !pageAtmoOn;
      atmoBtn.classList.toggle('is-active', pageAtmoOn);
      atmoBtn.setAttribute('aria-pressed', String(pageAtmoOn));
      atmo.classList.toggle('is-off', !pageAtmoOn);
    });
  }

  const actx = atmo.getContext('2d');
  let aw = 0, ah = 0, adpr = 1;
  let lastScrollY = window.scrollY;
  let scrollKick = 0;
  let pointerX = -999, pointerY = -999, pointerVx = 0;

  const resizeAtmo = () => {
    aw = window.innerWidth;
    ah = window.innerHeight;
    adpr = Math.min(window.devicePixelRatio || 1, 2);
    atmo.width = Math.round(aw * adpr);
    atmo.height = Math.round(ah * adpr);
  };
  resizeAtmo();
  window.addEventListener('resize', resizeAtmo, { passive: true });
  window.addEventListener('scroll', () => {
    const dy = window.scrollY - lastScrollY;
    lastScrollY = window.scrollY;
    scrollKick = Math.max(-24, Math.min(24, scrollKick - dy * 0.11));
  }, { passive: true });
  window.addEventListener('pointermove', (e) => {
    if (pointerX > -500) pointerVx = Math.max(-35, Math.min(35, (e.clientX - pointerX) * 0.8));
    pointerX = e.clientX;
    pointerY = e.clientY;
  }, { passive: true });

  const COUNT = 92;
  const makeMote = (randomY = true) => {
    const depth = 0.35 + Math.random() * 0.85;
    return {
      x: Math.random() * Math.max(aw, 1280),
      y: randomY ? Math.random() * Math.max(ah, 800) : -14 - Math.random() * 40,
      depth,
      r: (1.1 + Math.random() * 2.2) * depth,
      vx: (Math.random() - 0.5) * 14,
      vy: (20 + Math.random() * 34) * depth,
      phase: Math.random() * 6.28,
      angle: Math.random() * 6.28,
      spin: (Math.random() - 0.5) * 2.4,
      hue: Math.random(),
      crystal: Math.random() < 0.22
    };
  };
  const motes = Array.from({ length: COUNT }, () => makeMote(true));
  const bgMeteors = [];

  let lastTs = performance.now();
  let bgTime = 0;

  const drawCrystal = (ctx, x, y, r, rot, alpha) => {
    ctx.save();
    ctx.translate(x, y);
    ctx.rotate(rot);
    ctx.strokeStyle = `rgba(224, 242, 254, ${alpha})`;
    ctx.lineWidth = 0.85;
    for (let a = 0; a < 3; a++) {
      const ang = a * (Math.PI / 3);
      const dx = Math.cos(ang) * r;
      const dy = Math.sin(ang) * r;
      ctx.beginPath();
      ctx.moveTo(-dx, -dy);
      ctx.lineTo(dx, dy);
      ctx.stroke();
    }
    ctx.restore();
  };

  const tickAtmo = (now) => {
    const dt = Math.min(0.05, Math.max(0.001, (now - lastTs) / 1000));
    lastTs = now;
    bgTime += dt;

    if (pageAtmoOn && !document.hidden) {
      actx.save();
      actx.setTransform(adpr, 0, 0, adpr, 0, 0);
      actx.clearRect(0, 0, aw, ah);
      scrollKick *= 0.90;
      pointerVx *= 0.86;

      const k = state.kind;
      const windX = (state.windDirection ?? 0.14) * 58 + Math.sin(bgTime * 0.55) * (state.gustiness ?? 0.26) * 26;
      const speedMul = Math.max(0.45, Math.min(1.6, state.fallSpeed ?? 0.92));

      // Subtle northern light curtains across upper sky when Aurora is active
      if (k === 6) {
        actx.save();
        actx.globalCompositeOperation = 'screen';
        const bands = [
          { y: 0.14, amp: 32, freq: 0.0028, spd: 0.35, c: 'rgba(52, 211, 153, 0.09)' },
          { y: 0.22, amp: 24, freq: 0.0038, spd: -0.28, c: 'rgba(56, 189, 248, 0.08)' }
        ];
        for (const b of bands) {
          const g = actx.createLinearGradient(0, ah * b.y - 90, 0, ah * b.y + 130);
          g.addColorStop(0, 'rgba(0,0,0,0)');
          g.addColorStop(0.5, b.c);
          g.addColorStop(1, 'rgba(0,0,0,0)');
          actx.fillStyle = g;
          actx.beginPath();
          actx.moveTo(0, ah * b.y + 140);
          for (let x = 0; x <= aw; x += 36) {
            const y = ah * b.y + Math.sin(x * b.freq + bgTime * b.spd) * b.amp;
            actx.lineTo(x, y);
          }
          actx.lineTo(aw, ah * b.y + 150);
          actx.closePath();
          actx.fill();
        }
        actx.restore();
      }

      // Limit visible count for sparser cinematic modes (Bokeh / Fireflies)
      const activeCount = k === 9 ? 26 : (k === 7 ? 38 : (k === 2 || k === 3 ? 52 : COUNT));

      for (let i = 0; i < activeCount; i++) {
        const m = motes[i];
        if (k === 1) {
          // Rain streaks
          m.x += (windX * 1.4) * dt * m.depth;
          m.y += (340 * speedMul) * dt * m.depth;
        } else if (k === 4) {
          // Rising hearth embers
          m.x += (windX * 0.45 + Math.sin(bgTime * 1.8 + m.phase) * 18) * dt;
          m.y -= (34 * speedMul * m.depth) * dt;
        } else if (k === 7) {
          // Wandering fireflies
          m.x += Math.sin(bgTime * 0.75 + m.phase) * 18 * dt;
          m.y += Math.cos(bgTime * 0.62 + m.phase * 1.3) * 14 * dt;
        } else if (k === 9) {
          // Slow Lo-Fi bokeh
          m.x += (windX * 0.14 + Math.sin(bgTime * 0.3 + m.phase) * 7) * dt;
          m.y -= (8 * m.depth) * dt;
        } else {
          // Snow, Leaves, Sakura, Dandelion, Starfall, Aurora dust
          const sway = (k === 2 || k === 3 || k === 8) ? 26 : 15;
          m.x += (windX * 0.55 + Math.sin(bgTime * 1.15 + m.phase) * sway) * dt * m.depth;
          m.y += ((k === 0 ? 34 : 26) * speedMul) * dt * m.depth + scrollKick * 1.5 * dt;
          m.angle += m.spin * dt;
        }

        // Gentle cursor air-wake
        if (pointerX > -500) {
          const dx = m.x - pointerX;
          const dy = m.y - pointerY;
          const d2 = dx * dx + dy * dy;
          if (d2 < 14400 && d2 > 4) {
            const dist = Math.sqrt(d2);
            const f = (1 - dist / 120) * 58 * dt;
            m.x += (dx / dist) * f + pointerVx * 0.18 * (1 - dist / 120);
            m.y += (dy / dist) * f * 0.5;
          }
        }

        // Wrap around viewport
        if (k === 4 || k === 9) {
          if (m.y < -30) { m.y = ah + 24; m.x = Math.random() * aw; }
        } else if (k === 7) {
          if (m.y < -20) m.y = ah + 16;
          if (m.y > ah + 20) m.y = -16;
        } else {
          if (m.y > ah + 20) { m.y = -14; m.x = Math.random() * aw; }
          if (m.y < -24) { m.y = ah + 14; m.x = Math.random() * aw; }
        }
        if (m.x > aw + 30) m.x = -24;
        if (m.x < -30) m.x = aw + 24;

        // Slightly softer in the middle content column so text stays effortless to read
        const edgeDist = Math.abs(m.x / Math.max(1, aw) - 0.5) * 2;
        const zoneFade = 0.58 + 0.42 * Math.min(1, edgeDist * 1.15);
        const baseAlpha = (0.24 + m.depth * 0.46) * zoneFade;

        if (k === 0) {
          if (m.crystal && m.r > 2.2) {
            drawCrystal(actx, m.x, m.y, m.r * 1.45, m.angle, baseAlpha * 0.78);
          } else {
            actx.fillStyle = `rgba(226, 242, 255, ${baseAlpha})`;
            actx.beginPath();
            actx.arc(m.x, m.y, m.r, 0, Math.PI * 2);
            actx.fill();
          }
        } else if (k === 1) {
          actx.strokeStyle = `rgba(186, 230, 253, ${baseAlpha * 0.62})`;
          actx.lineWidth = 0.9;
          actx.beginPath();
          actx.moveTo(m.x, m.y);
          actx.lineTo(m.x - windX * 0.08, m.y - (11 + m.depth * 10));
          actx.stroke();
        } else if (k === 2 || k === 3) {
          actx.save();
          actx.translate(m.x, m.y);
          actx.rotate(m.angle);
          actx.scale(1, 0.55 + 0.35 * Math.sin(bgTime * 2.5 + m.phase));
          actx.fillStyle = k === 2
            ? (m.hue < 0.33 ? '#ea580c' : (m.hue < 0.66 ? '#d97706' : '#dc2626'))
            : (m.hue < 0.5 ? '#f9a8d4' : '#fbcfe8');
          actx.globalAlpha = baseAlpha * 0.85;
          actx.beginPath();
          actx.ellipse(0, 0, m.r * 2.2, m.r * 1.15, 0, 0, Math.PI * 2);
          actx.fill();
          actx.restore();
        } else if (k === 4) {
          const fl = 0.5 + 0.5 * Math.sin(bgTime * 8 + m.phase);
          actx.fillStyle = m.hue < 0.4
            ? `rgba(253, 224, 71, ${baseAlpha * fl})`
            : `rgba(249, 115, 22, ${baseAlpha * fl})`;
          actx.beginPath();
          actx.arc(m.x, m.y, m.r * 0.85, 0, Math.PI * 2);
          actx.fill();
        } else if (k === 7) {
          const p = 0.25 + 0.75 * Math.pow(0.5 + 0.5 * Math.sin(bgTime * 1.9 + m.phase), 2);
          actx.fillStyle = `rgba(190, 242, 100, ${baseAlpha * p * 0.22})`;
          actx.beginPath();
          actx.arc(m.x, m.y, m.r * 3.4, 0, Math.PI * 2);
          actx.fill();
          actx.fillStyle = `rgba(236, 252, 203, ${baseAlpha * p})`;
          actx.beginPath();
          actx.arc(m.x, m.y, m.r * 0.85, 0, Math.PI * 2);
          actx.fill();
        } else if (k === 8) {
          actx.strokeStyle = `rgba(241, 245, 249, ${baseAlpha * 0.65})`;
          actx.lineWidth = 0.8;
          actx.beginPath();
          actx.moveTo(m.x, m.y);
          actx.lineTo(m.x + Math.sin(m.angle) * 5, m.y + 6);
          actx.stroke();
          actx.fillStyle = `rgba(255, 255, 255, ${baseAlpha * 0.82})`;
          actx.beginPath();
          actx.arc(m.x, m.y, 1.7, 0, Math.PI * 2);
          actx.fill();
        } else if (k === 9) {
          const br = 12 + m.r * 7;
          const col = m.hue < 0.5 ? '253, 186, 116' : '254, 240, 138';
          actx.fillStyle = `rgba(${col}, ${baseAlpha * 0.14})`;
          actx.beginPath();
          actx.arc(m.x, m.y, br, 0, Math.PI * 2);
          actx.fill();
        } else {
          const tw = 0.35 + 0.65 * Math.abs(Math.sin(bgTime * 2.2 + m.phase));
          actx.fillStyle = `rgba(224, 242, 254, ${baseAlpha * tw * 0.78})`;
          actx.fillRect(m.x, m.y, 1.7, 1.7);
        }
      }

      // Shooting meteors across page background in Starfall mode
      if (k === 5) {
        if (Math.random() < dt * 0.9 && bgMeteors.length < 3) {
          bgMeteors.push({
            x: Math.random() * aw * 0.85 + aw * 0.08,
            y: Math.random() * ah * 0.32,
            vx: 380 + Math.random() * 180,
            vy: 190 + Math.random() * 90,
            life: 0.7,
            maxLife: 0.7
          });
        }
        for (let i = bgMeteors.length - 1; i >= 0; i--) {
          const mt = bgMeteors[i];
          mt.x += mt.vx * dt;
          mt.y += mt.vy * dt;
          mt.life -= dt;
          if (mt.life <= 0) { bgMeteors.splice(i, 1); continue; }
          const a = (mt.life / mt.maxLife) * 0.75;
          const g = actx.createLinearGradient(mt.x, mt.y, mt.x - mt.vx * 0.14, mt.y - mt.vy * 0.14);
          g.addColorStop(0, `rgba(240, 249, 255, ${a})`);
          g.addColorStop(1, 'rgba(125, 211, 252, 0)');
          actx.strokeStyle = g;
          actx.lineWidth = 1.6;
          actx.beginPath();
          actx.moveTo(mt.x, mt.y);
          actx.lineTo(mt.x - mt.vx * 0.14, mt.y - mt.vy * 0.14);
          actx.stroke();
        }
      } else {
        bgMeteors.length = 0;
      }

      actx.restore();
    }
    requestAnimationFrame(tickAtmo);
  };
  requestAnimationFrame(tickAtmo);
}

bindUi();
applyLanguage(currentLang);
updatePomoDisplay();
sim.start();
requestAnimationFrame(tickHeroAndVu);
window.setInterval(updateLiveReadout, 1200);
hydrateGitHubRelease();
initPagePolish();
