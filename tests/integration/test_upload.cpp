// SPDX-License-Identifier: MIT
// Buffering and reporting through the shared application logic with the
// simulated probe, network and ThingSpeak stand-in (manual clock).
#include <gtest/gtest.h>

#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "support/test_device.h"

namespace {
const uint32_t kMain = 1000001;  // simulator's provisioned channel

void setup(TestDevice& t) {
  ASSERT_TRUE(t.started);
  std::lock_guard<std::mutex> lock(t.dev->mutex());
  ASSERT_EQ(t.dev->app().mapAuto(), 8u);
}

std::set<std::string> uniqueTimestamps(
    const std::vector<gmpc::MockThingSpeak::Entry>& e) {
  std::set<std::string> s;
  for (const auto& x : e) s.insert(x.createdAt);
  return s;
}
}  // namespace

TEST(Upload, HourlyBatchOfFourSamples) {
  TestDevice t("hourly");
  setup(t);
  t.runFor(3600);
  const auto entries = t.dev->mock().entries(kMain);
  EXPECT_EQ(entries.size(), 4u);
  EXPECT_EQ(t.dev->app().state().count, 1u);  // 5th sample at t=3600 waits
  // Diagnostic channel: battery of every measurement in bulk (field1 only)
  // plus one full row (all fields) in the first window.
  const auto diag = t.dev->mock().entries(1000002);
  size_t full = 0, battery = 0;
  for (const auto& e : diag) {
    if (e.values.count("field3")) {
      ++full;
    } else if (e.values.count("field1")) {
      ++battery;
    }
  }
  EXPECT_EQ(full, 1u);
  EXPECT_EQ(battery, 4u);  // measurements before the window
  std::set<std::string> diagTimes;
  for (const auto& e : diag) diagTimes.insert(e.createdAt);
  EXPECT_EQ(diagTimes.size(), diag.size());       // unique created_at
  EXPECT_EQ(t.dev->app().state().battCount, 1u);  // t=3600 waits, like sample 5
  EXPECT_EQ(t.dev->app().state().last.diagResult, gm::DiagSent);
  EXPECT_TRUE(t.dev->app().state().last.ok);
}

TEST(Upload, FailedUploadKeepsSamplesRetryDeliversAll) {
  TestDevice t("retry");
  setup(t);
  t.dev->network().setUp(false);
  t.runFor(2 * 3600);
  const gm::RetainedState& st = t.dev->app().state();
  EXPECT_EQ(t.dev->mock().entries(kMain).size(), 0u);
  EXPECT_GE(st.count, 8u);
  EXPECT_FALSE(st.last.ok);
  EXPECT_GE(st.uploadFailCount, 2u);
  EXPECT_LE(st.uploadFailCount,
            3u);  // once per upload interval, not per sample
  const uint32_t measured = st.nextSeq - 1;

  t.dev->network().setUp(true);
  t.runFor(3600);
  const auto entries = t.dev->mock().entries(kMain);
  // everything measured before + during recovery hour, minus what waits
  EXPECT_EQ(entries.size() + st.count, static_cast<size_t>(st.nextSeq - 1));
  EXPECT_GE(entries.size(), measured);
  EXPECT_EQ(uniqueTimestamps(entries).size(), entries.size());
  EXPECT_TRUE(st.last.ok);
}

TEST(Upload, LostResponseDoesNotDuplicate) {
  TestDevice t("lost");
  setup(t);
  t.dev->http().setLostResponse(true);
  t.runFor(3600);
  // Server stored the 4 entries, device did not get the confirmation.
  EXPECT_EQ(t.dev->mock().entries(kMain).size(), 4u);
  EXPECT_GE(t.dev->app().state().count, 4u);
  EXPECT_FALSE(t.dev->app().state().last.ok);

  t.dev->http().setLostResponse(false);
  t.runFor(3600);
  const auto entries = t.dev->mock().entries(kMain);
  const gm::RetainedState& st = t.dev->app().state();
  EXPECT_EQ(entries.size() + st.count, static_cast<size_t>(st.nextSeq - 1));
  EXPECT_EQ(uniqueTimestamps(entries).size(), entries.size())
      << "duplicate created_at in channel";
}

