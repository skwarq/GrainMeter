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
// kHistoryMissing = not known. True if a point reached the limit.
static bool meanChange(HistoryLog& history, uint32_t end, uint32_t span,
                       uint32_t maxGapS, int limit, int16_t out[kMaxPoints]) {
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
    if (out[p] >= limit) over = true;
  }
  return over;
}
// Change of the daily means over alarm_rise_h, centi degC; kHistoryMissing =
// not known yet. Whole days are compared, so the sun and the nights cancel
// out. Points above the grain and at its surface follow the weather: only
// what exceeds the change of the air at the top is left there.
static void dailyTrends(const Config& cfg, uint32_t epoch, HistoryLog& history,
                        uint32_t maxGapS, const int16_t heightCm[kMaxPoints],
                        int limit, int16_t trend[kMaxPoints]) {
  uint32_t span = cfg.alarmRiseH * 3600u;
  if (span < kDayS) span = kDayS;  // shorter = the same day compared twice
  if (!meanChange(history, epoch, span, maxGapS, limit, trend)) return;
  // Only now is more history read: a point is over the limit.
  GrainLevel level;
  if (!grainLevel(history, epoch, maxGapS, heightCm, &level) ||
      trend[level.top - 1] == kHistoryMissing) {
    // Without the level or the air the first sunny day looks like heating until
    // the evening. Heating lasts, so wait until it is over the limit half a
    // day.
    int16_t earlier[kMaxPoints];
    meanChange(history, epoch - kDayS / 2, span, maxGapS, limit, earlier);
    for (int p = 0; p < kMaxPoints; ++p) {
      if (earlier[p] == kHistoryMissing || earlier[p] < limit) {
        trend[p] = kHistoryMissing;
      }
    }
    return;
  }
  const int16_t air = trend[level.top - 1];
  if (air <= 0) return;
  for (int p = 0; p < kMaxPoints; ++p) {
    if ((level.exposed & (1u << p)) && trend[p] != kHistoryMissing) {
      trend[p] = static_cast<int16_t>(trend[p] - air);
    }
  }
}
void alarmEvaluate(AlarmState& a, const Config& cfg, const MeasureReport& m,
                   HistoryLog& history, uint32_t maxGapS,
                   const int16_t heightCm[kMaxPoints]) {
  const bool rising = cfg.alarmRiseCenti && a.active && a.reason == AlarmRise;
  // An active alarm ends only clearly below the threshold.
  const int riseLimit =
      static_cast<int>(cfg.alarmRiseCenti) * (rising ? 3 : 4) / 4;
  int16_t trend[kMaxPoints];
  for (int p = 0; p < kMaxPoints; ++p) trend[p] = kHistoryMissing;
  if (cfg.alarmRiseCenti && m.epoch) {
    dailyTrends(cfg, m.epoch, history, maxGapS, heightCm, riseLimit, trend);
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
        value = a.centi;
      } else if (rising && a.point == r.point && reason == AlarmNone) {
        reason = AlarmRise;
        point = r.point;
        value = a.centi;
        rise = a.riseCenti;
      }
      continue;
    }
    if (cfg.alarmTempCenti) {
      if (r.centi >= static_cast<int>(cfg.alarmTempCenti))
        a.tempMask |= bit;
      else if (r.centi <= static_cast<int>(cfg.alarmTempCenti) - 100)
        a.tempMask &= ~bit;
    }
    const int16_t delta = trend[r.point - 1];
    const bool known = delta != kHistoryMissing;
    if (a.tempMask & bit) {
      reason = AlarmTemp;
      point = r.point;
      value = r.centi;
      rise = known ? delta : 0;
    } else if (reason != AlarmTemp && cfg.alarmRiseCenti && known &&
               delta >= riseLimit && (reason == AlarmNone || delta > rise)) {
      reason = AlarmRise;
      point = r.point;
      value = r.centi;
      rise = delta;
    }
  }
  a.tempMask &= seen;
  const bool wasActive = a.active != 0;
  if (reason != AlarmNone) {
    a.active = 1;
    a.reason = reason;
    a.point = point;
    a.centi = value;
    a.riseCenti = rise;
    if (!wasActive) {
      a.startEpoch = m.epoch;
      a.startMonoS = m.monoS;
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
