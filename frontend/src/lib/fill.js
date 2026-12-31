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
  // A daily mean without a warm afternoon would look like a colder day.
  meanMinSpanMs: 22 * HOUR,
  stepMs: 12 * HOUR, // steps back when the weather was too steady
  // The probe reads in 0.5 degC steps: a smaller air swing would make one
  // step of a buried point look like a damped swing.
  minAirSwing: 3,
  airRatio: 0.7, // of the largest swing: from here on a point is in the air
  aliveSwing: 1, // the top still follows the weather: more than two steps
  surfaceRatio: 0.25, // from here up to airRatio: at the grain surface
};

/**
 * Mean and swing of point i over windowMs before `end`; null with less than
 * minSpanMs of data. A value holds until the next entry, at most gapMs. Swing =
 * the smaller of the largest rise and the largest fall: the weather goes up
 * and down, heating grain or a point just buried changes one way only.
 */
export function dayStats(feed, i, end, gapMs, windowMs, minSpanMs) {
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
  return covered >= minSpanMs ? { mean: sum / covered, swing: Math.min(rise, fall) } : null;
}

/** Points with enough data before `end`, bottom to top. */
function pointsAt(feed, end, gapMs, opt) {
  const points = [];
  for (let i = 0; i < feed.fields.length; i++) {
    const s = dayStats(feed, i, end, gapMs, opt.windowMs, opt.minSpanMs);
    if (s) points.push({ point: i + 1, heightCm: feed.fields[i].heightCm, swing: s.swing });
  }
  // bottom to top: by height when all are known, else by point number
  if (points.every((p) => p.heightCm !== null)) points.sort((a, b) => a.heightCm - b.heightCm);
  return points;
}

function levelOf(points, end, opt) {
  if (points.length < 2) return null;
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
    const e = levelOf(pointsAt(feed, end, gapMs, opt), end, opt);
    if (e) return e;
  }
  return null;
}

/**
 * For the warnings: {top, points} = the highest point and the set of points in
 * the air or at the surface, or null. While the weather warms, a damped point
 * rises almost without a fall and looks buried, so what was exposed in any
 * clear window of recentMs stays exposed. On overcast days the last clear day
 * up to oldestMs counts while the top still moves; a top that went quiet may
 * have been buried since. Same rules as the firmware (grain_trend.cpp).
 */
export function exposedPoints(feed, gapMs, recentMs, oldestMs, opt = FILL) {
  if (!feed.entries.length) return null;
  const end = feed.entries[feed.entries.length - 1].t;
  const exposed = (e) => e.points.slice(e.points.findIndex((p) => p === (e.at || e.above)));
  let found = null;
  let alive = 0;
  for (let back = 0; back <= recentMs; back += opt.stepMs) {
    const points = pointsAt(feed, end - back, gapMs, opt);
    if (points.length < 2) continue;
    alive = Math.max(alive, points[points.length - 1].swing);
    const e = levelOf(points, end - back, opt);
    if (!e) continue;
    if (!found) found = { top: points[points.length - 1].point, points: new Map() };
    for (const p of exposed(e)) found.points.set(p.point, p);
  }
  for (let back = recentMs + 24 * HOUR; !found && alive >= opt.aliveSwing && back <= oldestMs; back += 24 * HOUR) {
    const e = levelOf(pointsAt(feed, end - back, gapMs, opt), end - back, opt);
    if (e) found = { top: e.points[e.points.length - 1].point, points: new Map(exposed(e).map((p) => [p.point, p])) };
  }
  return found;
}

/**
 * Rough amount of grain under a level surface: {m3, tonnes, m3Error,
 * tonnesError}. The surface lies anywhere between the middles of the gaps
 * around the point at the surface, or between the buried and the free point;
 * the error is half of that. null = level, heights or silo size unknown.
 */
export function grainAmount(fill, diameterM, density) {
  if (!fill || !(diameterM > 0)) return null;
  const { below, at, above } = fill;
  const cm = [below, at, above].filter(Boolean).map((p) => p.heightCm);
  if (cm.some((h) => h === null)) return null;
  const floor = below ? below.heightCm : 0;
  const low = at ? (floor + at.heightCm) / 2 : floor;
  const high = at ? (at.heightCm + above.heightCm) / 2 : above.heightCm;
  if (high < low) return null; // heights and point order disagree
  const m3PerCm = (Math.PI * diameterM * diameterM) / 400;
  const m3 = ((low + high) / 2) * m3PerCm;
  const m3Error = ((high - low) / 2) * m3PerCm;
  const known = density > 0;
  return { m3, m3Error, tonnes: known ? m3 * density : null, tonnesError: known ? m3Error * density : null };
}
