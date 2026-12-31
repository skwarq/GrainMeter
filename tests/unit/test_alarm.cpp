// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "app/alarm.h"
#include "app/notifications.h"
#include "data/grain_trend.h"
#include "support/test_device.h"

namespace {
gm::MeasureReport reading(int16_t centi, uint32_t epoch = 100000) {
  gm::MeasureReport m = {};
  m.count = 1;
  m.epoch = epoch;
  m.monoS = epoch - 90000;
  m.readings[0].point = 1;
  m.readings[0].status = gm::ReadStatus::Ok;
  m.readings[0].centi = centi;
  return m;
}
const int16_t kNoHeights[gm::kMaxPoints] = {-1, -1, -1, -1, -1, -1, -1, -1};
gm::Config config() {
  gm::Config c;
  gm::configDefaults(&c, "mock://thingspeak");
  return c;
}
void apply(TestDevice& t, const char* text) {
  char err[128];
  ASSERT_TRUE(t.dev->app().applyConfig(gm::Form(text, std::strlen(text)), err,
                                       sizeof(err)))
      << err;
}
}  // namespace
TEST(Alarm, ThresholdHysteresisAndInvalidSensor) {
  auto c = config();
  c.alarmTempCenti = 3000;
  gm::AlarmState a = {};
  gm::HistoryLog h;
  gm::alarmEvaluate(a, c, reading(3000), h, 3600, kNoHeights);
  EXPECT_TRUE(a.active);
  EXPECT_EQ(a.reason, gm::AlarmTemp);
  EXPECT_EQ(a.count, 1);
  gm::alarmEvaluate(a, c, reading(2950), h, 3600, kNoHeights);
  EXPECT_TRUE(a.active);
  auto missing = reading(0);
  missing.readings[0].status = gm::ReadStatus::Missing;
  gm::alarmEvaluate(a, c, missing, h, 3600, kNoHeights);
  EXPECT_TRUE(a.active);
  gm::alarmEvaluate(a, c, reading(2900), h, 3600, kNoHeights);
  EXPECT_FALSE(a.active);
  EXPECT_EQ(a.count, 2);
  EXPECT_EQ(a.events[1].type, gm::NotifyClear);
}
TEST(Alarm, IndependentHysteresisAndUnmappedIgnored) {
  auto c = config();
  c.alarmTempCenti = 3000;
  gm::AlarmState a = {};
  gm::HistoryLog h;
  auto m = reading(3100);
  m.count = 2;
  m.readings[1] = m.readings[0];
  m.readings[1].point = 2;
  gm::alarmEvaluate(a, c, m, h, 3600, kNoHeights);
  m.readings[0].centi = 2900;
  m.readings[1].centi = 2950;
  gm::alarmEvaluate(a, c, m, h, 3600, kNoHeights);
  EXPECT_TRUE(a.active);
  EXPECT_EQ(a.point, 2);
  m.readings[1].point = 0;
  gm::alarmEvaluate(a, c, m, h, 3600, kNoHeights);
  EXPECT_FALSE(a.active);
}
// Silo with 8 points every 1 m and a history written every 15 minutes.
class Silo {
 public:
  explicit Silo(const char* name) : t_(name), c_(config()) {
    c_.alarmRiseCenti = 200;
    c_.alarmRiseH = 24;
    for (int p = 0; p < 8; ++p)
      heights_[p] = static_cast<int16_t>(50 + 100 * p);
  }
  // value(point 1..8, hour) in degC
  template <typename F>
  void run(int hours, F value) {
    for (int q = 0; q <= hours * 4; ++q) {
      gm::HistoryRecord r = {};
      r.epoch = kStart + static_cast<uint32_t>(q) * 900;
      gm::MeasureReport m = {};
      m.count = 8;
      m.epoch = r.epoch;
      m.monoS = r.epoch - kStart;
      for (int p = 0; p < 8; ++p) {
        r.centi[p] =
            static_cast<int16_t>(std::lround(value(p + 1, q / 4.0) * 100));
        r.status[p] = static_cast<uint8_t>(gm::ReadStatus::Ok);
        m.readings[p].point = static_cast<uint8_t>(p + 1);
        m.readings[p].status = gm::ReadStatus::Ok;
        m.readings[p].centi = r.centi[p];
      }
      ASSERT_TRUE(log().append(r, q ? r.epoch - 900 : 0));
      gm::alarmEvaluate(a, c_, m, log(), kGap, heights_);
      if (a.active) {
        ever = true;
        last = m;
      }
    }
  }
  gm::HistoryLog& log() { return t_.dev->app().history(); }
  const int16_t* heights() const { return heights_; }
  gm::Config& cfg() { return c_; }
  enum : uint32_t { kStart = 1700000000, kGap = 3 * 3600 + 3660 };
  gm::AlarmState a = {};
  bool ever = false;
  gm::MeasureReport last = {};