TEST(Upload, MissingSensorIsNeverSentAsZero) {
  TestDevice t("missing");
  setup(t);
  t.dev->probe().setPresent(2, false);
  t.dev->probe().setTemperature(3, 0.0);  // genuine 0.00 degC
  t.runFor(3600);
  const auto entries = t.dev->mock().entries(kMain);
  ASSERT_EQ(entries.size(), 4u);
  int zeroFields = 0;
  for (const auto& e : entries) {
    EXPECT_EQ(e.values.size(), 8u);  // 7 fields + status
    for (const auto& kv : e.values) {
      if (kv.first != "status" && kv.second == "0.00") ++zeroFields;
    }
    EXPECT_NE(e.values.at("status").find(":missing"), std::string::npos);
  }
  EXPECT_EQ(zeroFields, 4);  // only the genuine 0.00 sensor
}

TEST(Upload, PowerLossReinitialisesBuffer) {
  TestDevice t("power");
  setup(t);
  t.dev->network().setUp(false);
  t.runFor(1800);
  EXPECT_GT(t.dev->app().state().count, 0u);
  char msg[128];
  {
    std::lock_guard<std::mutex> lock(t.dev->mutex());
    const char* body = "action=powerloss";
    ASSERT_TRUE(t.dev->platformAction("sim", gm::Form(body, std::strlen(body)),
                                      msg, sizeof(msg)));
  }
  EXPECT_EQ(t.dev->app().state().count, 0u);
  EXPECT_TRUE(t.dev->app().state().valid());
  // mapping (persistent store) survives the power loss
  EXPECT_EQ(t.dev->app().romMap().size(), 8u);
}

TEST(Upload, NotConfiguredDoesNotTouchNetwork) {
  TestDevice t("unconfigured");
  setup(t);
  gm::Form f("ts_channel=0", 12);
  char err[96];
  {
    std::lock_guard<std::mutex> lock(t.dev->mutex());
    ASSERT_TRUE(t.dev->app().applyConfig(f, err, sizeof(err)));
  }
  t.runFor(2 * 3600);
  EXPECT_EQ(t.dev->network().connectCount(), 0u);
  EXPECT_GE(t.dev->app().state().count, 8u);
}

TEST(Upload, HistoryBackfilledAfterFirstTimeSync) {
  TestDevice t("backfill");
  setup(t);
  t.runFor(2 * 900);  // 3 samples, before the first upload window
  gm::HistoryLog& h = t.dev->app().history();
  gm::HistoryRecord last;
  EXPECT_FALSE(h.last(&last));  // nothing without a clock
  t.runFor(3600);               // first upload window syncs the clock
  std::vector<gm::HistoryRecord> recs;
  ASSERT_TRUE(h.forEach(
      0, 0xFFFFFFFFu,
      [](void* ctx, const gm::HistoryRecord& r) {
        static_cast<std::vector<gm::HistoryRecord>*>(ctx)->push_back(r);
        return true;
      },
      &recs));
  // the measurements taken before the clock was known come first, marked
  // as a restart with reconstructed times; then live ones, in order
  ASSERT_GE(recs.size(), 2u);
  EXPECT_TRUE(recs[0].flags & gm::kHistRestart);
  EXPECT_TRUE(recs[0].flags & gm::kHistReconstructed);
  EXPECT_FALSE(recs.back().flags & gm::kHistReconstructed);
  EXPECT_NE(recs.back().batteryMv, 0);
  for (size_t i = 1; i < recs.size(); ++i)
    EXPECT_GT(recs[i].epoch, recs[i - 1].epoch);
  EXPECT_LE(recs.size(), static_cast<size_t>(t.dev->app().state().nextSeq));
}

