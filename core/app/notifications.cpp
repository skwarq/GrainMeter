// SPDX-License-Identifier: MIT
#include "app/notifications.h"

#include <stdio.h>
#include <string.h>

#include "app/grainmeter.h"
#include "app/scheduler.h"
#include "util/crc.h"
#include "util/log.h"
namespace gm {
static const char* kTag = "notify";
bool notificationsConfigured(const Config& c) {
  return c.notifyNtfyUrl[0] || (c.notifyTgToken[0] && c.notifyTgChat[0]);
}
// Splits https://server/topic; returns the topic or nullptr.
static const char* ntfyTopic(const Config& c, char* origin, size_t cap) {
  if (!c.notifyNtfyUrl[0]) return nullptr;
  const char* scheme = strstr(c.notifyNtfyUrl, "://");
  const char* path = scheme ? strchr(scheme + 3, '/') : nullptr;
  if (!path) return nullptr;
  snprintf(origin, cap, "%.*s", static_cast<int>(path - c.notifyNtfyUrl),
           c.notifyNtfyUrl);
  return path + 1;
}
// Several devices may share a topic: every name has its own message.
static void silentId(const Config& c, char* out, size_t cap) {
  snprintf(
      out, cap, "silent-%08lx",
      static_cast<unsigned long>(crc32(c.deviceName, strlen(c.deviceName))));
}
static void ntfyBody(JsonWriter& w, const Config& c, const char* topic,
                     const char* text, uint32_t delayMin) {
  w.beginObject()
      .kv("topic", topic)
      .kv("title", c.deviceName)
      .kv("message", text)
      .kvu("priority", 4)
      .key("tags")
      .beginArray()
      .str("warning")
      .endArray();
  if (delayMin) {
    char delay[16], id[24];
    snprintf(delay, sizeof(delay), "%lum",
             static_cast<unsigned long>(delayMin));
    silentId(c, id, sizeof(id));
    w.kv("delay", delay).kv("sequence_id", id);
  }
  w.endObject();
}
SilentPlan silentPlan(const Config& c) {
  const uint32_t maxMin = 72 * 60;  // ntfy.sh limit
  // The longest time between two windows (economy mode, and a window opens
  // only at a measurement) plus slack must fit between a refresh and the
  // message, or it would arrive without a reason.
  const uint32_t measure = c.measureIntervalS ? c.measureIntervalS : 1;
  const uint32_t wakes =
      (c.uploadIntervalS * kEconomyUploadFactor + measure - 1) / measure;
  const uint32_t gap = wakes * measure / 60 + 60;
  SilentPlan p = {0, 0};
  if (!c.alarmSilentH || !c.notifyNtfyUrl[0] || gap >= maxMin) return p;
  p.delayMin = c.alarmSilentH * 60;
  if (p.delayMin < 2 * gap) p.delayMin = 2 * gap;
  if (p.delayMin > maxMin) p.delayMin = maxMin;
  // Every refresh costs a TLS handshake: not in every window.
  p.refreshMin = p.delayMin / 2;
  if (p.refreshMin > p.delayMin - gap) p.refreshMin = p.delayMin - gap;
  return p;
}
NotifyResult notifySilentArm(const Config& c, HttpClient& http,
                             const SilentPlan& plan) {
  NotifyResult result = {false, false, -1};
  char url[256], body[768], text[320], resp[128] = "";
  const char* topic = ntfyTopic(c, url, sizeof(url));
  if (!topic || !plan.delayMin) return result;
  snprintf(text, sizeof(text),
           "%s: brak kontaktu z miernikiem od ponad %lu h. Sprawdź baterię i "
           "Wi-Fi. Dopóki milczy, nie ostrzeże o grzaniu się ziarna.",
           c.deviceName,
           static_cast<unsigned long>((plan.delayMin - plan.refreshMin) / 60));
  JsonWriter w(body, sizeof(body));
  ntfyBody(w, c, topic, text, plan.delayMin);
  result.enabled = true;
  if (!w.ok()) return result;
  const HttpResult r = http.postJson(url, body, strlen(body), kHttpTimeoutMs,
                                     resp, sizeof(resp));
  result.status = r.status;
  result.ok = r.transportOk && r.status >= 200 && r.status < 300;
  return result;
}
NotifyResult notifySilentCancel(const Config& c, HttpClient& http) {
  NotifyResult result = {false, false, -1};
  char origin[256], url[320], id[24], resp[128] = "";
  const char* topic = ntfyTopic(c, origin, sizeof(origin));
  if (!topic) return result;
  silentId(c, id, sizeof(id));
  snprintf(url, sizeof(url), "%s/%s/%s/delete", origin, topic, id);
  result.enabled = true;
  const HttpResult r = http.get(url, kHttpTimeoutMs, resp, sizeof(resp));
  result.status = r.status;
  result.ok = r.transportOk && r.status >= 200 && r.status < 300;
  return result;
}
NotifyResult notifySend(const Config& c, HttpClient& http, unsigned channel,
                        const char* text) {
  NotifyResult result = {false, false, -1};
  char url[256], body[1024], resp[128] = "";
  JsonWriter w(body, sizeof(body));
  if (channel == 0) {
    const char* topic = ntfyTopic(c, url, sizeof(url));
    if (!topic) return result;
    ntfyBody(w, c, topic, text, 0);
  } else {
    if (!c.notifyTgToken[0] || !c.notifyTgChat[0]) return result;
    snprintf(url, sizeof(url), "https://api.telegram.org/bot%s/sendMessage",
             c.notifyTgToken);
    w.beginObject().kv("chat_id", c.notifyTgChat).kv("text", text).endObject();
  }
  result.enabled = true;
  if (!w.ok()) return result;
  // Deliberately discard transport error text and response: neither is safe
  // to expose for Telegram requests whose URL contains a credential.
  const HttpResult r = http.postJson(url, body, strlen(body), kHttpTimeoutMs,
                                     resp, sizeof(resp));
  result.status = r.status;
  result.ok = r.transportOk && r.status >= 200 && r.status < 300;
  if (channel == 1) {
    // Telegram can return an API failure in an HTTP response.
    const char* ok = strstr(resp, "\"ok\"");
    if (ok) {
      ok += 4;
      while (*ok == ' ' || *ok == '\n' || *ok == '\r' || *ok == '\t') ++ok;
      if (*ok == ':') {
        ++ok;
        while (*ok == ' ' || *ok == '\n' || *ok == '\r' || *ok == '\t') ++ok;
      }
    }
    result.ok = result.ok && ok && strncmp(ok, "true", 4) == 0;
  }
  memset(url, 0, sizeof(url));
  return result;
}
void notifyText(const Config& c, const NotifyEvent& e, char* out, size_t cap) {
  if (e.type == NotifyFrostCharge) {
    snprintf(out, cap,
             "%s: akumulator ładuje się przy %.1f °C. Ogniwa LiPo nie wolno "
             "ładować poniżej 0 °C – odłącz panel albo przenieś ogniwo w "
             "cieplejsze miejsce.",
             c.deviceName, e.centi / 100.0);
  } else if (e.type == NotifyBattery) {
    snprintf(out, cap, "%s: niska bateria %d mV (%s).", c.deviceName, e.centi,
             e.reason == 2 ? "critical" : "economy");
  } else if (e.type == NotifyClear) {
    snprintf(out, cap, "%s: alarm ustąpił (punkt %u).", c.deviceName, e.point);
  } else if (e.centi == kHistoryMissing) {
    snprintf(out, cap,
             "%s: alarm punktu %u trwa, ale brak z niego danych. Sprawdź "
             "czujnik.",
             c.deviceName, e.point);
  } else if (e.reason == AlarmRise && e.riseCenti == kHistoryMissing) {
    snprintf(out, cap,
             "%s: alarm wzrostu, punkt %u, trwa. Teraz %.1f °C, ale brakuje "
             "danych do porównania dób.",
             c.deviceName, e.point, e.centi / 100.0);
  } else if (e.reason == AlarmRise) {
    const uint32_t hours = c.alarmRiseH < 24 ? 24 : c.alarmRiseH;
    snprintf(out, cap,
             "%s: punkt %u się grzeje. Średnia dobowa wzrosła o %.1f °C w "
             "%lu h, teraz %.1f °C. Możliwe samozagrzewanie ziarna.",
             c.deviceName, e.point, e.riseCenti / 100.0,
             static_cast<unsigned long>(hours), e.centi / 100.0);
  } else {
    snprintf(out, cap, "%s: alarm temperatury, punkt %u, temperatura %.2f °C.",
             c.deviceName, e.point, e.centi / 100.0);
  }
}
void GrainMeter::sendNotifications() {
  AlarmState& a = st_->alarm;
  const uint32_t now = p_.clock->monoS();
  for (size_t i = 0; i < a.count;) {
    NotifyEvent& e = a.events[i];
    const uint8_t bit = static_cast<uint8_t>(1u << e.type);
    const uint32_t interval =
        e.type == NotifyBattery || e.type == NotifyFrostCharge
            ? 86400u
            : cfg_.alarmRepeatMin * 60u;
    if (!e.delivered && (a.deliveredTypes & bit) &&
        now - a.deliveredMonoS[e.type] < interval) {
      ++i;
      continue;
    }
    char text[320];
    notifyText(cfg_, e, text, sizeof(text));
    bool sent = false;
    for (unsigned ch = 0; ch < 2; ++ch) {
      const uint8_t mask = static_cast<uint8_t>(1u << ch);
      if (e.delivered & mask) continue;
      const NotifyResult r = notifySend(cfg_, *p_.http, ch, text);
      if (!r.enabled || r.ok) e.delivered |= mask;
      if (r.enabled && r.ok) sent = true;
    }
    if (sent) {
      a.deliveredTypes |= bit;
      a.deliveredMonoS[e.type] = now;
      a.lastNotifyMonoS = now;
    }
    if (e.delivered == 3) {
      memmove(a.events + i, a.events + i + 1,
              (a.count - i - 1) * sizeof(NotifyEvent));
      --a.count;
    } else
      ++i;
  }
  st_->seal();
}
void GrainMeter::refreshSilentAlarm() {
  uint16_t& mark = st_->silentQuarter;
  const SilentPlan plan = silentPlan(cfg_);
  if (!plan.delayMin) {
    // Switched off: the waiting message must not arrive any more.
    if (mark) {
      const NotifyResult r = notifySilentCancel(cfg_, *p_.http);
      if (!r.enabled || r.ok) mark = 0;
      st_->seal();
    }
    return;
  }
  uint16_t quarter = static_cast<uint16_t>(p_.clock->monoS() / 900);
  if (!quarter) quarter = 1;  // 0 = none waiting
  const uint32_t ageMin = static_cast<uint16_t>(quarter - mark) * 15u;
  // A quarter early rather than a whole window late.
  if (mark && ageMin + 15 < plan.refreshMin) return;
  const bool reported = mark && ageMin + 15 > plan.delayMin;
  if (!notifySilentArm(cfg_, *p_.http, plan).ok) {
    GM_LOGW(kTag, "silence message not postponed; next window");
    return;
  }
  mark = quarter;
  st_->seal();
  if (reported) {
    char text[128];
    snprintf(text, sizeof(text), "%s: miernik znów ma kontakt.",
             cfg_.deviceName);
    notifySend(cfg_, *p_.http, 0, text);
  }
}
void GrainMeter::notifyTest(JsonWriter& w) {
  char err[64], text[128];
  snprintf(text, sizeof(text), "%s: test powiadomienia.", cfg_.deviceName);
  const bool connected =
      p_.net->connect(cfg_, kWifiConnectTimeoutMs, err, sizeof(err));
  const bool ready = connected && (p_.net->syncTime(kTimeSyncTimeoutMs) ||
                                   p_.clock->wallValid());
  w.beginObject();
  for (unsigned ch = 0; ch < 2; ++ch) {
    NotifyResult r = {ch == 0 ? cfg_.notifyNtfyUrl[0] != 0
                              : cfg_.notifyTgToken[0] && cfg_.notifyTgChat[0],
                      false, -1};
    if (ready) r = notifySend(cfg_, *p_.http, ch, text);
    w.key(ch == 0 ? "ntfy" : "telegram")
        .beginObject()
        .kvb("enabled", r.enabled)
        .kvb("ok", r.ok)
        .kv("http_status", static_cast<int64_t>(r.status))
        .endObject();
  }
  w.endObject();
  p_.http->endSession();
  p_.net->disconnect();
}
}  // namespace gm
