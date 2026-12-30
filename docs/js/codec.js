// Byte-for-byte compatible JavaScript port of src/scene_codec.cpp (RIME1: v1 CRC16-CCITT)
// Codes generated on the website can be pasted directly into Rime.exe on Windows.

export const WEATHER_KINDS = [
  { id: 0, key: 'snow', en: 'Snow', tr: 'Kar' },
  { id: 1, key: 'rain', en: 'Rain', tr: 'Yağmur' },
  { id: 2, key: 'leaves', en: 'Autumn Leaves', tr: 'Sonbahar' },
  { id: 3, key: 'sakura', en: 'Sakura', tr: 'Sakura' },
  { id: 4, key: 'embers', en: 'Night Embers', tr: 'Gece Korları' },
  { id: 5, key: 'starfall', en: 'Starfall', tr: 'Yıldız Yağmuru' },
  { id: 6, key: 'aurora', en: 'Aurora', tr: 'Kuzey Işıkları' },
  { id: 7, key: 'fireflies', en: 'Fireflies', tr: 'Ateşböcekleri' },
  { id: 8, key: 'dandelion', en: 'Dandelion', tr: 'Karahindiba' },
  { id: 9, key: 'bokeh', en: 'Lo-Fi Bokeh', tr: 'Lo-Fi Bokeh' }
];

export const PRESETS = [
  { id: 'gentle_snow',  kind: 0, dot: '#bae6fd', en: 'Gentle Snow', tr: 'Hafif Kar',    patch: { kind: 0, particleCount: 420,  fallSpeed: 0.72, windDirection: 0.08, gustiness: 0.22, particleSize: 0.95, particleOpacity: 0.88, stormLightning: false, rimeFrost: true,  icicles: true,  windowDroplets: false } },
  { id: 'heavy_snow',   kind: 0, dot: '#e0f2fe', en: 'Heavy Snow',  tr: 'Yoğun Kar',    patch: { kind: 0, particleCount: 850,  fallSpeed: 0.96, windDirection: 0.16, gustiness: 0.30, particleSize: 1.04, particleOpacity: 0.92, stormLightning: false, rimeFrost: true,  icicles: true,  windowDroplets: false } },
  { id: 'blizzard',     kind: 0, dot: '#7dd3fc', en: 'Blizzard',    tr: 'Tipi',         patch: { kind: 0, particleCount: 1380, fallSpeed: 1.52, windDirection: 0.68, gustiness: 0.84, particleSize: 1.08, particleOpacity: 0.95, stormLightning: true,  rimeFrost: true,  icicles: true,  windowDroplets: false } },
  { id: 'light_rain',   kind: 1, dot: '#60a5fa', en: 'Light Rain',  tr: 'Hafif Yağmur', patch: { kind: 1, particleCount: 620,  fallSpeed: 1.24, windDirection: 0.22, gustiness: 0.28, particleSize: 1.00, particleOpacity: 0.78, stormLightning: false, rimeFrost: true,  icicles: false, windowDroplets: true  } },
  { id: 'heavy_storm',  kind: 1, dot: '#38bdf8', en: 'Heavy Storm', tr: 'Fırtına',      patch: { kind: 1, particleCount: 1280, fallSpeed: 1.88, windDirection: 0.62, gustiness: 0.86, particleSize: 1.05, particleOpacity: 0.88, stormLightning: true,  rimeFrost: true,  icicles: false, windowDroplets: true  } },
  { id: 'autumn',       kind: 2, dot: '#fb923c', en: 'Autumn',      tr: 'Sonbahar',     patch: { kind: 2, particleCount: 185,  fallSpeed: 0.85, windDirection: 0.34, gustiness: 0.56, particleSize: 1.05, particleOpacity: 0.92, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: false } },
  { id: 'sakura',       kind: 3, dot: '#f472b6', en: 'Sakura',      tr: 'Sakura',       patch: { kind: 3, particleCount: 240,  fallSpeed: 0.72, windDirection: 0.28, gustiness: 0.44, particleSize: 1.00, particleOpacity: 0.90, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: false } },
  { id: 'embers',       kind: 4, dot: '#f97316', en: 'Embers',      tr: 'Közler',       patch: { kind: 4, particleCount: 240,  fallSpeed: 0.85, windDirection: 0.14, gustiness: 0.48, particleSize: 1.00, particleOpacity: 0.92, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: false } },
  { id: 'starfall',     kind: 5, dot: '#a5b4fc', en: 'Starfall',    tr: 'Yıldızlar',    patch: { kind: 5, particleCount: 260,  fallSpeed: 0.95, windDirection: 0.22, gustiness: 0.35, particleSize: 1.00, particleOpacity: 0.92, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: false } },
  { id: 'aurora',       kind: 6, dot: '#34d399', en: 'Aurora',      tr: 'Aurora',       patch: { kind: 6, particleCount: 160,  fallSpeed: 0.78, windDirection: 0.25, gustiness: 0.50, particleSize: 1.00, particleOpacity: 0.88, stormLightning: false, rimeFrost: true,  icicles: false, windowDroplets: false } },
  { id: 'fireflies',    kind: 7, dot: '#bef264', en: 'Fireflies',   tr: 'Ateş Böceği',  patch: { kind: 7, particleCount: 135,  fallSpeed: 0.65, windDirection: 0.08, gustiness: 0.28, particleSize: 1.05, particleOpacity: 0.90, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: false } },
  { id: 'dandelion',    kind: 8, dot: '#f1f5f9', en: 'Dandelion',   tr: 'Karahindiba',  patch: { kind: 8, particleCount: 130,  fallSpeed: 0.58, windDirection: 0.26, gustiness: 0.44, particleSize: 1.08, particleOpacity: 0.88, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: false } },
  { id: 'bokeh',        kind: 9, dot: '#fdba74', en: 'Lo-Fi Bokeh', tr: 'Lo-Fi Bokeh',  patch: { kind: 9, particleCount: 85,   fallSpeed: 0.52, windDirection: 0.06, gustiness: 0.18, particleSize: 1.15, particleOpacity: 0.70, stormLightning: false, rimeFrost: false, icicles: false, windowDroplets: true  } }
];