TEST(Upload, HttpDateCorrectsClockDrift) {
  TestDevice t("datefix");
  setup(t);
  t.runFor(3600);  // first window: SNTP
  const unsigned sntp = t.dev->network().syncCount();
  EXPECT_EQ(sntp, 1u);
  t.dev->clock().setSkewS(-40);  // RC clock 40 s slow
  EXPECT_NE(t.dev->clock().epoch(), t.dev->clock().trueEpoch());
  t.runFor(3600);  // next window: corrected from the Date header
  EXPECT_EQ(t.dev->network().syncCount(), sntp);  // no extra SNTP
  const int64_t diff = static_cast<int64_t>(t.dev->clock().epoch()) -
                       static_cast<int64_t>(t.dev->clock().trueEpoch());
  EXPECT_LE(diff < 0 ? -diff : diff, 1);
  const gm::RetainedState& st = t.dev->app().state();
  EXPECT_EQ(st.timeSource, 2u);  // HTTP Date
  EXPECT_GE(st.lastClockFixS, 39);
  EXPECT_LE(st.lastClockFixS, 41);
}

TEST(Upload, SntpAgainAfterADayWithoutDate) {
  TestDevice t("nodate");
  setup(t);
  t.dev->http().setClock(nullptr);  // replies without a Date header
  t.runFor(3600);
  EXPECT_EQ(t.dev->network().syncCount(), 1u);
  t.runFor(20 * 3600);
  EXPECT_EQ(t.dev->network().syncCount(), 1u);  // within a day: none
  t.runFor(5 * 3600);
  EXPECT_EQ(t.dev->network().syncCount(), 2u);  // > 24 h: SNTP again
}

TEST(ClockSync, RemoteSessionCanSyncWithoutAnUploadOrRadioDisconnect) {
  TestDevice t("session_clock", 0);
  ASSERT_TRUE(t.started);
  auto& app = t.dev->app();
  EXPECT_FALSE(t.dev->clock().wallValid());
  // No connected station: failure remains visible and is retried.
  EXPECT_FALSE(app.synchronizeTime());
  EXPECT_FALSE(app.state().hasTimeSync);
  char err[100];
  ASSERT_TRUE(t.dev->network().connect(app.config(), 1000, err, sizeof(err)));
  ASSERT_TRUE(app.synchronizeTime());
  EXPECT_TRUE(t.dev->clock().wallValid());
  EXPECT_TRUE(app.state().valid());
  EXPECT_EQ(app.state().timeSource, 1u);
  EXPECT_STREQ(t.dev->network().stateText(), "connected");
  EXPECT_EQ(t.dev->http().postCount(), 0u);
  const unsigned syncs = t.dev->network().syncCount();
  EXPECT_TRUE(app.synchronizeTime());
  EXPECT_EQ(t.dev->network().syncCount(), syncs);
}

TEST(ClockSync, RecoveredClockForcesNextWindowSyncAndCheckpointsMeasurements) {
  TestDevice t("recovered_clock");
  setup(t);
  t.runFor(3600);
  class RecoveredClock : public gm::Clock {
   public:
    explicit RecoveredClock(gmpc::SimClock& clock) : clock_(clock) {}
    uint32_t monoS() override { return clock_.monoS(); }
    uint32_t epoch() override { return clock_.epoch(); }
    bool wallValid() override { return clock_.wallValid(); }
    bool wallRestored() override { return true; }
    bool setEpoch(uint32_t epoch) override { return clock_.setEpoch(epoch); }
    void checkpoint() override { ++checkpoints; }
    unsigned checkpoints = 0;

   private:
    gmpc::SimClock& clock_;
  } clock(t.dev->clock());
  gm::Ports ports = t.dev->app().ports();
  ports.clock = &clock;
  ports.history = nullptr;
  gm::RetainedState state = t.dev->app().state();
  ASSERT_TRUE(state.hasTimeSync);
  gm::GrainMeter recovered(ports, &state, gm::ConfigLimits(),
                           "mock://thingspeak");
  ASSERT_TRUE(recovered.begin());
  EXPECT_FALSE(state.hasTimeSync);
  EXPECT_TRUE(state.valid());  // retry requirement survives another sleep
  const unsigned syncs = t.dev->network().syncCount();
  recovered.measure(true);
  EXPECT_GT(clock.checkpoints, 0u);
  recovered.upload();
  EXPECT_EQ(t.dev->network().syncCount(), syncs + 1);
  EXPECT_TRUE(state.hasTimeSync);
  const unsigned checkpoints = clock.checkpoints;
  char status[20000];
  gm::JsonWriter w(status, sizeof(status));
  recovered.writeDiag(w);
  ASSERT_TRUE(w.ok());
  EXPECT_NE(std::string(status).find("\"restored\":true"), std::string::npos);
  EXPECT_GT(checkpoints, 1u);  // measurement and successful sync
}

