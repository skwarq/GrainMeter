// SPDX-License-Identifier: MIT
#ifndef GM_RETAINED_STATE_H
#define GM_RETAINED_STATE_H

#include <stddef.h>
#include <stdint.h>

#include "data/alarm_state.h"
#include "data/measurement.h"

#ifndef GM_BUFFER_CAPACITY
// 96 samples = 24 h at the default 15 min interval (~3.5 KiB).
#define GM_BUFFER_CAPACITY 96
#endif

namespace gm {

enum { kBufferCapacity = GM_BUFFER_CAPACITY };

// Battery voltage at a measurement, waiting for the diagnostic channel.
enum { kBoardTempOffset = 10000 };
struct BatteryPoint {
  uint32_t epoch;  // UTC seconds; 0 = clock unknown at capture
  uint32_t monoS;  // monotonic seconds (time reconstruction)
  uint16_t mv;
  // Board temperature [0.01 degC] + kBoardTempOffset, 0 = unknown (also in
  // points stored by firmware that kept this field reserved).
  uint16_t boardTempCode;

  void setBoardTemp(int16_t centi) {
    boardTempCode = centi > -kBoardTempOffset
                        ? static_cast<uint16_t>(centi + kBoardTempOffset)
                        : 0;
  }
  bool boardTemp(int* centi) const {
    *centi = static_cast<int>(boardTempCode) - kBoardTempOffset;
    return boardTempCode != 0;
  }
};

// Device state in one upload window, waiting for the next write to the
// diagnostic channel. 48 points = 2 days of hourly windows.
enum { kDiagCapacity = 48 };
enum { kSensorsUnknown = 255 };  // DiagPoint::sensorsFound: not measured
struct DiagPoint {
  uint32_t epoch;  // UTC seconds; 0 = clock unknown at capture
  uint32_t monoS;  // monotonic seconds (time reconstruction)
  uint32_t dropped;
  uint32_t uploadFailures;
  uint32_t wakeCount;
  int8_t rssi;  // dBm, 0 = unknown
  uint8_t sensorsFound;
  uint8_t sensorErrors;
  uint8_t reserved;
};

// Result of the diagnostic channel write in the last upload window.
enum DiagResult : uint8_t {
  DiagNotDue = 0,         // nothing to send this time
  DiagSent = 1,           // confirmed by ThingSpeak
  DiagFailed = 2,         // request or confirmation failed
  DiagNotConfigured = 3,  // no diagnostic channel / key
};

struct LastUpload {
  uint32_t epoch;  // wall clock of the attempt (0 = unknown)
  uint32_t monoS;
  uint8_t attempted;
  uint8_t ok;          // main channel write confirmed
  uint8_t diagOk;      // diagnostic channel write confirmed (= DiagSent)
  uint8_t diagResult;  // DiagResult
  int16_t httpStatus;  // last HTTP status from main channel, -1 = none
  uint16_t samplesSent;
  uint16_t samplesConfirmed;
  char message[96];  // short human readable outcome (never secrets)
};

// Everything that must survive deep sleep. Plain-old-data so the ESP32 can
// place it in RTC memory (RTC_NOINIT_ATTR) and the PC build can store it in a
// file. Integrity is protected by magic + size + CRC-32; RTC memory after a
// power loss contains garbage and fails validation, so it is re-initialised.
struct RetainedState {
  uint32_t magic;
  uint32_t size;

  // Ring buffer of samples awaiting confirmed upload (oldest first).
  uint16_t head;  // index of oldest sample
  uint16_t count;
  Sample items[kBufferCapacity];

  uint32_t nextSeq;
  uint32_t droppedOverflow;  // oldest samples discarded because full
  uint32_t droppedNoTime;    // samples without a reconstructable time
  uint32_t uploadOkCount;
  uint32_t uploadFailCount;
  uint32_t wakeCount;