export const DIORAMA_SCENES = [
  { id: 0, key: 'off',        dot: '#64748b', en: 'Off',           tr: 'Kapalı',          descEn: 'Disabled · 0% GPU',      descTr: 'Kapalı · %0 GPU' },
  { id: 2, key: 'campfire',   dot: '#fb923c', en: 'Campfire',      tr: 'Kamp Ateşi',      descEn: 'Tent, embers & mug',     descTr: 'Çadır, ateş & kupa' },
  { id: 3, key: 'cabin',      dot: '#93c5fd', en: 'Winter Cabin',  tr: 'Kış Kulübesi',    descEn: 'Cabin smoke & pines',    descTr: 'Baca dumanı & çamlar' },
  { id: 4, key: 'lamp',       dot: '#facc15', en: 'Rainy Lamp',    tr: 'Yağmurlu Lamba',  descEn: 'Warm lamppost & bench',  descTr: 'Sokak lambası & bank' },
  { id: 5, key: 'shrine',     dot: '#f472b6', en: 'Sakura Shrine', tr: 'Sakura Tapınağı', descEn: 'Torii gate & petals',    descTr: 'Torii kapısı & yaprak' },
  { id: 6, key: 'stargazer',  dot: '#a5b4fc', en: 'Stargazer',     tr: 'Yıldız Çadırı',   descEn: 'Hilltop & telescope',    descTr: 'Tepe & teleskop' },
  { id: 7, key: 'ramen',      dot: '#f87171', en: 'Ramen Stall',   tr: 'Ramen Tezgahı',   descEn: 'Midnight cart & steam',  descTr: 'Gece tezgahı & buhar' },
  { id: 8, key: 'coffee',     dot: '#fdba74', en: 'Coffee Window', tr: 'Kahve Penceresi', descEn: 'Lo-fi mug & pendant',    descTr: 'Lo-fi kahve & lamba' },
  { id: 9, key: 'lighthouse', dot: '#38bdf8', en: 'Lighthouse',    tr: 'Deniz Feneri',    descEn: 'Sweeping beam & sea',    descTr: 'Dönen ışık & dalga' }
];

export const THEME_PALETTES = [
  { id: 0, key: 'default',   accent: '#7dd3fc', shortEn: 'Auto', shortTr: 'Oto' },
  { id: 1, key: 'win',       accent: '#60a5fa', shortEn: 'Win',  shortTr: 'Win' },
  { id: 6, key: 'wall',      accent: '#34d399', shortEn: 'Wall', shortTr: 'Duvar' },
  { id: 2, key: 'glacier',   accent: '#67e8f9', shortEn: 'Ice',  shortTr: 'Buz' },
  { id: 3, key: 'cyber',     accent: '#e879f9', shortEn: 'Neon', shortTr: 'Neon' },
  { id: 4, key: 'bloodmoon', accent: '#f472b6', shortEn: 'Rose', shortTr: 'Gül' },
  { id: 5, key: 'gold',      accent: '#fdba74', shortEn: 'Gold', shortTr: 'Altın' }
];