TEST(Upload, TalkbackHeartbeatAndDisabledPolling) {
  TestDevice t("talkback_heartbeat", 0);
  ASSERT_TRUE(t.started);
  t.dev->http().queueTalkback("REMOTE 5 0");
  t.dev->tick();
  ASSERT_EQ(t.dev->http().talkbackCount(), 0u);
  const char* form = "talkback_id=3&talkback_key=secret&remote_budget_min=4";
  char err[100];
  ASSERT_TRUE(
      t.dev->app().applyConfig(gm::Form(form, strlen(form)), err, sizeof(err)));
  t.runFor(3600);
  EXPECT_EQ(t.dev->http().talkbackCount(), 1u);
  char status[20000];
  gm::JsonWriter w(status, sizeof(status));
  t.dev->app().writeStatus(w);
  ASSERT_TRUE(w.ok());
  EXPECT_NE(std::string(status).find("\"pending_min\":4"), std::string::npos);
  EXPECT_EQ(std::string(status).find("secret"), std::string::npos);
  t.dev->tick();
  EXPECT_EQ(t.dev->http().talkbackCount(), 1u);
}

namespace {
const uint32_t kDiag = 1000002;

struct DiagRows {
  size_t now = 0;      // complete rows (voltage + device state)
  size_t windows = 0;  // device state of earlier windows
  size_t battery = 0;  // voltage of single measurements
  size_t total = 0;
  std::set<std::string> times;
};

DiagRows diagRows(TestDevice& t) {
  DiagRows r;
  for (const auto& e : t.dev->mock().entries(kDiag)) {
    const bool volts = e.values.count("field1") != 0;
    const bool state = e.values.count("field3") != 0;
    if (state) {
      EXPECT_EQ(e.values.at("field2"), "-58");
      EXPECT_EQ(e.values.at("field3"), "8");
      EXPECT_TRUE(e.values.count("field8"));
    }
    ++(volts && state ? r.now : state ? r.windows : r.battery);
    ++r.total;
    r.times.insert(e.createdAt);
  }
  return r;
}
}  // namespace

// The device state is noted in every window (hourly) but the diagnostic
// channel gets one request per diag_every_h (6 h) with all of it.
TEST(Upload, DiagnosticsCollectedHourlySentEverySixHours) {
  TestDevice t("diag-bulk");
  setup(t);
  t.runFor(3600);
  const DiagRows first = diagRows(t);
  EXPECT_EQ(first.now, 1u);
  t.runFor(5 * 3600);
  EXPECT_EQ(diagRows(t).total, first.total);  // nothing sent in between
  EXPECT_EQ(t.dev->app().state().last.diagResult, gm::DiagNotDue);
  EXPECT_EQ(t.dev->app().state().diagCount, 5u);
  EXPECT_TRUE(t.dev->app().state().last.ok);  // temperatures: every window

  t.runFor(3600);
  const DiagRows r = diagRows(t);
  EXPECT_EQ(r.now, 2u);
  EXPECT_EQ(r.windows, 5u);
  EXPECT_EQ(r.battery, first.battery + 24u);  // every measurement of 6 h
  EXPECT_EQ(r.times.size(), r.total);         // unique created_at
  EXPECT_EQ(t.dev->app().state().diagCount, 0u);
}

TEST(Upload, DiagnosticPointsSurviveFailedWrite) {
  TestDevice t("diag-retry");
  setup(t);
  t.runFor(6 * 3600);
  t.dev->http().setLostResponse(true);
  t.runFor(3600);  // due, stored by the server but not confirmed
  EXPECT_EQ(t.dev->app().state().last.diagResult, gm::DiagFailed);
  EXPECT_EQ(t.dev->app().state().diagCount, 6u);
  EXPECT_GE(t.dev->app().state().battCount, 24u);
  t.dev->http().setLostResponse(false);
  t.runFor(3600);
  EXPECT_EQ(t.dev->app().state().last.diagResult, gm::DiagSent);
  EXPECT_EQ(t.dev->app().state().diagCount, 0u);
  const DiagRows r = diagRows(t);
  EXPECT_EQ(r.times.size(), r.total);
}

