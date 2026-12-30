// SPDX-License-Identifier: MIT
#include "app/alarm.h"

#include <string.h>

#include "data/grain_trend.h"
namespace gm {
const char* alarmReasonName(uint8_t reason) {
  return reason == AlarmTemp ? "temp" : reason == AlarmRise ? "rise" : "none";
}
void alarmEnqueue(AlarmState& a, const NotifyEvent& e) {
  if (a.count == kNotifySlots) {
    memmove(a.events, a.events + 1, (kNotifySlots - 1) * sizeof(NotifyEvent));
    --a.count;
    ++a.dropped;
  }
  a.events[a.count++] = e;
}
// Change between the daily means at `end` and `span` earlier, centi degC;
// kHistoryMissing = not known. True if a point reached its limit.
static bool meanChange(HistoryLog& history, uint32_t end, uint32_t span,
                       uint32_t maxGapS, const int limit[kMaxPoints],
                       int16_t out[kMaxPoints]) {
  for (int p = 0; p < kMaxPoints; ++p) out[p] = kHistoryMissing;
  DailyMeans now, before;
  if (end <= span + kDayS || !dailyMeans(history, end, maxGapS, &now) ||
      !dailyMeans(history, end - span, maxGapS, &before)) {
    return false;
  }
  bool over = false;
  for (int p = 0; p < kMaxPoints; ++p) {
    if (now.centi[p] == kHistoryMissing || before.centi[p] == kHistoryMissing) {
      continue;
    }
    out[p] = static_cast<int16_t>(now.centi[p] - before.centi[p]);
    if (out[p] >= limit[p]) over = true;
  }
  return over;
}
// Index of the point that stands for the air: the top one or, while it has no
// data, the next exposed point below that is not the lowest. -1 = none.
static int airPoint(const GrainLevel& level, const int16_t heightCm[kMaxPoints],
                    const int16_t trend[kMaxPoints]) {
  const int top = level.top - 1;
  if (trend[top] != kHistoryMissing) return top;
  bool heights = true;
  for (int p = 0; p < kMaxPoints; ++p) {
    if ((level.exposed & (1u << p)) && heightCm[p] < 0) heights = false;
  }
  int best = -1, lowest = -1;
  for (int p = 0; p < kMaxPoints; ++p) {
    if (!(level.exposed & (1u << p))) continue;
    const auto higher = [&](int a, int b) {
      return heights ? heightCm[a] > heightCm[b] : a > b;
    };
    if (lowest < 0 || higher(lowest, p)) lowest = p;
    if (trend[p] != kHistoryMissing && (best < 0 || higher(p, best))) best = p;
  }
  return best == lowest ? -1 : best;
}
// Change of the daily means over alarm_rise_h, centi degC; kHistoryMissing =
// not known. Whole days are compared, so the sun and the nights cancel out.
// Points above the grain and at its surface follow the weather: only what
// exceeds the change of the air at the top is left there.
static void dailyTrends(const Config& cfg, uint32_t epoch, HistoryLog& history,
                        uint32_t maxGapS, const int16_t heightCm[kMaxPoints],
                        const int limit[kMaxPoints],
                        int16_t trend[kMaxPoints]) {
  uint32_t span = cfg.alarmRiseH * 3600u;
  if (span < kDayS) span = kDayS;  // shorter = the same day compared twice
  if (!meanChange(history, epoch, span, maxGapS, limit, trend)) return;
  // Only now is more history read: a point is over the limit.
  int16_t earlier[kMaxPoints];
  meanChange(history, epoch - kDayS / 2, span, maxGapS, limit, earlier);
  GrainLevel level;
  int air = -1;
  if (grainLevel(history, epoch, maxGapS, heightCm, &level)) {
    air = airPoint(level, heightCm, trend);
  }
  if (air < 0) {
    // Without the level or the air the first sunny day looks like heating
    // until the evening. Heating lasts, so the smaller change of now and half
    // a day ago counts.
    for (int p = 0; p < kMaxPoints; ++p) {
      // kHistoryMissing is the smallest value: unknown stays unknown
      if (earlier[p] < trend[p]) trend[p] = earlier[p];
    }
    return;
  }
  // The surface lags the air: the larger change of now and half a day ago.
  const int change = earlier[air] > trend[air] ? earlier[air] : trend[air];
  if (change <= 0) return;
  for (int p = 0; p < kMaxPoints; ++p) {
    if ((level.exposed & (1u << p)) && trend[p] != kHistoryMissing) {
      trend[p] = static_cast<int16_t>(trend[p] - change);
    }
  }
}
void alarmEvaluate(AlarmState& a, const Config& cfg, const MeasureReport& m,
                   HistoryLog& history, uint32_t maxGapS,
                   const int16_t heightCm[kMaxPoints]) {
  if (!cfg.alarmRiseCenti) a.riseMask = 0;
  const uint8_t risingBefore = a.riseMask;
  uint8_t compared = 0;
  int16_t current[kMaxPoints];
  for (int p = 0; p < kMaxPoints; ++p) current[p] = kHistoryMissing;
  int limit[kMaxPoints];
  for (int p = 0; p < kMaxPoints; ++p) {
    limit[p] = static_cast<int>(cfg.alarmRiseCenti);
    // An alarming point ends its alarm only clearly below the threshold.
    if (a.riseMask & (1u << p)) limit[p] = limit[p] * 3 / 4;
  }
  int16_t trend[kMaxPoints];
  for (int p = 0; p < kMaxPoints; ++p) trend[p] = kHistoryMissing;
  if (cfg.alarmRiseCenti && m.epoch) {
    dailyTrends(cfg, m.epoch, history, maxGapS, heightCm, limit, trend);
  }
  uint8_t reason = AlarmNone, point = 0;
  int16_t value = 0, rise = 0;
  uint8_t seen = 0;
  for (size_t i = 0; i < m.count; ++i) {
    const SensorReading& r = m.readings[i];
    if (!r.point || r.point > kMaxPoints) continue;
    const uint8_t bit = static_cast<uint8_t>(1u << (r.point - 1));
    seen |= bit;
    if (!cfg.alarmTempCenti) a.tempMask &= ~bit;
    if (r.status != ReadStatus::Ok) {
      // A failed reading cannot establish that a hot point has cooled.
      if ((a.tempMask & bit) && reason == AlarmNone) {
        reason = AlarmTemp;
        point = r.point;
        value = kHistoryMissing;
        if (a.point == point) value = a.centi;
      }
      continue;
    }
    if (cfg.alarmTempCenti) {
      if (r.centi >= static_cast<int>(cfg.alarmTempCenti))
        a.tempMask |= bit;
      else if (r.centi <= static_cast<int>(cfg.alarmTempCenti) - 100)
        a.tempMask &= ~bit;
    }
    current[r.point - 1] = r.centi;
    const int16_t delta = trend[r.point - 1];
    const bool known = delta != kHistoryMissing;
    // Without a valid comparison nothing shows that the heating has ended.
    if (cfg.alarmRiseCenti && known) {
      compared |= bit;
      if (delta >= limit[r.point - 1])
        a.riseMask |= bit;
      else
        a.riseMask &= ~bit;
    }
    if (a.tempMask & bit) {
      reason = AlarmTemp;
      point = r.point;
      value = r.centi;
      rise = known ? delta : 0;
    } else if (reason != AlarmTemp && (a.riseMask & bit) && known &&
               (reason == AlarmNone || delta > rise)) {
      reason = AlarmRise;
      point = r.point;
      value = r.centi;
      rise = delta;
    }
  }
  a.tempMask &= seen;
  a.riseMask &= seen;
  if (reason == AlarmNone && a.riseMask) {
    // Only points that cannot be compared now are left. The last values are
    // kept if they belong to the point.
    reason = AlarmRise;
    point = a.point;
    value = a.centi;
    rise = a.riseCenti;
    if (!point || !(a.riseMask & (1u << (point - 1)))) {
      for (point = 1; !(a.riseMask & (1u << (point - 1)));) ++point;
      value = rise = kHistoryMissing;
    }
    if (current[point - 1] != kHistoryMissing) value = current[point - 1];
  }
  const bool wasActive = a.active != 0;
  // An alarm held only by points without data must not hide a new one.
  const bool fresh = reason == AlarmRise &&
                     !(risingBefore & (1u << (point - 1))) &&
                     !(risingBefore & a.riseMask & compared);
  if (reason != AlarmNone) {
    a.active = 1;
    a.reason = reason;
    a.point = point;
    a.centi = value;
    a.riseCenti = rise;
    if (!wasActive) {
      a.startEpoch = m.epoch;
      a.startMonoS = m.monoS;
    }
    if (!wasActive || fresh) {
      a.pendingWindow = 1;
      NotifyEvent e = {m.epoch,     m.monoS, value, rise,
                       NotifyAlarm, reason,  point, 0};
      alarmEnqueue(a, e);
    }
  } else if (wasActive) {
    a.active = 0;
    NotifyEvent e = {m.epoch,     m.monoS,  a.centi, a.riseCenti,
                     NotifyClear, a.reason, a.point, 0};
    alarmEnqueue(a, e);
    a.reason = AlarmNone;
  }
}
bool alarmWindowDue(const AlarmState& a, const Config& cfg, uint32_t now) {
  return a.pendingWindow || (a.active && cfg.alarmRepeatMin &&
                             (!a.hasWindow || now - a.lastWindowMonoS >=
                                                  cfg.alarmRepeatMin * 60u));
}
}  // namespace gm