export const MOOD_SCENES = [
  {
    id: 'alpine',
    en: 'Alpine Study',
    tr: 'Alp Çalışma',
    dot: '#67e8f9',
    state: {
      kind: 0, themePalette: 2, dioramaScene: 3, dioramaPos: 0, dioramaScale: 3,
      ambientSoundMode: 5, particleCount: 820, fallSpeed: 0.92, windDirection: 0.14,
      gustiness: 0.26, particleSize: 1.0, particleOpacity: 0.92, accumSpeed: 1.15,
      maxPileScale: 1.0, bottomEdgeSnow: true, rimeFrost: true, icicles: true,
      windowDroplets: false, dayNightTint: false, stormLightning: false,
      cursorWind: true, clickRipple: true, ambientSound: false, interactiveSfx: true,
      audioReactive: false, desktopWidget: true, ambientSoundVolume: 0.52,
      ambientMixRain: 0.0, ambientMixFire: 0.72, ambientMixWind: 0.36,
      ambientMixCrickets: 0.0, ambientMixOcean: 0.0, ambientMixFocus: 0.28,
      dioramaOffsetX: 0.0, audioVizPos: 3, audioVizStyle: 0, widgetPos: 0,
      audioProfile: 0, audioSensitivity: 1.1
    }
  },
  {
    id: 'tokyo',
    en: 'Tokyo 2AM',
    tr: 'Tokyo 02:00',
    dot: '#e879f9',
    state: {
      kind: 1, themePalette: 3, dioramaScene: 7, dioramaPos: 0, dioramaScale: 3,
      ambientSoundMode: 5, particleCount: 620, fallSpeed: 1.24, windDirection: 0.22,
      gustiness: 0.28, particleSize: 1.0, particleOpacity: 0.78, accumSpeed: 1.0,
      maxPileScale: 1.0, bottomEdgeSnow: false, rimeFrost: true, icicles: false,
      windowDroplets: true, dayNightTint: false, stormLightning: false,
      cursorWind: true, clickRipple: true, ambientSound: false, interactiveSfx: true,
      audioReactive: false, desktopWidget: true, ambientSoundVolume: 0.55,
      ambientMixRain: 0.78, ambientMixFire: 0.14, ambientMixWind: 0.24,
      ambientMixCrickets: 0.08, ambientMixOcean: 0.0, ambientMixFocus: 0.0,
      dioramaOffsetX: 0.0, audioVizPos: 3, audioVizStyle: 0, widgetPos: 0,
      audioProfile: 0, audioSensitivity: 1.1
    }
  },
  {
    id: 'kyoto',
    en: 'Kyoto Spring',
    tr: 'Kyoto Baharı',
    dot: '#f472b6',
    state: {
      kind: 3, themePalette: 4, dioramaScene: 5, dioramaPos: 0, dioramaScale: 3,
      ambientSoundMode: 5, particleCount: 190, fallSpeed: 0.68, windDirection: 0.28,
      gustiness: 0.42, particleSize: 1.0, particleOpacity: 0.90, accumSpeed: 1.0,
      maxPileScale: 1.0, bottomEdgeSnow: false, rimeFrost: false, icicles: false,
      windowDroplets: false, dayNightTint: true, stormLightning: false,
      cursorWind: true, clickRipple: true, ambientSound: false, interactiveSfx: true,
      audioReactive: false, desktopWidget: true, ambientSoundVolume: 0.48,
      ambientMixRain: 0.0, ambientMixFire: 0.08, ambientMixWind: 0.44,
      ambientMixCrickets: 0.38, ambientMixOcean: 0.0, ambientMixFocus: 0.0,
      dioramaOffsetX: 0.0, audioVizPos: 3, audioVizStyle: 0, widgetPos: 0,
      audioProfile: 0, audioSensitivity: 1.1
    }
  },
  {
    id: 'nordic',
    en: 'Nordic Aurora',
    tr: 'Kuzey Işığı',
    dot: '#34d399',
    state: {
      kind: 6, themePalette: 6, dioramaScene: 6, dioramaPos: 0, dioramaScale: 3,
      ambientSoundMode: 5, particleCount: 160, fallSpeed: 0.60, windDirection: 0.10,
      gustiness: 0.22, particleSize: 1.0, particleOpacity: 0.88, accumSpeed: 1.0,
      maxPileScale: 1.0, bottomEdgeSnow: false, rimeFrost: true, icicles: false,
      windowDroplets: false, dayNightTint: false, stormLightning: false,
      cursorWind: true, clickRipple: true, ambientSound: false, interactiveSfx: true,
      audioReactive: false, desktopWidget: true, ambientSoundVolume: 0.48,
      ambientMixRain: 0.0, ambientMixFire: 0.20, ambientMixWind: 0.56,
      ambientMixCrickets: 0.28, ambientMixOcean: 0.0, ambientMixFocus: 0.0,
      dioramaOffsetX: 0.0, audioVizPos: 3, audioVizStyle: 0, widgetPos: 0,
      audioProfile: 0, audioSensitivity: 1.1
    }
  },
  {
    id: 'cafe',
    en: 'Midnight Café',
    tr: 'Gece Kahvesi',
    dot: '#fdba74',
    state: {
      kind: 9, themePalette: 5, dioramaScene: 8, dioramaPos: 0, dioramaScale: 3,
      ambientSoundMode: 5, particleCount: 90, fallSpeed: 0.54, windDirection: 0.06,
      gustiness: 0.18, particleSize: 1.15, particleOpacity: 0.72, accumSpeed: 1.0,
      maxPileScale: 1.0, bottomEdgeSnow: false, rimeFrost: false, icicles: false,
      windowDroplets: true, dayNightTint: false, stormLightning: false,
      cursorWind: true, clickRipple: true, ambientSound: false, interactiveSfx: true,
      audioReactive: false, desktopWidget: true, ambientSoundVolume: 0.50,
      ambientMixRain: 0.52, ambientMixFire: 0.54, ambientMixWind: 0.10,
      ambientMixCrickets: 0.0, ambientMixOcean: 0.0, ambientMixFocus: 0.22,
      dioramaOffsetX: 0.0, audioVizPos: 3, audioVizStyle: 0, widgetPos: 0,
      audioProfile: 0, audioSensitivity: 1.1
    }
  },
  {
    id: 'storm',
    en: 'Coastal Storm',
    tr: 'Kıyı Fırtınası',
    dot: '#38bdf8',
    state: {
      kind: 1, themePalette: 2, dioramaScene: 9, dioramaPos: 0, dioramaScale: 3,
      ambientSoundMode: 5, particleCount: 1280, fallSpeed: 1.88, windDirection: 0.62,
      gustiness: 0.86, particleSize: 1.0, particleOpacity: 0.88, accumSpeed: 1.0,
      maxPileScale: 1.0, bottomEdgeSnow: false, rimeFrost: true, icicles: false,
      windowDroplets: true, dayNightTint: false, stormLightning: true,
      cursorWind: true, clickRipple: true, ambientSound: false, interactiveSfx: true,
      audioReactive: false, desktopWidget: true, ambientSoundVolume: 0.60,
      ambientMixRain: 0.92, ambientMixFire: 0.0, ambientMixWind: 0.78,
      ambientMixCrickets: 0.0, ambientMixOcean: 0.68, ambientMixFocus: 0.0,
      dioramaOffsetX: 0.0, audioVizPos: 3, audioVizStyle: 0, widgetPos: 0,
      audioProfile: 0, audioSensitivity: 1.1
    }
  }
];

