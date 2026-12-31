import { test } from 'node:test';
import assert from 'node:assert/strict';
import { build } from 'esbuild';
import { dayStats, grainAmount } from '../src/lib/fill.js';
import { DRAWN_MAX_AGE, alerts, grainFill as estimateFill, latestPoints, parseFeed } from '../src/lib/feed.js';
import { fillY, markerLayout, SILO } from '../src/lib/silo.js';
import { translate } from '../src/i18n/translate.js';

const HOUR = 3600 * 1000;
const T0 = Date.UTC(2026, 11, 28);
const HEIGHTS = [50, 150, 250, 350, 450, 550, 650, 750];
const METRE = [100, 200, 300, 400, 500, 600, 700, 800];

/** amp[i] = half of the daily swing of point i+1; hourly values. */
function feedOf(amp, { hours = 48, heights = HEIGHTS, drift = 0, quietAfter = Infinity } = {}) {
  const channel = { name: 'silo' };
  amp.forEach((_, i) => (channel['field' + (i + 1)] = heights ? `P${i + 1} (${heights[i]} cm)` : `P${i + 1}`));
  const feeds = [];
  for (let h = 0; h <= hours; h++) {
    const f = { created_at: new Date(T0 + h * HOUR).toISOString() };
    amp.forEach((a, i) => {
      if (a === null) return;
      // DS18B20 noise of one step, deterministic
      const noise = ((h * 7 + i * 3) % 3) * 0.0625;
      const wave = h > quietAfter ? 0 : a * Math.sin((2 * Math.PI * h) / 24);
      f['field' + (i + 1)] = 8 + wave + drift * h + noise;
    });
    feeds.push(f);
  }
  return parseFeed({ channel, feeds });
}

