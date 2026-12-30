// SPDX-License-Identifier: MIT
#include "data/grain_trend.h"

#include <math.h>

namespace gm {
namespace {

const float kMinHours = 18.0f;  // of the swing window
// A mean must cover nearly the whole day: a missing warm afternoon alone
// would look like a colder day.
const float kMeanMinHours = 22.0f;
// Larger steps back in time are a corrected clock, not jitter.
const uint32_t kClockStepS = 600;
// The probe reads in 0.5 degC steps: with a smaller swing of the air one step
// of a buried point would look like a damped swing.
const float kMinAirSwing = 300.0f;  // centi degC
const float kAirRatio = 0.7f;       // of the largest swing: in the air
const float kSurfaceRatio = 0.25f;  // from here to kAirRatio: at the surface
// A day and a half holds a whole rise and a whole fall at any time of day.
const uint32_t kSwingWindowS = kDayS * 3 / 2;
const uint32_t kLookBackStepS = kDayS / 2;
// The top still follows the weather: more than two steps of the sensor.
const float kAliveSwing = 100.0f;  // centi degC

// Splits a day of history into stretches of constant temperature per point.
class DayVisitor {
 public:
  DayVisitor(uint32_t end, uint32_t lengthS, uint32_t maxGapS)
      : from_(end > lengthS ? end - lengthS : 0),
        end_(end),
        maxGap_(maxGapS),
        has_(false) {}
  virtual ~DayVisitor() {}

  bool run(HistoryLog& history) {
    has_ = false;
    clockStep_ = false;
    // start earlier: the state at the start of the day may be an older record
    const uint32_t start = from_ > maxGap_ ? from_ - maxGap_ : 0;
    if (!history.forEach(start, end_, visit, this)) return false;
    if (clockStep_) return false;  // the hours overlap: no valid sums
    if (has_) stretch(end_);
    return true;
  }

 protected:
  // Point p kept this temperature for so many hours (called in time order).
  virtual void constant(int p, float centi, float hours) = 0;

 private:
  static bool visit(void* ctx, const HistoryRecord& r) {
    DayVisitor& v = *static_cast<DayVisitor*>(ctx);
    if (v.has_ && r.epoch + kClockStepS < v.last_.epoch) {
      v.clockStep_ = true;
      return false;
    }
    if (v.has_) v.stretch(r.epoch);
    v.last_ = r;
    v.has_ = true;
    return true;
  }

  void stretch(uint32_t until) {
    const uint32_t a = last_.epoch > from_ ? last_.epoch : from_;
    uint32_t b = until < end_ ? until : end_;
    if (b > last_.epoch && b - last_.epoch > maxGap_) b = last_.epoch + maxGap_;
    if (b <= a) return;
    for (int p = 0; p < kMaxPoints; ++p) {
      if (last_.centi[p] == kHistoryMissing ||
          last_.status[p] != static_cast<uint8_t>(ReadStatus::Ok)) {
        continue;
      }
      constant(p, last_.centi[p], static_cast<float>(b - a) / 3600.0f);
    }
  }

  uint32_t from_, end_, maxGap_;
  bool has_;
  bool clockStep_ = false;
  HistoryRecord last_;
};

// Time-weighted mean and swing of every point.
class DayStats : public DayVisitor {
 public:
  DayStats(uint32_t end, uint32_t lengthS, uint32_t maxGapS)
      : DayVisitor(end, lengthS, maxGapS), s_() {}
  float hours(int p) const { return s_[p].hours; }
  float mean(int p) const { return s_[p].sum / s_[p].hours; }
  // The smaller of the largest rise and the largest fall within the day. The
  // weather goes up and down; heating grain or a sensor that was just buried
  // changes one way only and must not pass for air.
  float swing(int p) const { return fminf(s_[p].rise, s_[p].fall); }

 protected:
  void constant(int p, float centi, float hours) override {
    Stat& s = s_[p];
    if (s.hours <= 0) s.min = s.max = centi;
    s.min = fminf(s.min, centi);
    s.max = fmaxf(s.max, centi);
    s.rise = fmaxf(s.rise, centi - s.min);
    s.fall = fmaxf(s.fall, s.max - centi);
    s.sum += centi * hours;
    s.hours += hours;
  }