// A long diag_every_h must not lose battery points: the buffer holds a day.
TEST(Upload, FullDiagnosticBufferIsSentEarly) {
  TestDevice t("diag-early");
  setup(t);
  {
    std::lock_guard<std::mutex> lock(t.dev->mutex());
    const char* body = "diag_every_h=168";
    char err[96] = "";
    ASSERT_TRUE(t.dev->app().applyConfig(gm::Form(body, std::strlen(body)), err,
                                         sizeof(err)))
        << err;
  }
  t.runFor(49 * 3600);
  const DiagRows r = diagRows(t);
  EXPECT_GE(r.now, 3u);
  EXPECT_LE(r.now, 4u);
  const gm::RetainedState& st = t.dev->app().state();
  // Every measurement is a battery row, a complete row or still waiting.
  EXPECT_GE(r.battery + r.now + st.battCount, st.nextSeq - 1u);
}

// A window without a connection is a point too, with the signal unknown.
TEST(Upload, FailedConnectionLeavesDiagnosticPoint) {
  TestDevice t("diag-offline");
  setup(t);
  t.runFor(3600);
  t.dev->network().setUp(false);
  t.runFor(2 * 3600);
  const gm::RetainedState& st = t.dev->app().state();
  ASSERT_EQ(st.diagCount, 2u);
  EXPECT_EQ(st.diagAt(1).rssi, 0);
  EXPECT_EQ(st.diagAt(1).sensorsFound, 8u);
  EXPECT_EQ(st.diagAt(1).uploadFailures, 2u);
}

// A window in a wake without a measurement does not know the sensors.
TEST(Upload, WindowWithoutMeasurementReportsSensorsUnknown) {
  TestDevice t("diag-nomeasure");
  setup(t);
  t.runFor(3600);
  t.dev->restart("test");
  std::lock_guard<std::mutex> lock(t.dev->mutex());
  t.dev->app().upload();
  const gm::RetainedState& st = t.dev->app().state();
  ASSERT_GE(st.diagCount, 1u);
  EXPECT_EQ(st.diagAt(st.diagCount - 1u).sensorsFound, gm::kSensorsUnknown);
}

// Early sending leaves room for failed windows and for economy mode.
TEST(Upload, EarlyDiagnosticsSurviveFailedWindows) {
  TestDevice t("diag-margin");
  setup(t);
  {
    std::lock_guard<std::mutex> lock(t.dev->mutex());
    const char* body = "diag_every_h=168";
    char err[96] = "";
    ASSERT_TRUE(t.dev->app().applyConfig(gm::Form(body, std::strlen(body)), err,
                                         sizeof(err)))
        << err;
  }
  t.runFor(3600);
  size_t before = diagRows(t).now;
  int hours = 0;
  while (diagRows(t).now == before && hours < 30) {
    t.runFor(3600);
    ++hours;
  }
  // One hourly window is 4 points; at least 16 slots were free.
  EXPECT_LE(hours * 4, gm::kBufferCapacity - 16);
  EXPECT_GE(hours, 12);
}

// The board temperature travels with every battery point, in the same request.
TEST(Upload, BoardTemperatureSentWithDiagnostics) {
  TestDevice t("diag-board-temp");
  setup(t);
  t.runFor(3600);
  size_t rows = 0;
  for (const auto& e : t.dev->mock().entries(kDiag)) {
    if (!e.values.count("field1")) continue;
    ++rows;
    ASSERT_TRUE(e.values.count("field5"));
    EXPECT_DOUBLE_EQ(std::stod(e.values.at("field5")), 20.0);
    if (e.values.count("field3")) {
      // Tells field5 from the buffered samples sent by older firmware.
      EXPECT_NE(e.values.at("status").find(" buf="), std::string::npos);
    }
  }
  EXPECT_GE(rows, 5u);
}
