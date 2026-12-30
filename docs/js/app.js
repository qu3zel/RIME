import {
  WEATHER_KINDS,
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
let state = { ...MOOD_SCENES[0].state };

const dsp = new WebAmbientDsp();
const t = (key) => (STRINGS[currentLang] && STRINGS[currentLang][key]) || STRINGS.en[key] || key;

const sim = new RimeDesktopSim($('rimeCanvas'), dsp, { t });

// Pomodoro timer interval
let pomoTimer = null;

function applyAccentColor(paletteId) {
  const pal = THEME_PALETTES.find((p) => p.id === paletteId) || THEME_PALETTES[0];
  document.documentElement.style.setProperty('--accent', pal.accent);
}

function updateLiveReadout() {
  const kindObj = WEATHER_KINDS.find((w) => w.id === state.kind) || WEATHER_KINDS[0];
  const moodObj = MOOD_SCENES.find((m) => m.id === activeMoodId);
  const kindLabel = currentLang === 'tr' ? kindObj.tr : kindObj.en;
  const moodLabel = moodObj ? (currentLang === 'tr' ? moodObj.tr : moodObj.en) : (currentLang === 'tr' ? 'Özel' : 'Custom');
  const fps = Math.max(30, Math.min(240, Math.round(sim.fpsSmoothed)));
  $('monitorReadout').textContent = `${moodLabel} · ${kindLabel} · ${fps} Hz`;
  $('flyoutActiveMode').textContent = kindLabel;
  $('btnStrikeLightning').hidden = !state.stormLightning;
}

function syncControlsFromState() {
  // Mood buttons
  document.querySelectorAll('.mood-btn').forEach((btn) => {
    btn.classList.toggle('is-active', btn.dataset.mood === activeMoodId);
  });

  // Weather kinds
  document.querySelectorAll('#weatherKindGrid .chip-btn').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.kind) === state.kind);
  });

  // Dioramas
  document.querySelectorAll('#dioramaGrid .chip-btn').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.diorama) === state.dioramaScene);
  });

  // Palettes
  document.querySelectorAll('#paletteGrid .mood-btn').forEach((btn) => {
    btn.classList.toggle('is-active', Number(btn.dataset.palette) === state.themePalette);
  });

  // Sliders
  $('rngDensity').value = state.particleCount;
  $('valDensity').textContent = String(Math.round(state.particleCount));

  $('rngWind').value = state.windDirection.toFixed(2);
  $('valWind').textContent = `${state.windDirection >= 0 ? '+' : ''}${state.windDirection.toFixed(2)}`;

  $('rngSpeed').value = state.fallSpeed.toFixed(2);
  $('valSpeed').textContent = `${state.fallSpeed.toFixed(2)}x`;

  // Toggles
  $('chkFrost').checked = !!state.rimeFrost;
  $('chkIcicles').checked = !!state.icicles;
  $('chkDroplets').checked = !!state.windowDroplets;
  $('chkLightning').checked = !!state.stormLightning;
  $('chkWidget').checked = !!state.desktopWidget;

  // Audio sliders
  $('rngVol').value = state.ambientSoundVolume.toFixed(2);
  $('valVol').textContent = `${Math.round(state.ambientSoundVolume * 100)}%`;

  $('rngMixRain').value = state.ambientMixRain.toFixed(2);
  $('valMixRain').textContent = `${Math.round(state.ambientMixRain * 100)}%`;

  $('rngMixFire').value = state.ambientMixFire.toFixed(2);
  $('valMixFire').textContent = `${Math.round(state.ambientMixFire * 100)}%`;

  $('rngMixWind').value = state.ambientMixWind.toFixed(2);
  $('valMixWind').textContent = `${Math.round(state.ambientMixWind * 100)}%`;

  $('rngMixCrickets').value = state.ambientMixCrickets.toFixed(2);
  $('valMixCrickets').textContent = `${Math.round(state.ambientMixCrickets * 100)}%`;

  $('rngMixOcean').value = state.ambientMixOcean.toFixed(2);
  $('valMixOcean').textContent = `${Math.round(state.ambientMixOcean * 100)}%`;

  $('rngMixFocus').value = state.ambientMixFocus.toFixed(2);
  $('valMixFocus').textContent = `${Math.round(state.ambientMixFocus * 100)}%`;

  // Push to sim, DSP, accent & RIME1 code
  applyAccentColor(state.themePalette);
  sim.setState(state);
  dsp.applyState({
    volume: state.ambientSoundVolume,
    rain: state.ambientMixRain,
    fire: state.ambientMixFire,
    wind: state.ambientMixWind,
    crickets: state.ambientMixCrickets,
    ocean: state.ambientMixOcean,
    focus: state.ambientMixFocus
  });
  $('liveSceneCode').textContent = encodeSceneCode(state);
  updateLiveReadout();
}