 private:
  struct Stat {
    float hours, sum, min, max, rise, fall;
  };
  Stat s_[kMaxPoints];
};

bool levelAt(HistoryLog& history, uint32_t end, uint32_t maxGapS,
             const int16_t heightCm[kMaxPoints], GrainLevel* out,
             float* topSwing) {
  DayStats day(end, kSwingWindowS, maxGapS);
  if (!day.run(history)) return false;
  int order[kMaxPoints];
  int n = 0;
  bool heights = true;
  for (int p = 0; p < kMaxPoints; ++p) {
    if (day.hours(p) < kMinHours) continue;
    order[n++] = p;
    if (heightCm[p] < 0) heights = false;
  }
  if (n < 2) return false;
  // bottom to top: by height when all are known, else by point number
  for (int i = 1; heights && i < n; ++i) {
    const int p = order[i];
    int k = i;
    for (; k > 0 && heightCm[order[k - 1]] > heightCm[p]; --k) {
      order[k] = order[k - 1];
    }
    order[k] = p;
  }
  *topSwing = day.swing(order[n - 1]);
  float largest = 0;
  for (int i = 0; i < n; ++i) largest = fmaxf(largest, day.swing(order[i]));
  if (largest < kMinAirSwing) return false;
  int k = n;
  while (k > 0 && day.swing(order[k - 1]) >= largest * kAirRatio) --k;
  // The top does not swing although another point does: full to the top, or
  // a fan is running.
  if (k == n) return false;
  while (k > 0 && day.swing(order[k - 1]) >= largest * kSurfaceRatio) --k;
  out->known = true;
  out->top = static_cast<uint8_t>(order[n - 1] + 1);
  out->exposed = 0;
  for (; k < n; ++k) {
    out->exposed = static_cast<uint8_t>(out->exposed | (1u << order[k]));
  }
  return true;
}

}  // namespace

bool dailyMeans(HistoryLog& history, uint32_t end, uint32_t maxGapS,
                DailyMeans* out) {
  for (int p = 0; p < kMaxPoints; ++p) out->centi[p] = kHistoryMissing;
  if (!history.available() || end <= kDayS) return false;
  DayStats day(end, kDayS, maxGapS);
  if (!day.run(history)) return false;
  for (int p = 0; p < kMaxPoints; ++p) {
    if (day.hours(p) >= kMeanMinHours) {
      out->centi[p] = static_cast<int16_t>(lroundf(day.mean(p)));
    }
  }
  return true;
}

bool grainLevel(HistoryLog& history, uint32_t end, uint32_t maxGapS,
                const int16_t heightCm[kMaxPoints], GrainLevel* out) {
  *out = GrainLevel();
  if (!history.available()) return false;
  // While the weather warms, a damped point rises almost without a fall and
  // looks buried. So what was exposed in any clear window stays exposed.
  float alive = 0;
  for (uint32_t back = 0; back <= kLevelMaxAgeS && end > back + kDayS;
       back += kLookBackStepS) {
    GrainLevel one = GrainLevel();
    float swing = 0;
    if (levelAt(history, end - back, maxGapS, heightCm, &one, &swing)) {
      if (!out->known) out->top = one.top;
      out->known = true;
      out->exposed = static_cast<uint8_t>(out->exposed | one.exposed);
    }
    alive = fmaxf(alive, swing);
  }
  // Overcast days: an older level counts while the top still moves with the
  // weather. A top that went quiet may have been buried since.
  for (uint32_t back = kLevelMaxAgeS + kDayS;
       !out->known && alive >= kAliveSwing && back <= kLevelOldestS &&
       end > back + kDayS;
       back += kDayS) {
    GrainLevel one = GrainLevel();
    float swing = 0;
    if (levelAt(history, end - back, maxGapS, heightCm, &one, &swing)) {
      *out = one;
    }
  }
  return out->known;
}

}  // namespace gm