  uint8_t hasMeasured;
  uint8_t hasUploadAttempt;
  // Monotonic quarter of an hour (modulo 2^16 = 682 days) when the "device is
  // silent" message was last postponed, 0 = none waits (was reserved, 0).
  uint16_t silentQuarter;
  uint32_t lastMeasureMonoS;
  uint32_t lastUploadAttemptMonoS;

  LastUpload last;

  uint8_t hasDiag;
  uint8_t hasUpdateCheck;
  uint8_t updateResult;  // RemoteUpdateResult (app/grainmeter.h)
  int8_t lastRssi;       // dBm of the last Wi-Fi connection, 0 = unknown
  uint32_t lastDiagMonoS;
  uint32_t lastUpdateCheckMonoS;
  char updateLatest[33];  // version announced by the manifest
  char updateMessage[127];

  AlarmState alarm;

  // Battery voltage of every measurement (also without sensors), sent in
  // bulk to the diagnostic channel (field1) every diag_every_h.
  // Wall clock: last successful sync (SNTP or HTTP Date) and correction.
  uint8_t hasTimeSync;
  uint8_t timeSource;     // 1 SNTP, 2 HTTP Date
  int16_t lastClockFixS;  // last Date correction applied (clamped)
  uint32_t lastTimeSyncMonoS;

  // Charging guess from the battery voltage trend and the frost warning
  // (LiPo must not be charged below 0 °C; the board cannot stop it).
  uint16_t prevBattMv;  // previous measurement, 0 = none
  uint32_t prevBattMonoS;
  int16_t boardTempCenti;  // chip temperature at the last measurement
  uint8_t hasBoardTemp;
  uint8_t charging;
  uint8_t frostCharging;
  uint8_t reserved2[3];

  uint16_t battHead;
  uint16_t battCount;
  BatteryPoint batt[kBufferCapacity];

  // Device state in every upload window, sent in bulk to the diagnostic
  // channel together with the battery points, every diag_every_h.
  uint16_t diagHead;
  uint16_t diagCount;
  DiagPoint diag[kDiagCapacity];

  // Remote usage: UTC day when known, otherwise a rolling monotonic day.
  uint32_t remoteUsedS;
  uint32_t remoteDay;
  uint32_t remoteWindowMonoS;
  uint8_t remoteBudgetStarted;
  uint8_t remoteBudgetUtc;
  uint8_t remoteReserved[2];

  uint32_t crc;

  // --- helpers (no virtuals: must stay POD-compatible) ---
  void init();
  bool valid() const;  // magic, size, indices and CRC
  void seal();         // recompute CRC after modification

  const Sample& at(size_t i) const {
    return items[(head + i) % kBufferCapacity];
  }
  Sample& at(size_t i) { return items[(head + i) % kBufferCapacity]; }
  // Appends; when full the oldest sample is dropped (droppedOverflow++).
  // Assigns seq. Returns pointer to the stored sample.
  Sample* push(const Sample& s);
  // Removes all samples with seq <= lastSeq from the front.
  size_t removeUpTo(uint32_t lastSeq);
  // Removes the sample at logical index i (used for time-less samples).
  void removeAt(size_t i);

  BatteryPoint& battAt(size_t i) {
    return batt[(battHead + i) % kBufferCapacity];
  }
  const BatteryPoint& battAt(size_t i) const {
    return batt[(battHead + i) % kBufferCapacity];
  }
  // Appends; when full the oldest point is dropped.
  void battPush(const BatteryPoint& p);
  // Removes the n oldest points.
  void battRemoveFront(size_t n);

  DiagPoint& diagAt(size_t i) { return diag[(diagHead + i) % kDiagCapacity]; }
  const DiagPoint& diagAt(size_t i) const {
    return diag[(diagHead + i) % kDiagCapacity];
  }
  // Appends; when full the oldest point is dropped.
  void diagPush(const DiagPoint& p);
  void diagClear();
};

static const uint32_t kRetainedMagic = 0x474D5232u;  // "GMR2" (layout v2)

}  // namespace gm

#endif