function buildDynamicGrids() {
  // Mood scenes
  const moodGrid = $('moodScenesGrid');
  moodGrid.innerHTML = '';
  for (const m of MOOD_SCENES) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'mood-btn';
    btn.dataset.mood = m.id;
    btn.innerHTML = `<span class="mood-dot" style="background:${m.dot}"></span><span>${currentLang === 'tr' ? m.tr : m.en}</span>`;
    btn.addEventListener('click', () => {
      activeMoodId = m.id;
      const keepAudio = state.ambientSound;
      state = { ...m.state, ambientSound: keepAudio };
      syncControlsFromState();
    });
    moodGrid.appendChild(btn);
  }

  // Weather kinds
  const wxGrid = $('weatherKindGrid');
  wxGrid.innerHTML = '';
  for (const w of WEATHER_KINDS) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'chip-btn';
    btn.dataset.kind = String(w.id);
    btn.textContent = currentLang === 'tr' ? w.tr : w.en;
    btn.addEventListener('click', () => {
      activeMoodId = '';
      state.kind = w.id;
      if (w.id === 1 && !state.windowDroplets) state.windowDroplets = true;
      syncControlsFromState();
    });
    wxGrid.appendChild(btn);
  }

  // Dioramas
  const dioGrid = $('dioramaGrid');
  dioGrid.innerHTML = '';
  for (const d of DIORAMA_SCENES) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'chip-btn';
    btn.dataset.diorama = String(d.id);
    btn.textContent = currentLang === 'tr' ? d.tr : d.en;
    btn.addEventListener('click', () => {
      activeMoodId = '';
      state.dioramaScene = d.id;
      syncControlsFromState();
    });
    dioGrid.appendChild(btn);
  }

  // Palettes
  const palGrid = $('paletteGrid');
  palGrid.innerHTML = '';
  for (const p of THEME_PALETTES) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'mood-btn';
    btn.dataset.palette = String(p.id);
    btn.innerHTML = `<span class="mood-dot" style="background:${p.accent}"></span><span>${currentLang === 'tr' ? p.tr : p.en}</span>`;
    btn.addEventListener('click', () => {
      activeMoodId = '';
      state.themePalette = p.id;
      syncControlsFromState();
    });
    palGrid.appendChild(btn);
  }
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
  $('btnPomoStart').textContent = sim.pomodoro.running ? t('lblPauseTimer') : t('lblStartTimer');

  buildDynamicGrids();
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
  $('chkZenMode').checked = enabled;
  $('btnToggleZen').classList.toggle('is-active', enabled);
  $('lblZenBtn').textContent = enabled ? t('demoExitZen') : t('demoZenBtn');
}

function updatePomoDisplay() {
  const rem = sim.pomodoro.remainingSec;
  const mm = String(Math.floor(rem / 60)).padStart(2, '0');
  const ss = String(rem % 60).padStart(2, '0');
  $('pomoDisplay').textContent = `${mm}:${ss}`;
}

function setPomoPhase(phase) {
  sim.pomodoro.phase = phase;
  sim.pomodoro.totalSec = phase === 'break' ? 5 * 60 : 25 * 60;
  sim.pomodoro.remainingSec = sim.pomodoro.totalSec;
  document.querySelectorAll('.phase-btn').forEach((b) => {
    b.classList.toggle('is-active', b.dataset.phase === phase);
  });
  updatePomoDisplay();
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
        dsp.playChime();
        setPomoPhase(sim.pomodoro.phase === 'focus' ? 'break' : 'focus');
      }
    }, 1000);
  }
}