 private:
  TestDevice t_;
  gm::Config c_;
  int16_t heights_[8];
};
// Air above the grain (6-8) and the surface (5) follow the sun; 1-4 are flat.
double weather(int p, double h, double perDay) {
  const double wave = std::max(0.0, std::sin((h - 6) / 24 * 6.283185)) * 6;
  const double warm = h / 24 * perDay;
  if (p >= 6) return 6 + wave + warm;
  if (p == 5) return 6 + 0.4 * wave + 0.6 * warm;
  return 4 + 0.5 * p;
}

TEST(Alarm, SunAndWarmerWeatherAreNotSelfHeating) {
  Silo s("alarm-weather");
  s.run(5 * 24, [](int p, double h) { return weather(p, h, 4); });
  EXPECT_FALSE(s.ever);
}
TEST(Alarm, FirstSunnyDayIsNotSelfHeating) {
  Silo s("alarm-sunny");
  s.run(4 * 24, [](int p, double h) {
    return p >= 5 && h < 48 ? 6.0
                            : weather(p, h, 0) + (p >= 6 && h >= 48 ? 3 : 0);
  });
  EXPECT_FALSE(s.ever);
}
TEST(Alarm, SelfHeatingInTheGrainIsReportedDespiteTheWeather) {
  Silo s("alarm-heating");
  s.run(5 * 24, [](int p, double h) {
    return weather(p, h, 4) + (p == 3 ? h / 24 * 3 : 0);
  });
  EXPECT_TRUE(s.a.active);
  EXPECT_EQ(s.a.reason, gm::AlarmRise);
  EXPECT_EQ(s.a.point, 3);
  EXPECT_NEAR(s.a.riseCenti, 300, 5);
  // one notification, no flapping
  EXPECT_EQ(s.a.count, 1);
  char text[320];
  gm::notifyText(s.cfg(), s.a.events[0], text, sizeof(text));
  EXPECT_NE(std::strstr(text, "punkt 3"), nullptr);
  EXPECT_NE(std::strstr(text, "24 h"), nullptr);
}
TEST(Alarm, HeatingSurfaceExceedsTheWeather) {
  Silo s("alarm-surface");
  s.run(5 * 24, [](int p, double h) {
    return weather(p, h, 1) + (p == 5 ? h / 24 * 4 : 0);
  });
  EXPECT_EQ(s.a.reason, gm::AlarmRise);
  EXPECT_EQ(s.a.point, 5);
}
TEST(Alarm, HeatingTopPointOfAFullSiloIsNotTakenForAir) {
  Silo s("alarm-step");
  // everything is buried; point 8 warms up and stays warm
  s.run(4 * 24, [](int p, double h) {
    return p == 8 ? 5 + 5 * std::min(1.0, std::max(0.0, (h - 50) / 3)) : 5.0;
  });
  EXPECT_TRUE(s.ever);
  EXPECT_EQ(s.a.events[0].point, 8);
}
TEST(Alarm, RefilledSiloForgetsTheOldLevel) {
  Silo s("alarm-refill");
  // 5-8 in the air for two days, then buried and heating together
  s.run(9 * 24, [](int p, double h) {
    if (h < 48) return weather(p, h, 0);
    return p >= 5 ? 6 + (h - 48) / 24 * 3 : 4 + 0.5 * p;
  });
  EXPECT_EQ(s.a.reason, gm::AlarmRise);
  EXPECT_GE(s.a.point, 5);
}
TEST(Alarm, SeveralDampedPointsFollowTheWeather) {
  Silo s("alarm-damped");
  s.run(5 * 24, [](int p, double h) {
    if (p < 6) return 5.0;
    const double k = p == 8 ? 1 : p == 7 ? 0.6 : 0.4;
    return 6 + k * 5 * std::sin(h / 24 * 6.283185) + h / 24 * 3;
  });
  EXPECT_FALSE(s.ever);
}
TEST(Alarm, UnknownLevelWatchesEveryPoint) {
  Silo s("alarm-unknown");
  s.run(4 * 24, [](int p, double h) { return p == 7 ? 5 + h / 24 * 3 : 5.0; });
  EXPECT_EQ(s.a.reason, gm::AlarmRise);
  EXPECT_EQ(s.a.point, 7);
}
TEST(Alarm, RiseNeedsTwoDaysAndSurvivesOneFailedReading) {
  Silo s("alarm-days");
  const auto heating = [](int p, double h) { return p == 2 ? 5 + h / 4 : 5.0; };
  s.run(41, heating);  // the day before has less than 18 h
  EXPECT_FALSE(s.ever);
  Silo full("alarm-days2");
  full.run(60, heating);
  ASSERT_TRUE(full.a.active);
  gm::MeasureReport m = full.last;
  m.readings[1].status = gm::ReadStatus::CrcError;
  gm::alarmEvaluate(full.a, full.cfg(), m, full.log(), Silo::kGap,
                    full.heights());
  EXPECT_TRUE(full.a.active);
  EXPECT_EQ(full.a.count, 1);
  full.cfg().alarmRiseCenti = 0;  // switched off: ends despite the failure
  gm::alarmEvaluate(full.a, full.cfg(), m, full.log(), Silo::kGap,
                    full.heights());
  EXPECT_FALSE(full.a.active);
}
TEST(Alarm, RiseEndsClearlyBelowTheThreshold) {
  Silo s("alarm-hysteresis");
  // up by 3 degC on day 3, then steady
  s.run(6 * 24, [](int p, double h) {
    return p == 2 ? 5 + 3 * std::min(1.0, std::max(0.0, (h - 48) / 24)) : 5.0;
  });
  EXPECT_TRUE(s.ever);
  EXPECT_FALSE(s.a.active);
  EXPECT_EQ(s.a.count, 2);  // one start, one end
}
TEST(Alarm, FailedSensorDoesNotMaskAnotherHeatingPoint) {
  Silo s("alarm-mask");
  s.run(5 * 24, [](int p, double h) {
    return p == 2 ? 5 + h / 24 * 5 : p == 4 ? 5 + h / 24 * 3 : 5.0;
  });
  ASSERT_EQ(s.a.point, 2);
  gm::MeasureReport m = s.last;
  m.readings[1].status = gm::ReadStatus::CrcError;
  gm::alarmEvaluate(s.a, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_EQ(s.a.point, 4);
  // 4 cools down, 2 is still not comparable: the alarm stays
  m.readings[3].point = 0;
  gm::AlarmState reads = s.a;
  gm::alarmEvaluate(s.a, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_TRUE(s.a.active);
  EXPECT_EQ(s.a.point, 2);
  // the values of point 4 are not passed off as those of point 2
  EXPECT_EQ(s.a.centi, gm::kHistoryMissing);
  EXPECT_EQ(s.a.riseCenti, gm::kHistoryMissing);
  gm::NotifyEvent e = {};
  e.reason = s.a.reason;
  e.point = s.a.point;
  e.centi = s.a.centi;
  e.riseCenti = s.a.riseCenti;
  char text[256];
  gm::notifyText(s.cfg(), e, text, sizeof(text));
  EXPECT_NE(std::string(text).find("punktu 2 trwa, ale brak"),
            std::string::npos)
      << text;
  // 2 reads again but has no comparison: its own temperature is shown
  m.readings[1].status = gm::ReadStatus::Ok;
  m.epoch = 0;
  gm::alarmEvaluate(reads, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_EQ(reads.point, 2);
  EXPECT_EQ(reads.centi, m.readings[1].centi);
  EXPECT_EQ(reads.riseCenti, gm::kHistoryMissing);
  e.centi = reads.centi;
  gm::notifyText(s.cfg(), e, text, sizeof(text));
  EXPECT_NE(std::string(text).find("Teraz 30.0"), std::string::npos) << text;
}
TEST(Alarm, FailedHotPointDoesNotTakeOverAnotherTemperature) {
  gm::Config c = config();
  c.alarmTempCenti = 3000;
  gm::AlarmState a = {};
  gm::HistoryLog h;
  auto m = reading(3100);
  m.count = 2;
  m.readings[1] = m.readings[0];
  m.readings[1].point = 2;
  m.readings[1].centi = 3500;
  gm::alarmEvaluate(a, c, m, h, 3600, kNoHeights);
  ASSERT_EQ(a.point, 2);
  m.readings[1].centi = 2000;
  m.readings[0].status = gm::ReadStatus::CrcError;
  gm::alarmEvaluate(a, c, m, h, 3600, kNoHeights);
  EXPECT_TRUE(a.active);
  EXPECT_EQ(a.point, 1);
  EXPECT_EQ(a.centi, gm::kHistoryMissing);
}
TEST(Alarm, NewHeatingPointIsReportedWhileAFailedOneHoldsTheAlarm) {
  Silo s("alarm-fresh");
  s.run(5 * 24, [](int p, double h) {
    return p == 2 ? 5 + h / 24 * 5 : p == 4 ? 5 + h / 24 * 3 : 5.0;
  });
  ASSERT_EQ(s.a.point, 2);
  s.a.riseMask = 1u << 1;  // 4 has not reached the limit until now
  s.a.count = 0;
  s.a.pendingWindow = 0;
  gm::AlarmState both = s.a;
  gm::MeasureReport m = s.last;
  // 2 still reads: the alarm is known, 4 joins it quietly
  gm::alarmEvaluate(both, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_EQ(both.count, 0);
  m.readings[1].status = gm::ReadStatus::CrcError;
  gm::alarmEvaluate(s.a, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  ASSERT_EQ(s.a.count, 1);
  EXPECT_EQ(s.a.events[0].point, 4);
  EXPECT_TRUE(s.a.pendingWindow);
  gm::alarmEvaluate(s.a, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_EQ(s.a.count, 1);  // once
}
TEST(Alarm, WarmFrontAfterOvercastDaysIsNotHeating) {
  Silo s("alarm-front");
  // two clear days, five overcast ones with small swings, then +8 degC
  s.run(10 * 24, [](int p, double h) {
    if (p < 5) return 5.0;
    const double amp = h < 48 ? 3 : 0.8;
    const double front = 8 * std::min(1.0, std::max(0.0, (h - 168) / 36));
    const double k = p == 5 ? 0.5 : 1;
    return 6 + k * (amp * std::sin(h / 24 * 6.283185) + front);
  });
  EXPECT_FALSE(s.ever);
}
TEST(Alarm, SurfaceLaggingTheAirIsNotHeating) {
  Silo s("alarm-lag");
  s.cfg().alarmRiseH = 72;
  double lag = 6;
  s.run(12 * 24, [&lag](int p, double h) {
    if (p < 5) return 5.0;
    const double front = 9 * std::min(1.0, std::max(0.0, (h - 168) / 48)) -
                         6 * std::min(1.0, std::max(0.0, (h - 230) / 24));
    const double air = 6 + 3 * std::sin(h / 24 * 6.283185) + front;
    if (p == 5) {
      lag += (air - lag) * 0.25 / 15;
      return 0.35 * air + 0.65 * lag;
    }
    return air;
  });
  EXPECT_FALSE(s.ever);
}
TEST(Alarm, MissingComparisonDoesNotEndTheAlarm) {
  Silo s("alarm-nocompare");
  s.run(5 * 24, [](int p, double h) { return p == 2 ? 5 + h / 24 * 5 : 5.0; });
  ASSERT_TRUE(s.a.active);
  gm::MeasureReport m = s.last;
  m.epoch = 0;  // clock lost
  gm::alarmEvaluate(s.a, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_TRUE(s.a.active);
  m.epoch = s.last.epoch + 12 * 3600;  // half a day without data
  gm::alarmEvaluate(s.a, s.cfg(), m, s.log(), Silo::kGap, s.heights());
  EXPECT_TRUE(s.a.active);
  EXPECT_EQ(s.a.count, 1);
}
TEST(Alarm, LowerEndThresholdIsOnlyForTheAlarmingPoint) {
  Silo s("alarm-per-point");
  // 2 heats for two days and stops; 4 drifts by 1.7 degC a day all the time
  s.run(6 * 24, [](int p, double h) {
    return p == 2   ? 5 + std::min(h, 72.0) / 24 * 4
           : p == 4 ? 5 + h / 24 * 1.7
                    : 5.0;
  });
  EXPECT_TRUE(s.ever);
  EXPECT_FALSE(s.a.active);
}
TEST(GrainTrend, PartialDayAndClockStepsGiveNoMean) {
  Silo s("trend-gaps");
  const auto add = [&s](uint32_t t, int16_t v) {
    gm::HistoryRecord r = {};
    r.epoch = Silo::kStart + t;
    for (auto& c : r.centi) c = v;
    ASSERT_TRUE(s.log().append(r, 0));
  };
  for (uint32_t h = 0; h <= 24; ++h) add(h * 3600, h % 2 ? 1000 : 1100);
  gm::DailyMeans mean;
  ASSERT_TRUE(gm::dailyMeans(s.log(), Silo::kStart + 86400, Silo::kGap, &mean));
  EXPECT_NEAR(mean.centi[0], 1050, 5);
  // 19 of 24 hours: the missing ones may have been the warm ones
  ASSERT_TRUE(
      gm::dailyMeans(s.log(), Silo::kStart + 19 * 3600, Silo::kGap, &mean));
  EXPECT_EQ(mean.centi[0], gm::kHistoryMissing);
  add(15 * 3600, 2000);  // the clock went back by nine hours
  EXPECT_FALSE(
      gm::dailyMeans(s.log(), Silo::kStart + 86400, Silo::kGap, &mean));
}
TEST(GrainLevel, RealProbeFirstDay) {
  // First day of the original STW-100 in the maize silo, 2026-12-29/30.
  static const struct {
    uint32_t t;
    int16_t centi[8];
  } kRows[] = {{0, {450, 500, 550, 600, 550, 600, 650, 600}},
               {4488, {450, 500, 550, 600, 550, 600, 650, 600}},
               {5389, {450, 500, 550, 600, 550, 600, 600, 600}},
               {8976, {450, 500, 550, 600, 550, 600, 600, 600}},
               {9876, {450, 500, 550, 600, 550, 600, 600, 550}},
               {9921, {450, 500, 550, 650, 550, 600, 600, 550}},
               {10822, {450, 500, 550, 600, 550, 550, 600, 550}},
               {10823, {450, 500, 550, 600, 550, 550, 600, 550}},
               {11723, {450, 500, 550, 600, 550, 600, 600, 550}},
               {12623, {450, 500, 550, 650, 550, 600, 600, 550}},
               {13515, {450, 500, 550, 650, 550, 600, 600, 600}},
               {14416, {450, 500, 550, 600, 550, 600, 600, 600}},
               {15317, {450, 500, 550, 600, 550, 600, 600, 600}},
               {16217, {450, 500, 550, 650, 550, 600, 600, 600}},
               {17104, {450, 500, 550, 650, 550, 600, 600, 600}},
               {18004, {450, 500, 550, 600, 550, 600, 600, 600}},
               {21591, {450, 500, 550, 600, 550, 600, 600, 600}},
               {22491, {450, 500, 550, 650, 550, 600, 600, 600}},
               {25178, {450, 500, 550, 650, 550, 600, 600, 600}},
               {26079, {450, 500, 550, 650, 550, 600, 600, 550}},
               {26979, {450, 500, 550, 600, 550, 600, 600, 600}},
               {27866, {450, 500, 550, 650, 550, 600, 600, 600}},
               {29666, {450, 500, 550, 650, 550, 600, 600, 600}},
               {30567, {450, 500, 550, 650, 600, 600, 600, 600}},
               {35046, {450, 500, 550, 650, 600, 600, 600, 600}},
               {35947, {450, 500, 550, 600, 600, 600, 600, 600}},
               {36847, {450, 500, 550, 650, 600, 600, 600, 600}},
               {48516, {450, 500, 550, 650, 600, 600, 600, 600}},
               {50297, {450, 500, 550, 650, 600, 600, 600, 600}},
               {51198, {450, 500, 550, 650, 600, 600, 650, 600}},
               {52098, {450, 500, 550, 650, 600, 650, 650, 650}},
               {54788, {450, 500, 550, 650, 600, 650, 650, 650}},
               {55689, {450, 500, 550, 650, 600, 700, 700, 700}},
               {56575, {450, 500, 550, 650, 600, 700, 700, 700}},
               {56576, {450, 500, 550, 650, 600, 700, 700, 700}},
               {57476, {450, 500, 550, 650, 650, 750, 750, 750}},
               {58377, {450, 500, 550, 650, 650, 850, 850, 900}},
               {59277, {450, 500, 550, 650, 700, 900, 950, 1000}},
               {60163, {450, 500, 550, 650, 700, 900, 900, 950}},
               {61063, {450, 500, 550, 650, 700, 850, 850, 850}},
               {61964, {450, 500, 550, 650, 700, 850, 900, 900}},
               {62864, {450, 500, 550, 650, 700, 900, 950, 950}},
               {63752, {450, 500, 550, 650, 750, 1050, 1100, 1150}},
               {63753, {450, 500, 550, 650, 750, 1050, 1100, 1150}},
               {64653, {450, 500, 550, 650, 800, 1150, 1200, 1200}},
               {65554, {450, 500, 550, 650, 800, 1100, 1150, 1200}},
               {66454, {450, 500, 550, 650, 800, 1000, 1050, 1050}},
               {67342, {450, 500, 550, 650, 750, 900, 950, 950}},
               {68243, {450, 500, 550, 650, 750, 900, 950, 950}},
               {69144, {450, 500, 550, 650, 750, 900, 900, 950}},
               {70044, {450, 500, 550, 650, 750, 900, 950, 950}},
               {70927, {450, 500, 550, 650, 750, 950, 950, 1000}},
               {70928, {450, 500, 550, 650, 750, 950, 950, 1000}},
               {71828, {450, 500, 550, 650, 800, 1000, 1050, 1050}},
               {72727, {450, 500, 550, 650, 800, 1000, 1050, 1050}},
               {73628, {450, 500, 550, 650, 800, 1050, 1100, 1150}},
               {74516, {450, 500, 550, 650, 850, 1150, 1200, 1250}},
               {75416, {450, 500, 550, 650, 850, 1200, 1250, 1300}},
               {76317, {450, 500, 550, 650, 900, 1200, 1250, 1250}},
               {77217, {450, 500, 550, 650, 850, 1100, 1150, 1150}},
               {78106, {450, 500, 550, 650, 850, 1050, 1100, 1100}},
               {79006, {450, 500, 550, 650, 850, 1000, 1000, 1000}},
               {79907, {450, 500, 550, 650, 800, 950, 950, 950}},
               {80807, {450, 500, 550, 650, 800, 900, 900, 850}},
               {81692, {450, 500, 550, 650, 800, 800, 800, 800}},
               {81693, {450, 500, 550, 650, 800, 800, 800, 800}},
               {82593, {450, 500, 550, 650, 750, 750, 750, 700}},
               {83493, {450, 500, 550, 650, 750, 700, 700, 700}},
               {84394, {450, 500, 550, 650, 700, 650, 650, 650}},
               {85282, {450, 500, 550, 650, 700, 650, 650, 600}},
               {86183, {450, 500, 550, 650, 700, 600, 600, 600}},
               {87084, {450, 500, 550, 650, 650, 600, 600, 600}},
               {87984, {450, 500, 550, 650, 650, 600, 600, 600}}};
  Silo s("grain-real");
  uint32_t end = 0;
  for (const auto& row : kRows) {
    gm::HistoryRecord r = {};
    r.epoch = end = Silo::kStart + row.t;
    std::memcpy(r.centi, row.centi, sizeof(r.centi));
    ASSERT_TRUE(s.log().append(r, 0));
  }
  gm::GrainLevel level;
  ASSERT_TRUE(gm::grainLevel(s.log(), end, Silo::kGap, s.heights(), &level));
  EXPECT_EQ(level.top, 8);
  EXPECT_EQ(level.exposed, 0xF0);  // 5 at the surface, 6-8 in the air
  // two steady days later the last known level still counts
  gm::HistoryRecord r = {};
  for (int q = 1; q <= 24; ++q) {
    r.epoch = end + static_cast<uint32_t>(q) * 7200;
    for (auto& c : r.centi) c = static_cast<int16_t>(600 + q % 2 * 50);
    ASSERT_TRUE(s.log().append(r, 0));
  }
  ASSERT_TRUE(
      gm::grainLevel(s.log(), r.epoch, Silo::kGap, s.heights(), &level));
  EXPECT_EQ(level.exposed, 0xF0);
}
TEST(Alarm, RepeatIntervalAndZero) {
  auto c = config();
  gm::AlarmState a = {};
  a.active = 1;
  a.hasWindow = 1;
  a.lastWindowMonoS = 100;
  EXPECT_FALSE(gm::alarmWindowDue(a, c, 10899));
  EXPECT_TRUE(gm::alarmWindowDue(a, c, 10900));
  c.alarmRepeatMin = 0;
  EXPECT_FALSE(gm::alarmWindowDue(a, c, 100000));
  a.pendingWindow = 1;
  EXPECT_TRUE(gm::alarmWindowDue(a, c, 100000));
}
TEST(Alarm, QueueDropsOldestAndSurvivesSeal) {
  gm::RetainedState s;
  s.init();
  for (unsigned i = 0; i < gm::kNotifySlots + 3; ++i) {
    gm::NotifyEvent e = {};
    e.epoch = i;
    gm::alarmEnqueue(s.alarm, e);
  }
  EXPECT_EQ(s.alarm.count, gm::kNotifySlots);
  EXPECT_EQ(s.alarm.events[0].epoch, 3u);
  EXPECT_EQ(s.alarm.dropped, 3u);
  s.seal();
  EXPECT_TRUE(s.valid());
}
TEST(Alarm, CriticalDefersImmediateWindowUntilRecovery) {
  TestDevice t("alarm-critical");
  ASSERT_TRUE(t.started);
  t.dev->app().mapAuto();
  apply(
      t,
      "alarm_temp_c=30&alarm_repeat_min=1&notify_ntfy_url=mock://notify/test");
  t.dev->probe().setTemperature(1, 40);
  char msg[128];
  ASSERT_TRUE(t.dev->platformAction(
      "sim", gm::Form("action=battery&value=3200", 25), msg, sizeof(msg)));
  t.dev->tick();
  EXPECT_TRUE(t.dev->app().state().alarm.active);
  EXPECT_TRUE(t.dev->app().state().alarm.pendingWindow);
  EXPECT_EQ(t.dev->network().connectCount(), 0u);
  ASSERT_TRUE(t.dev->platformAction(
      "sim", gm::Form("action=battery&value=3800", 25), msg, sizeof(msg)));
  t.dev->tick();
  EXPECT_GT(t.dev->network().connectCount(), 0u);
  EXPECT_FALSE(t.dev->app().state().alarm.pendingWindow);
}
TEST(Alarm, ConfigValidationPersistenceAndSecret) {
  TestDevice t("alarm-config");
  ASSERT_TRUE(t.started);
  apply(t,
        "alarm_temp_c=35.25&alarm_rise_c=2.50&alarm_rise_h=72&alarm_repeat_min="
        "1440&notify_ntfy_url=mock://notify/"
        "topic&notify_tg_token=12345%3Asecret_bot&notify_tg_chat=-42");
  const auto& c = t.dev->app().config();
  EXPECT_EQ(c.alarmTempCenti, 3525u);
  char json[4096];
  gm::JsonWriter w(json, sizeof(json));
  gm::configWriteJson(w, c);
  EXPECT_EQ(std::string(json).find("secret_bot"), std::string::npos);
  EXPECT_NE(std::string(json).find("\"notify_tg_token_set\":true"),
            std::string::npos);
  for (const char* field :
       {"alarm_temp_c=80.01", "alarm_temp_c=-1", "alarm_rise_c=20.01",
        "alarm_rise_h=0", "alarm_rise_h=73", "alarm_repeat_min=1441",
        "notify_ntfy_url=https://ntfy.sh",
        "notify_ntfy_url=https://ntfy.sh/a/b", "notify_tg_token=bad/token"}) {
    char err[128];
    EXPECT_FALSE(t.dev->app().applyConfig(gm::Form(field, std::strlen(field)),
                                          err, sizeof(err)))
        << field;
  }
  t.dev->restart("test");
  EXPECT_EQ(t.dev->app().config().alarmTempCenti, 3525u);
  EXPECT_EQ(t.dev->app().config().alarmRepeatMin, 1440u);
}

TEST(Alarm, FailedNotificationWaitsAndBatteryIsLimitedDaily) {
  TestDevice t("alarm-retry");
  ASSERT_TRUE(t.started);
  t.dev->app().mapAuto();
  apply(
      t,
      "notify_ntfy_url=mock://notify/silo&alarm_temp_c=30&alarm_repeat_min=1");
  t.dev->probe().setTemperature(1, 40);
  t.dev->http().setLostResponse(true);
  t.dev->tick();
  EXPECT_EQ(t.dev->app().state().alarm.count, 1);
  t.dev->http().setLostResponse(false);
  t.dev->app().upload();
  EXPECT_EQ(t.dev->app().state().alarm.count, 0);
  auto& a = t.dev->app().state().alarm;
  gm::NotifyEvent e = {};
  e.type = gm::NotifyBattery;
  e.centi = 3400;
  gm::alarmEnqueue(a, e);
  t.dev->app().upload();
  EXPECT_EQ(a.count, 0);
  gm::alarmEnqueue(a, e);
  t.dev->app().upload();
  EXPECT_EQ(a.count, 1);
  t.dev->clock().advanceMs(86400000);
  t.dev->app().upload();
  EXPECT_EQ(a.count, 0);
}

TEST(Alarm, RepeatedWindowsPreserveRegularSchedule) {
  TestDevice t("alarm-repeat");
  ASSERT_TRUE(t.started);
  t.dev->app().mapAuto();
  apply(
      t,
      "notify_ntfy_url=mock://notify/silo&alarm_temp_c=30&alarm_repeat_min=1");
  t.dev->probe().setTemperature(1, 40);
  t.dev->tick();
  const auto connections = t.dev->network().connectCount();
  EXPECT_FALSE(t.dev->app().state().hasUploadAttempt);
  t.dev->tick();
  EXPECT_EQ(t.dev->network().connectCount(), connections);
  t.dev->clock().advanceMs(60000);
  t.dev->tick();
  EXPECT_EQ(t.dev->network().connectCount(), connections + 1);
  EXPECT_FALSE(t.dev->app().state().hasUploadAttempt);
}

TEST(Alarm, ImmediateMockUploadContainsAlarmAndRecoveryNotification) {
  TestDevice t("alarm-flow");
  ASSERT_TRUE(t.started);
  t.dev->app().mapAuto();
  apply(
      t,
      "alarm_temp_c=30&alarm_repeat_min=0&notify_ntfy_url=mock://notify/silo");
  t.dev->probe().setTemperature(1, 40);
  t.dev->tick();
  const auto entries = t.dev->mock().entries(1000001);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_NE(entries[0].values.at("status").find("alarm=temp"),
            std::string::npos);
  char json[16384];
  gm::JsonWriter w(json, sizeof(json));
  t.dev->app().writeDiag(w);
  ASSERT_TRUE(w.ok());
  EXPECT_NE(std::string(json).find("alarm temperatury"), std::string::npos);
  EXPECT_NE(std::string(json).find("\"topic\":\"silo\""), std::string::npos);
  t.dev->probe().setTemperature(1, 28);
  t.dev->clock().advanceMs(900000);
  t.dev->tick();
  EXPECT_FALSE(t.dev->app().state().alarm.active);
  t.dev->app().upload();
  gm::JsonWriter recovered(json, sizeof(json));
  t.dev->app().writeDiag(recovered);
  ASSERT_TRUE(recovered.ok());
  EXPECT_NE(std::string(json).find("alarm ustąpił"), std::string::npos);
}
TEST(Alarm, SilenceMessageAloneOpensWindows) {
  gm::Config c = config();
  c.channelId = 0;
  c.writeKey[0] = 0;
  gm::RetainedState s;
  s.init();
  s.hasMeasured = 1;
  const auto due = [&] {
    return gm::schedulePlan(s, c, 100000, gm::PowerMode::Normal).uploadDue;
  };
  EXPECT_FALSE(due());
  std::strcpy(c.notifyNtfyUrl, "https://ntfy.sh/silo");
  EXPECT_TRUE(due());
  c.alarmSilentH = 0;
  EXPECT_FALSE(due());
  s.silentQuarter = 7;  // still waiting on the server: to be cancelled
  EXPECT_TRUE(due());
}
TEST(Alarm, SilenceMessageIsPostponedReportedAndCancelled) {
  TestDevice t("alarm-silent");
  ASSERT_TRUE(t.started);
  t.dev->app().mapAuto();
  apply(t,
        "notify_ntfy_url=mock://notify/silo&alarm_silent_h=12&measure_s=900&"
        "upload_s=3600");
  const auto count = [&t](const char* what) {
    char json[16384];
    gm::JsonWriter w(json, sizeof(json));
    w.beginObject();
    t.dev->http().writeNotifyJson(w);
    w.endObject();
    EXPECT_TRUE(w.ok());
    const std::string text(json);
    int n = 0;
    for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; ++at)
      ++n;
    return n;
  };
  const auto hours = [&t](int n) {
    for (int i = 0; i < n; ++i) {
      t.dev->clock().advanceMs(3600000);
      t.dev->app().upload();
    }
  };
  t.dev->app().upload();
  EXPECT_EQ(count("brak kontaktu"), 1);
  hours(5);
  EXPECT_EQ(count("brak kontaktu"), 1);  // not in every window
  hours(1);
  EXPECT_EQ(count("brak kontaktu"), 2);
  // a lost reply: tried again in the next window
  hours(5);
  t.dev->http().setLostResponse(true);
  hours(1);
  const int lost = count("brak kontaktu");
  t.dev->http().setLostResponse(false);
  hours(1);
  EXPECT_EQ(count("brak kontaktu"), lost + 1);
  EXPECT_EQ(count("znów ma kontakt"), 0);
  // silent for longer than announced: the message has arrived meanwhile
  t.dev->clock().advanceMs(13 * 3600000);
  t.dev->app().upload();
  EXPECT_EQ(count("znów ma kontakt"), 1);
  // 45.5 days: more than 2^16 minutes
  t.dev->clock().advanceMs(1093ull * 3600000);
  t.dev->app().upload();
  EXPECT_EQ(count("znów ma kontakt"), 2);
  // another delay: the waiting message is replaced at once, no recovery
  apply(t, "alarm_silent_h=48");
  EXPECT_TRUE(t.dev->app().state().alarm.pendingWindow);
  t.dev->tick();  // without waiting for upload_s
  EXPECT_EQ(count("2880m"), 1);
  hours(14);
  apply(t, "alarm_silent_h=12");
  hours(1);
  EXPECT_EQ(count("znów ma kontakt"), 2);
  // back just after the delivery
  t.dev->clock().advanceMs((12 * 60 + 5) * 60000);
  t.dev->app().upload();
  EXPECT_EQ(count("znów ma kontakt"), 3);
  apply(t, "alarm_silent_h=0");
  t.dev->tick();
  hours(2);
  EXPECT_EQ(count("cancelled"), 1);
  EXPECT_EQ(t.dev->app().state().silentQuarter, 0);
}