const B64_URL = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';
const PAYLOAD_VERSION = 1;
const PAYLOAD_BYTES = 28;

function clamp(v, lo, hi) {
  return Math.max(lo, Math.min(hi, v));
}

function quantizeU8(v, lo, hi) {
  const t = clamp((v - lo) / (hi - lo), 0, 1);
  return Math.round(t * 255) & 0xff;
}

function dequantizeU8(q, lo, hi) {
  return lo + (q / 255) * (hi - lo);
}

function computeCrc16Ccitt(bytes, len) {
  let crc = 0xffff;
  for (let i = 0; i < len; i++) {
    crc ^= (bytes[i] << 8) & 0xffff;
    for (let b = 0; b < 8; b++) {
      if (crc & 0x8000) {
        crc = ((crc << 1) ^ 0x1021) & 0xffff;
      } else {
        crc = (crc << 1) & 0xffff;
      }
    }
  }
  return crc;
}

function decodeB64UrlChar(code) {
  if (code >= 65 && code <= 90) return code - 65;
  if (code >= 97 && code <= 122) return code - 97 + 26;
  if (code >= 48 && code <= 57) return code - 48 + 52;
  if (code === 45 || code === 43) return 62;
  if (code === 95 || code === 47) return 63;
  return -1;
}

export function encodeSceneCode(s) {
  const buf = new Uint8Array(PAYLOAD_BYTES);
  buf[0] = PAYLOAD_VERSION;
  buf[1] = clamp(s.kind ?? 0, 0, 9);
  buf[2] = clamp(s.themePalette ?? 2, 0, 6);
  buf[3] = clamp(s.dioramaScene ?? 3, 0, 9);
  buf[4] = ((s.dioramaPos ?? 0) & 0x03) |
           ((clamp(s.dioramaScale ?? 3, 2, 4) & 0x07) << 2) |
           (((s.ambientSoundMode ?? 5) & 0x07) << 5);

  const pCount = Math.round(clamp(s.particleCount ?? 820, 50, 1500));
  buf[5] = pCount & 0xff;
  buf[6] = (pCount >> 8) & 0xff;

  buf[7] = quantizeU8(s.fallSpeed ?? 0.92, 0.30, 2.50);
  buf[8] = quantizeU8(s.windDirection ?? 0.14, -1.00, 1.00);
  buf[9] = quantizeU8(s.gustiness ?? 0.26, 0.00, 1.00);
  buf[10] = quantizeU8(s.particleSize ?? 1.0, 0.50, 1.80);
  buf[11] = quantizeU8(s.particleOpacity ?? 0.90, 0.25, 1.00);
  buf[12] = quantizeU8(s.accumSpeed ?? 1.0, 0.20, 2.50);
  buf[13] = quantizeU8(s.maxPileScale ?? 1.0, 0.40, 1.80);

  let flags = 0;
  if (s.bottomEdgeSnow) flags |= (1 << 0);
  if (s.rimeFrost)      flags |= (1 << 1);
  if (s.icicles)        flags |= (1 << 2);
  if (s.windowDroplets) flags |= (1 << 3);
  if (s.dayNightTint)   flags |= (1 << 4);
  if (s.stormLightning) flags |= (1 << 5);
  if (s.cursorWind)     flags |= (1 << 6);
  if (s.clickRipple)    flags |= (1 << 7);
  if (s.ambientSound)   flags |= (1 << 8);
  if (s.interactiveSfx) flags |= (1 << 9);
  if (s.audioReactive)  flags |= (1 << 10);
  if (s.desktopWidget)  flags |= (1 << 11);
  buf[14] = flags & 0xff;
  buf[15] = (flags >> 8) & 0xff;

  buf[16] = quantizeU8(s.ambientSoundVolume ?? 0.52, 0.05, 1.00);
  buf[17] = quantizeU8(s.ambientMixRain ?? 0, 0, 1);
  buf[18] = quantizeU8(s.ambientMixFire ?? 0, 0, 1);
  buf[19] = quantizeU8(s.ambientMixWind ?? 0, 0, 1);
  buf[20] = quantizeU8(s.ambientMixCrickets ?? 0, 0, 1);
  buf[21] = quantizeU8(s.dioramaOffsetX ?? 0, -1, 1);
  buf[22] = ((s.audioVizPos ?? 3) & 0x07) |
            (((s.audioVizStyle ?? 0) & 0x03) << 3) |
            (((s.widgetPos ?? 0) & 0x03) << 5);
  buf[23] = clamp(s.audioProfile ?? 0, 0, 2);
  buf[24] = quantizeU8(s.audioSensitivity ?? 1.1, 0.25, 2.50);

  const qOcean = Math.round(clamp(s.ambientMixOcean ?? 0, 0, 1) * 15) & 0x0f;
  const qFocus = Math.round(clamp(s.ambientMixFocus ?? 0, 0, 1) * 15) & 0x0f;
  buf[25] = (qOcean << 4) | qFocus;

  const crc = computeCrc16Ccitt(buf, PAYLOAD_BYTES - 2);
  buf[26] = crc & 0xff;
  buf[27] = (crc >> 8) & 0xff;

  let out = 'RIME1:';
  for (let i = 0; i < PAYLOAD_BYTES; i += 3) {
    const b0 = buf[i];
    const has1 = i + 1 < PAYLOAD_BYTES;
    const has2 = i + 2 < PAYLOAD_BYTES;
    const b1 = has1 ? buf[i + 1] : 0;
    const b2 = has2 ? buf[i + 2] : 0;
    const triple = (b0 << 16) | (b1 << 8) | b2;
    out += B64_URL[(triple >> 18) & 0x3f];
    out += B64_URL[(triple >> 12) & 0x3f];
    if (has1) out += B64_URL[(triple >> 6) & 0x3f];
    if (has2) out += B64_URL[triple & 0x3f];
  }
  return out;
}

