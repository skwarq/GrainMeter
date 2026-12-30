// SPDX-License-Identifier: MIT
#ifndef GM_GRAIN_TREND_H
#define GM_GRAIN_TREND_H

#include <stdint.h>

#include "data/history_log.h"

namespace gm {

enum : uint32_t {
  kDayS = 24u * 3600u,
  // Clear windows of this time are taken together.
  kLevelMaxAgeS = 3u * kDayS,
  // Without one, the last clear day up to this age, see grainLevel().
  kLevelOldestS = 10u * kDayS,
};

// Mean temperature of every point over one day. A whole day cancels the
// day/night cycle and the sun on the roof; noise of single readings too.
struct DailyMeans {
  int16_t centi[kMaxPoints];  // kHistoryMissing = less than 22 h of data
};

// Mean over (end - 24 h, end]. The history stores changes only, so a value
// holds until the next record, but never longer than maxGapS.
bool dailyMeans(HistoryLog& history, uint32_t end, uint32_t maxGapS,
                DailyMeans* out);

// Where the grain ends, from the probe itself: the daily wave fades within
// about 5 cm of grain, so buried points are flat while points in the air
// swing. Same rules and limits as frontend/src/lib/fill.js.
struct GrainLevel {
  bool known;
  uint8_t top;      // 1..kMaxPoints: highest point, always in the air
  uint8_t exposed;  // bit per point: in the air or at the grain surface
};

// Exposed points of the last days before `end`; false = not known. The silo
// may have been filled since, so an old level needs a top that still moves.
// heightCm: per point, negative = unknown (then the point numbers count).
bool grainLevel(HistoryLog& history, uint32_t end, uint32_t maxGapS,
                const int16_t heightCm[kMaxPoints], GrainLevel* out);

}  // namespace gm

#endif