// First day of the real probe in the maize silo, 2026-12-29/30 (0.5 degC steps,
// changes only): [minutes, point 1..8].
const REAL_DAY = [
  [0, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.5, 6.0],
  [75, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.5, 6.0],
  [90, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [150, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [165, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 5.5],
  [165, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 5.5],
  [180, 4.5, 5.0, 5.5, 6.0, 5.5, 5.5, 6.0, 5.5],
  [180, 4.5, 5.0, 5.5, 6.0, 5.5, 5.5, 6.0, 5.5],
  [195, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 5.5],
  [210, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 5.5],
  [225, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [240, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [255, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [270, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [285, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [300, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [360, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [375, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [420, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [435, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 5.5],
  [450, 4.5, 5.0, 5.5, 6.0, 5.5, 6.0, 6.0, 6.0],
  [464, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [494, 4.5, 5.0, 5.5, 6.5, 5.5, 6.0, 6.0, 6.0],
  [509, 4.5, 5.0, 5.5, 6.5, 6.0, 6.0, 6.0, 6.0],
  [584, 4.5, 5.0, 5.5, 6.5, 6.0, 6.0, 6.0, 6.0],
  [599, 4.5, 5.0, 5.5, 6.0, 6.0, 6.0, 6.0, 6.0],
  [614, 4.5, 5.0, 5.5, 6.5, 6.0, 6.0, 6.0, 6.0],
  [809, 4.5, 5.0, 5.5, 6.5, 6.0, 6.0, 6.0, 6.0],
  [838, 4.5, 5.0, 5.5, 6.5, 6.0, 6.0, 6.0, 6.0],
  [853, 4.5, 5.0, 5.5, 6.5, 6.0, 6.0, 6.5, 6.0],
  [868, 4.5, 5.0, 5.5, 6.5, 6.0, 6.5, 6.5, 6.5],
  [913, 4.5, 5.0, 5.5, 6.5, 6.0, 6.5, 6.5, 6.5],
  [928, 4.5, 5.0, 5.5, 6.5, 6.0, 7.0, 7.0, 7.0],
  [943, 4.5, 5.0, 5.5, 6.5, 6.0, 7.0, 7.0, 7.0],
  [943, 4.5, 5.0, 5.5, 6.5, 6.0, 7.0, 7.0, 7.0],
  [958, 4.5, 5.0, 5.5, 6.5, 6.5, 7.5, 7.5, 7.5],
  [973, 4.5, 5.0, 5.5, 6.5, 6.5, 8.5, 8.5, 9.0],
  [988, 4.5, 5.0, 5.5, 6.5, 7.0, 9.0, 9.5, 10.0],
  [1003, 4.5, 5.0, 5.5, 6.5, 7.0, 9.0, 9.0, 9.5],
  [1018, 4.5, 5.0, 5.5, 6.5, 7.0, 8.5, 8.5, 8.5],
  [1033, 4.5, 5.0, 5.5, 6.5, 7.0, 8.5, 9.0, 9.0],
  [1048, 4.5, 5.0, 5.5, 6.5, 7.0, 9.0, 9.5, 9.5],
  [1063, 4.5, 5.0, 5.5, 6.5, 7.5, 10.5, 11.0, 11.5],
  [1063, 4.5, 5.0, 5.5, 6.5, 7.5, 10.5, 11.0, 11.5],
  [1078, 4.5, 5.0, 5.5, 6.5, 8.0, 11.5, 12.0, 12.0],
  [1093, 4.5, 5.0, 5.5, 6.5, 8.0, 11.0, 11.5, 12.0],
  [1108, 4.5, 5.0, 5.5, 6.5, 8.0, 10.0, 10.5, 10.5],
  [1122, 4.5, 5.0, 5.5, 6.5, 7.5, 9.0, 9.5, 9.5],
  [1137, 4.5, 5.0, 5.5, 6.5, 7.5, 9.0, 9.5, 9.5],
  [1152, 4.5, 5.0, 5.5, 6.5, 7.5, 9.0, 9.0, 9.5],
  [1167, 4.5, 5.0, 5.5, 6.5, 7.5, 9.0, 9.5, 9.5],
  [1182, 4.5, 5.0, 5.5, 6.5, 7.5, 9.5, 9.5, 10.0],
  [1182, 4.5, 5.0, 5.5, 6.5, 7.5, 9.5, 9.5, 10.0],
  [1197, 4.5, 5.0, 5.5, 6.5, 8.0, 10.0, 10.5, 10.5],
  [1212, 4.5, 5.0, 5.5, 6.5, 8.0, 10.0, 10.5, 10.5],
  [1227, 4.5, 5.0, 5.5, 6.5, 8.0, 10.5, 11.0, 11.5],
  [1242, 4.5, 5.0, 5.5, 6.5, 8.5, 11.5, 12.0, 12.5],
  [1257, 4.5, 5.0, 5.5, 6.5, 8.5, 12.0, 12.5, 13.0],
  [1272, 4.5, 5.0, 5.5, 6.5, 9.0, 12.0, 12.5, 12.5],
  [1287, 4.5, 5.0, 5.5, 6.5, 8.5, 11.0, 11.5, 11.5],
  [1302, 4.5, 5.0, 5.5, 6.5, 8.5, 10.5, 11.0, 11.0],
  [1317, 4.5, 5.0, 5.5, 6.5, 8.5, 10.0, 10.0, 10.0],
  [1332, 4.5, 5.0, 5.5, 6.5, 8.0, 9.5, 9.5, 9.5],
  [1347, 4.5, 5.0, 5.5, 6.5, 8.0, 9.0, 9.0, 8.5],
  [1362, 4.5, 5.0, 5.5, 6.5, 8.0, 8.0, 8.0, 8.0],
  [1362, 4.5, 5.0, 5.5, 6.5, 8.0, 8.0, 8.0, 8.0],
  [1377, 4.5, 5.0, 5.5, 6.5, 7.5, 7.5, 7.5, 7.0],
  [1392, 4.5, 5.0, 5.5, 6.5, 7.5, 7.0, 7.0, 7.0],
  [1407, 4.5, 5.0, 5.5, 6.5, 7.0, 6.5, 6.5, 6.5],
  [1421, 4.5, 5.0, 5.5, 6.5, 7.0, 6.5, 6.5, 6.0],
  [1436, 4.5, 5.0, 5.5, 6.5, 7.0, 6.0, 6.0, 6.0],
  [1451, 4.5, 5.0, 5.5, 6.5, 6.5, 6.0, 6.0, 6.0],
  [1466, 4.5, 5.0, 5.5, 6.5, 6.5, 6.0, 6.0, 6.0],
];

const pair = (e) => e && [e.below && e.below.point, e.above.point];

test('surface lies between the highest steady and the lowest swinging point', () => {
  assert.deepEqual(pair(estimateFill(feedOf([0, 0, 0, 0, 0, 0, 0, 3]))), [7, 8]);
  assert.deepEqual(pair(estimateFill(feedOf([0, 0, 0, 0, 0, 2.4, 2.7, 3]))), [5, 6]);
});

test('a clearly damped point is at the surface', () => {
  const feed = feedOf([0, 0, 0, 0, 1.5, 3, 3, 3]);
  const e = estimateFill(feed);
  assert.deepEqual([e.below.point, e.at.point, e.above.point], [4, 5, 6]);
  const layout = markerLayout(latestPoints(feed));
  assert.equal(fillY(layout, e), layout[4].y);
});

test('real probe: 1-4 buried, 5 at the surface, 6-8 in the air', () => {
  const channel = {};
  HEIGHTS.forEach((h, i) => (channel['field' + (i + 1)] = `P${i + 1} (${h} cm)`));
  const feeds = REAL_DAY.map(([min, ...v]) => ({
    created_at: new Date(T0 + min * 60000).toISOString(),
    ...Object.fromEntries(v.map((x, i) => ['field' + (i + 1), x])),
  }));
  const feed = parseFeed({ channel, feeds });
  const e = estimateFill(feed);
  assert.deepEqual([e.below.point, e.at.point, e.above.point], [4, 5, 6]);
  // it got warmer outside: no self-heating warning
  assert.deepEqual(alerts(feed, { maxTemp: 25, risePerDay: 3, staleMinutes: 0 }), []);
});

test('one 0.5 degC step of a buried point is not a damped swing', () => {
  const feed = feedOf([0, 0, 0, 0, 0, 0, 0, 1.6]);
  feed.entries.forEach((e, k) => (e.values[6] = k % 5 ? 6 : 6.5));
  const e = estimateFill(feed);
  assert.deepEqual(pair(e), [7, 8]);
  assert.equal(e.at, null);
});

test('a slow drift of the grain is not a daily swing', () => {
  assert.deepEqual(pair(estimateFill(feedOf([0, 0, 0, 0, 0, 0, 0, 2], { drift: 0.05 }))), [7, 8]);
});

test('empty silo: even the lowest point swings', () => {
  assert.deepEqual(pair(estimateFill(feedOf([3, 3, 3, 3, 3, 3, 3, 3]))), [null, 1]);
});

test('cold air at the floor does not lower the level', () => {
  assert.deepEqual(pair(estimateFill(feedOf([2, 0, 0, 0, 0, 0, 0, 3]))), [7, 8]);
});

test('no guess: steady weather, short data, steady top point, no data', () => {
  assert.equal(estimateFill(feedOf([0, 0, 0, 0, 0, 0, 0, 1])), null);
  assert.equal(estimateFill(feedOf([0, 0, 0, 0, 0, 0, 0, 3], { hours: 12 })), null);
  assert.equal(estimateFill(feedOf([0, 0, 0, 0, 3, 0, 0, 0])), null);
  assert.equal(estimateFill(parseFeed({ feeds: [] })), null);
  assert.equal(estimateFill(null), null);
});

test('after the weather calms down the last clear day is used', () => {
  const e = estimateFill(feedOf([0, 0, 0, 0, 0, 0, 0, 3], { hours: 120, quietAfter: 48 }));
  assert.deepEqual(pair(e), [7, 8]);
  assert.ok(e.t < T0 + 100 * HOUR);
});

test('a missing sensor is skipped; heights give the order', () => {
  assert.deepEqual(pair(estimateFill(feedOf([0, 0, 0, 0, 0, 0, null, 3]))), [6, 8]);
  const upsideDown = feedOf([3, 0, 0, 0, 0, 0, 0, 0], { heights: [...HEIGHTS].reverse() });
  assert.deepEqual(pair(estimateFill(upsideDown)), [2, 1]);
});

test('a level older than the limit is not used', () => {
  const feed = feedOf([0, 0, 0, 0, 0, 0, 0, 3], { hours: 14 * 24, quietAfter: 48 });
  assert.ok(estimateFill(feed));
  assert.equal(estimateFill(feed, DRAWN_MAX_AGE), null);
});

test('swing: up and down counts, one-way changes do not; 18 h of data needed', () => {
  const swingOf = (values) => {
    const feed = { entries: values.map((v, h) => ({ t: T0 + h * HOUR, values: [v] })) };
    return dayStats(feed, 0, T0 + (values.length - 1) * HOUR, 3 * HOUR, 24 * HOUR, 18 * HOUR);
  };
  const hours = Array.from({ length: 25 }, (_, h) => h);
  assert.equal(swingOf(hours.map((h) => 5 + h / 4)).swing, 0);
  assert.equal(swingOf(hours.map((h) => (h < 12 ? 5 : 10))).swing, 0);
  assert.equal(swingOf(hours.map((h) => (h >= 8 && h < 14 ? 10 : 5))).swing, 5);
  assert.equal(swingOf(hours.slice(0, 12)), null);
  // entries at the ends only: the gap between them is not data
  const gap = { entries: [0, 1, 2, 3, 4, 22, 23, 24].map((h) => ({ t: T0 + h * HOUR, values: [h] })) };
  assert.equal(dayStats(gap, 0, T0 + 24 * HOUR, 3 * HOUR, 24 * HOUR, 18 * HOUR), null);
});

test('several damped points: the surface is at the lowest one', () => {
  const e = estimateFill(feedOf([0, 0, 0, 0, 0, 1.6, 2, 4]));
  assert.deepEqual([e.below.point, e.at.point, e.above.point], [5, 6, 7]);
});

test('drawn surface: halfway between the two points, full without an estimate', () => {
  const feed = feedOf([0, 0, 0, 0, 0, 0, 0, 3]);
  const layout = markerLayout(latestPoints(feed));
  const y = fillY(layout, estimateFill(feed));
  assert.ok(Math.abs(y - (layout[6].y + layout[7].y) / 2) < 1e-9);
  assert.equal(fillY(layout, null), SILO.topY + 2);
  assert.equal(fillY(layout, undefined), SILO.topY + 2);
  const empty = feedOf([3, 3, 3, 3, 3, 3, 3, 3]);
  assert.equal(fillY(layout, estimateFill(empty)), (SILO.tipY + layout[0].y) / 2);
});

const bundle = await build({
  stdin: {
    contents: `export { AmountNote, FillNote, SiloView } from './src/components/SiloView.jsx';`,
    resolveDir: new URL('..', import.meta.url).pathname,
  },
  bundle: true,
  write: false,
  format: 'esm',
  platform: 'node',
  jsx: 'automatic',
  jsxImportSource: 'preact',
  plugins: [
    {
      name: 'i18n',
      setup(b) {
        b.onResolve({ filter: /^preact\/hooks$/ }, () => ({ path: 'hooks', namespace: 'fixtures' }));
        b.onLoad({ filter: /^hooks$/, namespace: 'fixtures' }, () => ({
          contents: 'export const useContext = () => globalThis.fillI18n;',
        }));
      },
    },
  ],
});
const { AmountNote, FillNote, SiloView } = await import(
  'data:text/javascript;base64,' + Buffer.from(bundle.outputFiles[0].text).toString('base64')
);

const nodes = (n) =>
  !n || typeof n !== 'object' ? [] : Array.isArray(n) ? n.flatMap(nodes) : [n, ...nodes(n.props?.children)];
const text = (n) =>
  Array.isArray(n) ? n.map(text).join('') : n && typeof n === 'object' ? text(n.props?.children) : (n ?? '');

test('note and drawing in pl/en', () => {
  const feed = feedOf([0, 0, 0, 0, 0, 0, 0, 3]);
  const noHeights = feedOf([0, 0, 0, 0, 0, 0, 0, 3], { heights: null });
  const empty = feedOf([3, 3, 3, 3, 3, 3, 3, 3]);
  for (const [lang, known, points, low] of [
    ['pl', 'między 6,5 a 7,5 m', 'między punktem 7 a 8', 'poniżej 0,5 m'],
    ['en', 'between 6.5 and 7.5 m', 'between points 7 and 8', 'below 0.5 m'],
  ]) {
    globalThis.fillI18n = { lang, t: (k, p) => translate(lang, k, p) };
    try {
      assert.ok(text(FillNote({ fill: estimateFill(feed) })).includes(known));
      assert.ok(text(FillNote({ fill: estimateFill(noHeights) })).includes(points));
      assert.ok(text(FillNote({ fill: estimateFill(empty) })).includes(low));
      assert.equal(
        text(FillNote({ fill: estimateFill(feedOf([0, 0, 0, 0, 1.5, 3, 3, 3])) })).includes(
          translate(lang, 'fill.atHeight', { h: lang === 'pl' ? '4,5' : '4.5' }),
        ),
        true,
      );
      assert.equal(text(FillNote({ fill: null })), translate(lang, 'fill.unknown'));
      const five = estimateFill(feedOf([0, 0, 0, 0, 1.5, 3, 3, 3], { heights: METRE }));
      const note = text(AmountNote({ fill: five, diameterM: 5.35, density: 0.72 }));
      assert.ok(
        note.includes('112 m³') && note.includes('81 t (±8 t)') && note.includes(lang === 'pl' ? '5,35' : '5.35'),
        note,
      );
      const volume = text(AmountNote({ fill: five, diameterM: 5.35, density: 0 }));
      assert.ok(volume.includes('112 m³ (±11 m³)') && !volume.includes('t/m³'), volume);
      assert.equal(AmountNote({ fill: five, diameterM: 0, density: 0.72 }), null);
      const grain = (fill) =>
        nodes(SiloView({ points: latestPoints(feed), fill })).find((n) => n.props?.fill === 'url(#grain)').props;
      assert.equal(grain(null).opacity, '.3');
      assert.equal(grain(undefined).opacity, '.95');
      assert.notEqual(grain(estimateFill(feed)).d, grain(undefined).d);
    } finally {
      delete globalThis.fillI18n;
    }
  }
});

test('amount of grain from the level', () => {
  const amount = (amp, heights = METRE) => grainAmount(estimateFill(feedOf(amp, { heights })), 5.35, 0.72);
  const between = amount([0, 0, 0, 0, 3, 3, 3, 3]); // 4..5 m
  assert.ok(Math.abs(between.m3 - 4.5 * 22.48) < 0.1);
  assert.ok(Math.abs(between.m3Error - 11.24) < 0.01);
  assert.ok(Math.abs(between.tonnes - between.m3 * 0.72) < 1e-9);
  const empty = amount([3, 3, 3, 3, 3, 3, 3, 3]); // 0..1 m
  assert.ok(Math.abs(empty.m3 - 0.5 * 22.48) < 0.1);
  assert.equal(amount([0, 0, 0, 0, 3, 3, 3, 3], null), null);
  assert.equal(grainAmount(null, 5.35, 0.72), null);
  // the order fell back to point numbers and contradicts the heights
  const mixed = { below: { heightCm: 500 }, at: null, above: { heightCm: 400 } };
  assert.equal(grainAmount(mixed, 5.35, 0.72), null);
});