export function decodeSceneCode(rawText) {
  if (typeof rawText !== 'string') return null;
  const trimmed = rawText.replace(/^[\s`"'<>]+|[\s`"'<>]+$/g, '');
  if (!/^rime1:/i.test(trimmed)) return null;
  const body = trimmed.slice(6);

  const buf = new Uint8Array(PAYLOAD_BYTES);
  let outLen = 0;
  let accum = 0;
  let bits = 0;
  let seenPad = false;

  for (let i = 0; i < body.length; i++) {
    const ch = body[i];
    if (ch === ' ' || ch === '\t' || ch === '\r' || ch === '\n' || ch === '`' || ch === '"' || ch === "'") {
      continue;
    }
    if (ch === '=') {
      seenPad = true;
      continue;
    }
    if (seenPad) return null;
    const val = decodeB64UrlChar(ch.charCodeAt(0));
    if (val < 0) return null;
    accum = (accum << 6) | val;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (outLen >= PAYLOAD_BYTES) return null;
      buf[outLen++] = (accum >> bits) & 0xff;
    }
  }

  if (outLen !== PAYLOAD_BYTES) return null;
  if (bits !== 4 || (accum & 0x0f) !== 0) return null;
  if (buf[0] !== PAYLOAD_VERSION) return null;

  const expectedCrc = computeCrc16Ccitt(buf, PAYLOAD_BYTES - 2);
  const actualCrc = buf[26] | (buf[27] << 8);
  if (expectedCrc !== actualCrc) return null;

  const flags = buf[14] | (buf[15] << 8);
  return {
    kind: clamp(buf[1], 0, 9),
    themePalette: clamp(buf[2], 0, 6),
    dioramaScene: clamp(buf[3], 0, 9),
    dioramaPos: buf[4] & 0x03,
    dioramaScale: clamp((buf[4] >> 2) & 0x07, 2, 4),
    ambientSoundMode: (buf[4] >> 5) & 0x07,
    particleCount: clamp(buf[5] | (buf[6] << 8), 50, 1500),
    fallSpeed: dequantizeU8(buf[7], 0.30, 2.50),
    windDirection: dequantizeU8(buf[8], -1.00, 1.00),
    gustiness: dequantizeU8(buf[9], 0.00, 1.00),
    particleSize: dequantizeU8(buf[10], 0.50, 1.80),
    particleOpacity: dequantizeU8(buf[11], 0.25, 1.00),
    accumSpeed: dequantizeU8(buf[12], 0.20, 2.50),
    maxPileScale: dequantizeU8(buf[13], 0.40, 1.80),
    bottomEdgeSnow: (flags & (1 << 0)) !== 0,
    rimeFrost: (flags & (1 << 1)) !== 0,
    icicles: (flags & (1 << 2)) !== 0,
    windowDroplets: (flags & (1 << 3)) !== 0,
    dayNightTint: (flags & (1 << 4)) !== 0,
    stormLightning: (flags & (1 << 5)) !== 0,
    cursorWind: (flags & (1 << 6)) !== 0,
    clickRipple: (flags & (1 << 7)) !== 0,
    ambientSound: (flags & (1 << 8)) !== 0,
    interactiveSfx: (flags & (1 << 9)) !== 0,
    audioReactive: (flags & (1 << 10)) !== 0,
    desktopWidget: (flags & (1 << 11)) !== 0,
    ambientSoundVolume: dequantizeU8(buf[16], 0.05, 1.00),
    ambientMixRain: dequantizeU8(buf[17], 0, 1),
    ambientMixFire: dequantizeU8(buf[18], 0, 1),
    ambientMixWind: dequantizeU8(buf[19], 0, 1),
    ambientMixCrickets: dequantizeU8(buf[20], 0, 1),
    dioramaOffsetX: dequantizeU8(buf[21], -1, 1),
    audioVizPos: buf[22] & 0x07,
    audioVizStyle: (buf[22] >> 3) & 0x03,
    widgetPos: (buf[22] >> 5) & 0x03,
    audioProfile: clamp(buf[23], 0, 2),
    audioSensitivity: dequantizeU8(buf[24], 0.25, 2.50),
    ambientMixOcean: ((buf[25] >> 4) & 0x0f) / 15,
    ambientMixFocus: (buf[25] & 0x0f) / 15
  };
}