function bindUi() {
  // Language switcher
  document.querySelectorAll('.lang-btn').forEach((btn) => {
    btn.addEventListener('click', () => applyLanguage(btn.dataset.lang));
  });

  // Tabs
  document.querySelectorAll('.tab-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      const target = btn.dataset.tab;
      document.querySelectorAll('.tab-btn').forEach((b) => {
        const active = b.dataset.tab === target;
        b.classList.toggle('is-active', active);
        b.setAttribute('aria-selected', String(active));
      });
      document.querySelectorAll('.tab-panel').forEach((p) => {
        p.classList.toggle('is-active', p.dataset.panel === target);
      });
    });
  });

  // Weather sliders
  $('rngDensity').addEventListener('input', (e) => {
    activeMoodId = '';
    state.particleCount = Number(e.target.value);
    syncControlsFromState();
  });
  $('rngWind').addEventListener('input', (e) => {
    activeMoodId = '';
    state.windDirection = Number(e.target.value);
    syncControlsFromState();
  });
  $('rngSpeed').addEventListener('input', (e) => {
    activeMoodId = '';
    state.fallSpeed = Number(e.target.value);
    syncControlsFromState();
  });

  // Effect toggles
  $('chkFrost').addEventListener('change', (e) => { state.rimeFrost = e.target.checked; syncControlsFromState(); });
  $('chkIcicles').addEventListener('change', (e) => { state.icicles = e.target.checked; syncControlsFromState(); });
  $('chkDroplets').addEventListener('change', (e) => { state.windowDroplets = e.target.checked; syncControlsFromState(); });
  $('chkLightning').addEventListener('change', (e) => {
    state.stormLightning = e.target.checked;
    if (e.target.checked) sim.triggerLightning();
    syncControlsFromState();
  });
  $('chkWidget').addEventListener('change', (e) => { state.desktopWidget = e.target.checked; syncControlsFromState(); });

  // Audio controls
  $('btnToggleSound').addEventListener('click', () => toggleSound());
  $('chkSoundMaster').addEventListener('change', (e) => toggleSound(e.target.checked));

  const bindAudioSlider = (id, field) => {
    $(id).addEventListener('input', (e) => {
      state[field] = Number(e.target.value);
      syncControlsFromState();
    });
  };
  bindAudioSlider('rngVol', 'ambientSoundVolume');
  bindAudioSlider('rngMixRain', 'ambientMixRain');
  bindAudioSlider('rngMixFire', 'ambientMixFire');
  bindAudioSlider('rngMixWind', 'ambientMixWind');
  bindAudioSlider('rngMixCrickets', 'ambientMixCrickets');
  bindAudioSlider('rngMixOcean', 'ambientMixOcean');
  bindAudioSlider('rngMixFocus', 'ambientMixFocus');

  // Toolbar & Zen controls
  $('btnToggleZen').addEventListener('click', () => syncZenUi(!sim.zenMode));
  $('chkZenMode').addEventListener('change', (e) => syncZenUi(e.target.checked));
  $('btnMeltSnow').addEventListener('click', () => sim.meltSnow());
  $('btnStrikeLightning').addEventListener('click', () => sim.triggerLightning());

  // Pomodoro controls
  $('btnPomoStart').addEventListener('click', togglePomoRunning);
  $('btnPomoReset').addEventListener('click', () => {
    if (sim.pomodoro.running) togglePomoRunning();
    setPomoPhase(sim.pomodoro.phase);
  });
  document.querySelectorAll('.phase-btn').forEach((btn) => {
    btn.addEventListener('click', () => setPomoPhase(btn.dataset.phase));
  });

  // Keyboard shortcuts inside Zen mode
  window.addEventListener('keydown', (e) => {
    if (document.activeElement && document.activeElement.tagName === 'INPUT') return;
    if (e.key === 'Escape' && sim.zenMode) {
      syncZenUi(false);
    } else if (e.code === 'Space' && sim.zenMode) {
      e.preventDefault();
      togglePomoRunning();
    }
  });

  // RIME1 Share Code Copy & Import
  $('btnCopySceneCode').addEventListener('click', async () => {
    const code = $('liveSceneCode').textContent;
    try {
      await navigator.clipboard.writeText(code);
      $('btnCopySceneCode').textContent = t('shareCopied');
      window.setTimeout(() => { $('btnCopySceneCode').textContent = t('shareCopy'); }, 1600);
    } catch {
      // Fallback selection
    }
  });

  const handleLoadCode = () => {
    const raw = $('inpSceneCode').value;
    const decoded = decodeSceneCode(raw);
    const status = $('shareStatus');
    if (!decoded) {
      status.textContent = t('shareInvalid');
      status.className = 'share-status mono is-err';
      return;
    }
    activeMoodId = '';
    const keepAudio = dsp.running;
    state = { ...state, ...decoded, ambientSound: keepAudio };
    syncControlsFromState();
    status.textContent = t('shareLoaded');
    status.className = 'share-status mono is-ok';
  };
  $('btnLoadSceneCode').addEventListener('click', handleLoadCode);
  $('inpSceneCode').addEventListener('keydown', (e) => {
    if (e.key === 'Enter') handleLoadCode();
  });

  // Copy build command
  $('btnCopyBuild').addEventListener('click', async () => {
    try {
      await navigator.clipboard.writeText($('buildCmdPre').textContent);
      $('btnCopyBuild').textContent = t('footerCopied');
      window.setTimeout(() => { $('btnCopyBuild').textContent = t('footerCopyCmd'); }, 1600);
    } catch {
      // Ignore
    }
  });

  // Resize observer for crisp canvas HiDPI scaling
  const ro = new ResizeObserver(() => sim.resize());
  ro.observe($('rimeCanvas').parentElement);
}

// Fetch live latest release metadata from GitHub API (graceful fallback to v1.4.2)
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
          const mb = (exe.size / (1024 * 1024)).toFixed(2);
          $('statBinarySize').textContent = `${mb} MB`;
        }
      }
    }
  } catch {
    // Offline / rate-limited fallback stays on v1.4.2
  }
}

// Boot
bindUi();
applyLanguage(currentLang);
updatePomoDisplay();
sim.start();
window.setInterval(updateLiveReadout, 1200);
hydrateGitHubRelease();
