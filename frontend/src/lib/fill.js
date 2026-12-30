// Rough grain level from the probe itself, for the silo drawing only.
//
// Grain is a good insulator: the daily temperature wave fades within about
// 5 cm, so a buried point hardly changes during a day while a point in the
// air above the grain follows the weather. The surface therefore lies between
// the lowest point of the swinging group at the top and the point below it.
// Points with a clearly damped swing sit at the surface itself.
// The resolution is the spacing of the points; it is not a weight measurement.

const HOUR = 3600 * 1000;

export const FILL = {
  windowMs: 36 * HOUR, // holds a whole rise and a whole fall at any time of day
  minSpanMs: 18 * HOUR,
  stepMs: 12 * HOUR, // steps back when the weather was too steady
  // The probe reads in 0.5 degC steps: a smaller air swing would make one
  // step of a buried point look like a damped swing.
  minAirSwing: 3,
  airRatio: 0.7, // of the largest swing: from here on a point is in the air
  surfaceRatio: 0.25, // from here up to airRatio: at the grain surface
};

/**
 * Mean and swing of point i over windowMs before `end`; null with less than
 * 18 h of data. A value holds until the next entry, at most gapMs. Swing =
 * the smaller of the largest rise and the largest fall: the weather goes up
 * and down, heating grain or a point just buried changes one way only.
 */
export function dayStats(feed, i, end, gapMs, windowMs = 24 * HOUR, opt = FILL) {
  const { entries } = feed;
  const start = end - windowMs;
  let sum = 0;
  let covered = 0;
  let min = Infinity;
  let max = -Infinity;
  let rise = 0;
  let fall = 0;
  for (let k = 0; k < entries.length && entries[k].t <= end; k++) {
    const e = entries[k];
    const v = e.values[i];
    const next = k + 1 < entries.length ? entries[k + 1].t : end;
    const until = Math.min(next, end, e.t + gapMs);
    if (v === null || until < start || (until === start && e.t < start)) continue;
    const w = until - Math.max(e.t, start);
    min = Math.min(min, v);
    max = Math.max(max, v);
    rise = Math.max(rise, v - min);
    fall = Math.max(fall, max - v);
    sum += v * w;
    covered += w;
  }
  return covered >= opt.minSpanMs ? { mean: sum / covered, swing: Math.min(rise, fall) } : null;
}

function estimateAt(feed, end, gapMs, opt) {
  const points = [];
  for (let i = 0; i < feed.fields.length; i++) {
    const s = dayStats(feed, i, end, gapMs, opt.windowMs, opt);
    if (s) points.push({ point: i + 1, heightCm: feed.fields[i].heightCm, swing: s.swing });
  }
  if (points.length < 2) return null;
  // bottom to top: by height when all are known, else by point number
  if (points.every((p) => p.heightCm !== null)) points.sort((a, b) => a.heightCm - b.heightCm);
  const largest = Math.max(...points.map((p) => p.swing));
  if (largest < opt.minAirSwing) return null;
  let k = points.length;
  while (k > 0 && points[k - 1].swing >= largest * opt.airRatio) k--;
  // The top point does not swing although another one does: the silo is full
  // to the top or a fan is running. The drawing must not guess.
  if (k === points.length) return null;
  let a = k;
  while (a > 0 && points[a - 1].swing >= largest * opt.surfaceRatio) a--;
  return {
    t: end,
    below: a > 0 ? points[a - 1] : null,
    at: a < k ? points[a] : null,
    above: points[a < k ? a + 1 : k],
    points,
  };
}

/**
 * Newest estimate in the loaded range: {t, below, at, above, points}. The
 * grain surface is at point `at`, or when that is null between `below`
 * (buried, null = even the lowest point is in the air) and `above` (free). null = not enough data or
 * steady weather. gapMs: see gapThreshold(); maxAgeMs: how old it may be.
 */
export function estimateFill(feed, gapMs, maxAgeMs = Infinity, opt = FILL) {
  if (!feed || !feed.entries.length) return null;
  const first = feed.entries[0].t;
  const newest = feed.entries[feed.entries.length - 1].t;
  for (let end = newest; end - first >= opt.minSpanMs && newest - end <= maxAgeMs; end -= opt.stepMs) {
    const e = estimateAt(feed, end, gapMs, opt);
    if (e) return e;
  }
  return null;
}
