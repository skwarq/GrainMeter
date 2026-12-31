// SPDX-License-Identifier: MIT
#ifndef GM_CONFIG_H
#define GM_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "data/rommap.h"
#include "util/form.h"
#include "util/json.h"

namespace gm {

// Persistent key/value storage. ESP32: NVS namespace "grainmeter".
// PC: local text file (default ./grainmeter-pc.conf, never in the repo).
class KeyValueStore {
 public:
  virtual ~KeyValueStore() {}
  virtual bool get(const char* key, char* out,
                   size_t cap) = 0;  // false if absent
  virtual bool set(const char* key, const char* value) = 0;
  virtual bool commit() = 0;
};

struct Config {
  char deviceName[32];
  char wifiSsid[33];
  char wifiPass[65];       // secret
  char reportUrl[96];      // base URL, e.g. https://api.thingspeak.com
  uint32_t channelId;      // main channel: 8 temperatures
  char writeKey[33];       // secret
  uint32_t diagChannelId;  // diagnostic channel (battery, RSSI, ...)
  char diagWriteKey[33];   // secret
  uint32_t measureIntervalS;
  uint32_t uploadIntervalS;
  char servicePassword[65];  // secret: SoftAP WPA2 + portal write access

  // Diagnostic channel only every N hours (0 = with every upload).
  uint32_t diagEveryH;
  // Battery protection thresholds in mV (0 = disabled), see powerModeFor().
  uint32_t battLowMv;
  uint32_t battCritMv;
  uint32_t battCapacityMah;
  // Remote update manifest (https://..., empty = off), checked every N h.
  char updateUrl[160];
  uint32_t updateCheckH;
  // Static IPv4 for the station (empty = DHCP): shortens the Wi-Fi window.
  char staticIp[16];
  char gateway[16];
  char netmask[16];
  char dns[16];
  // Remote logs: UDP while Wi-Fi is up, MQTT only during a remote session.
  // logHost empty = broadcast on the local network.
  uint32_t logUdp;    // legacy key: 0 off, 1 on (both destinations)
  uint32_t logDest;   // 0 UDP, 1 MQTT; API/form: "udp" / "mqtt"
  uint32_t logLevel;  // 1 error, 2 warning, 3 info, 4 debug
  char logHost[16];
  uint32_t logPort;
  // LAN console: in every upload window announce "hello" over UDP and wait
  // briefly for the PC script (tools/lan_console.py); while it stays
  // connected the device does not sleep. 0 off, 1 on.
  uint32_t lanWake;
  char remoteUrl[97];
  char remoteUser[65];
  char remotePass[65];  // secret
  char remoteId[25];
  uint32_t talkbackId;
  char talkbackKey[33];  // secret
  uint32_t remoteBudgetMin;
  uint32_t remoteIdleMin;
  // Service mode: SoftAP + captive portal (0 = never, USB/LAN console and
  // the portal over the station link only). With Wi-Fi configured the
  // station is tried first and the SoftAP starts after apDelayS without a
  // connection (0 = at once).
  uint32_t apEnabled;
  uint32_t apDelayS;

  uint32_t alarmTempCenti;
  uint32_t alarmRiseCenti;
  uint32_t alarmRiseH;
  uint32_t alarmRepeatMin;
  uint32_t alarmSilentH;  // ntfy message after so long without contact, 0 = off
  char notifyNtfyUrl[160];
  char notifyTgToken[96];  // secret
  char notifyTgChat[64];

  bool uploadConfigured() const {
    return channelId != 0 && writeKey[0] != '\0' && reportUrl[0] != '\0';
  }
  uint32_t samplesPerUpload() const;
  bool staticIpEnabled() const { return staticIp[0] != '\0'; }
  bool remoteUpdateEnabled() const {
    return updateUrl[0] != '\0' && updateCheckH != 0;
  }
};

// Parses dotted IPv4 "a.b.c.d" into network-order bytes.
bool parseIpv4(const char* s, uint8_t out[4]);

struct ConfigLimits {
  uint32_t minMeasureS;   // ESP32: 60, PC: 5 (accelerated tests)
  bool allowInsecureUrl;  // PC: http:// and mock:// allowed
};

// defaultUpdateUrl: manifest URL used until the user stores another value
// (firmware: CONFIG_GM_DEFAULT_UPDATE_URL, empty = remote update off).
void configDefaults(Config* cfg, const char* defaultReportUrl,
                    const char* defaultUpdateUrl = "");

// Loads config + ROM map; missing keys keep defaults. Returns false if a
// stored value was invalid (it is then ignored and reported via *err).
bool configLoad(KeyValueStore& store, Config* cfg, RomMap* map,
                const char** err);
bool configSave(KeyValueStore& store, const Config& cfg);
bool romMapSave(KeyValueStore& store, const RomMap& map);

// Applies portal/console form fields. Secret fields left empty keep the
// current value. Validates everything first; on failure cfg is untouched and
// err describes the first problem and false is returned.
bool configApplyForm(const Form& form, const ConfigLimits& limits, Config* cfg,
                     char* err, size_t errCap);

// Writes the configuration without secrets (only "*_set" booleans).
void configWriteJson(JsonWriter& w, const Config& cfg);

}  // namespace gm

#endif
