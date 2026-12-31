// SPDX-License-Identifier: MIT
#include "sim/sim_network.h"

#include <httplib.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "util/http_date.h"

namespace gmpc {

bool SimNetwork::connect(const gm::Config& cfg, uint32_t timeoutMs, char* err,
                         size_t errCap) {
  ++connects_;
  if (cfg.wifiSsid[0] == '\0') {
    std::snprintf(err, errCap, "Wi-Fi SSID not configured");
    return false;
  }
  if (!up_) {
    clock_.sleepMs(timeoutMs);  // a real attempt burns the whole timeout
    std::snprintf(err, errCap, "AP '%.32s' not found (simulated outage)",
                  cfg.wifiSsid);
    return false;
  }
  if (std::strcmp(cfg.wifiSsid, "Neighbour") == 0) {
    clock_.sleepMs(3000);
    std::snprintf(err, errCap, "wrong Wi-Fi password for 'Neighbour'");
    connected_ = false;
    return false;
  }
  clock_.sleepMs(1500);  // association + DHCP
  connected_ = true;
  return true;
}

int SimNetwork::scan(gm::WifiNetwork* out, int max) {
  static const gm::WifiNetwork kNets[] = {
      {"SimulatedWiFi", -58, 6, true},
      {"Neighbour", -71, 1, true},
      {"", -60, 11, true},
      {"SimulatedWiFi", -80, 6, true},
      {"Silo-Open", -66, 11, false},
  };
  int n = 0;
  for (const gm::WifiNetwork& w : kNets) {
    if (n >= max) break;
    out[n++] = w;
  }
  clock_.sleepMs(2000);
  return n;
}

bool SimNetwork::syncTime(uint32_t timeoutMs) {
  if (!connected_) {
    return false;
  }
  (void)timeoutMs;
  ++syncs_;
  clock_.sleepMs(300);
  clock_.setSynced(true);
  clock_.setEpoch(clock_.trueEpoch());  // SNTP removes any drift
  return true;
}

const char* SimNetwork::stateText() {
  if (!up_) {
    return connected_ ? "connected" : "off (outage simulated)";
  }
  return connected_ ? "connected" : "off";
}

std::string PcHttpClient::lastUrl() { return lastUrl_; }
void PcHttpClient::writeNotifyJson(gm::JsonWriter& w) {
  w.key("notifications").beginArray();
  for (const auto& message : notifications_) w.raw(message.c_str());
  w.endArray();
}

namespace {

// Splits "scheme://host[:port]/path". http:// always, https:// only in a
// GM_PC_TLS build (OpenSSL, certificate + hostname verification on).
bool networkUrl(const char* url, std::string* origin, std::string* path,
                gm::HttpResult* res) {
  const bool http = std::strncmp(url, "http://", 7) == 0;
  const bool https = std::strncmp(url, "https://", 8) == 0;
#if !defined(GM_PC_TLS)
  if (https) {
    std::snprintf(res->error, sizeof(res->error),
                  "https needs a TLS build: cmake -DGM_PC_TLS=ON");
    return false;
  }
#endif
  if (!http && !https) {
    std::snprintf(res->error, sizeof(res->error),
                  "URL scheme not supported on PC");
    return false;
  }
  const char* p = std::strchr(url + (https ? 8 : 7), '/');
  *origin = std::string(
      url, p != nullptr ? static_cast<size_t>(p - url) : std::strlen(url));
  *path = p != nullptr ? p : "/";
  return true;
}

void configureClient(httplib::Client& cli, uint32_t timeoutMs) {
  const time_t secs = static_cast<time_t>(timeoutMs / 1000u);
  cli.set_connection_timeout(secs, 0);
  cli.set_read_timeout(secs, 0);
  cli.set_write_timeout(secs, 0);
  cli.set_follow_location(true);  // release downloads redirect
#if defined(GM_PC_TLS)
  cli.enable_server_certificate_verification(true);
  cli.enable_server_hostname_verification(true);
#endif
}

}  // namespace

bool pcTlsEnabled() {
#if defined(GM_PC_TLS)
  return true;
#else
  return false;
#endif
}

gm::HttpResult PcHttpClient::postJson(const char* url, const char* body,
                                      size_t len, uint32_t timeoutMs,
                                      char* resp, size_t respCap) {
  gm::HttpResult res;
  res.transportOk = false;
  res.status = -1;
  res.error[0] = '\0';
  res.serverEpoch = 0;
  ++posts_;
  lastUrl_ = std::strncmp(url, "https://api.telegram.org/bot", 28) == 0
                 ? "https://api.telegram.org/[redacted]"
                 : url;
  std::string reply;
  int status = -1;

  if (std::strncmp(url, "mock://talkback/", 16) == 0) {
    ++talkbackCalls_;
    status = 200;
    if (!talkbackCommands_.empty()) {
      char json[1024];
      gm::JsonWriter w(json, sizeof(json));
      w.beginObject()
          .kv("command_string", talkbackCommands_.front().c_str())
          .endObject();
      reply = json;
      talkbackCommands_.pop_front();
    }
  } else if (std::strncmp(url, "mock://notify", 13) == 0 &&
             (url[13] == '/' || url[13] == 0)) {
    if (notifications_.size() == 12) notifications_.pop_front();
    notifications_.push_back(std::string(body, len));
    status = 200;
    reply = "{\"ok\":true}";
  } else if (std::strncmp(url, "mock://", 7) == 0) {
    const char* path = std::strchr(url + 7, '/');
    status = mock_.handle(path != nullptr ? path : "/", std::string(body, len),
                          &reply);
    if (clock_ != nullptr) {
      res.serverEpoch = clock_->trueEpoch();  // like ThingSpeak's Date header
    }
  } else {
    std::string origin, path;
    if (!networkUrl(url, &origin, &path, &res)) {
      return res;
    }
    httplib::Client cli(origin);
    configureClient(cli, timeoutMs);
    auto r = cli.Post(path, body, len, "application/json");
    if (!r) {
      std::snprintf(res.error, sizeof(res.error), "%s",
                    httplib::to_string(r.error()).c_str());
      return res;
    }
    status = r->status;
    reply = r->body;
    gm::parseHttpDate(r->get_header_value("Date").c_str(), &res.serverEpoch);
  }

  if (lostResponse_) {
    std::snprintf(res.error, sizeof(res.error),
                  "connection reset before response (simulated)");
    return res;  // the server DID store the data
  }
  res.transportOk = true;
  res.status = status;
  if (respCap > 0) {
    std::snprintf(resp, respCap, "%s", reply.c_str());
  }
  return res;
}

static gm::HttpResult emptyResult() {
  gm::HttpResult res;
  res.transportOk = false;
  res.status = -1;
  res.error[0] = '\0';
  res.serverEpoch = 0;
  return res;
}

bool PcHttpClient::readUpdateFile(const char* url, std::string* out,
                                  gm::HttpResult* res) {
  const char* name = url + std::strlen("mock://updates/");
  if (std::strstr(name, "..") != nullptr || name[0] == '\0') {
    res->transportOk = true;
    res->status = 400;
    return false;
  }
  std::ifstream in(updatesDir_ + "/" + name, std::ios::binary);
  res->transportOk = true;
  if (!in) {
    res->status = 404;
    return false;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  *out = ss.str();
  res->status = 200;
  return true;
}

gm::HttpResult PcHttpClient::get(const char* url, uint32_t timeoutMs,
                                 char* resp, size_t respCap) {
  gm::HttpResult res = emptyResult();
  std::string body;
  if (std::strncmp(url, "mock://updates/", 15) == 0) {
    readUpdateFile(url, &body, &res);
  } else if (std::strncmp(url, "mock://notify/", 14) == 0) {
    // ntfy cancels a waiting message with GET /<topic>/<sequence>/delete
    if (notifications_.size() == 12) notifications_.pop_front();
    notifications_.push_back("{\"cancelled\":\"" + std::string(url + 14) +
                             "\"}");
    res.transportOk = true;
    res.status = 200;
  } else {
    std::string origin, path;
    if (!networkUrl(url, &origin, &path, &res)) {
      return res;
    }
    httplib::Client cli(origin);
    configureClient(cli, timeoutMs);
    auto r = cli.Get(path);
    if (!r) {
      std::snprintf(res.error, sizeof(res.error), "%s",
                    httplib::to_string(r.error()).c_str());
      return res;
    }
    res.transportOk = true;
    res.status = r->status;
    body = r->body;
  }
  if (respCap > 0) {
    const size_t n = body.size() < respCap - 1 ? body.size() : respCap - 1;
    std::memcpy(resp, body.data(), n);
    resp[n] = '\0';
  }
  return res;
}

gm::HttpResult PcHttpClient::download(const char* url, uint32_t timeoutMs,
                                      gm::DownloadSink& sink) {
  gm::HttpResult res = emptyResult();
  if (std::strncmp(url, "mock://updates/", 15) == 0) {
    std::string body;
    if (!readUpdateFile(url, &body, &res)) {
      return res;
    }
    if (!sink.begin(body.size())) {
      return res;
    }
    const uint8_t* p = reinterpret_cast<const uint8_t*>(body.data());
    for (size_t off = 0; off < body.size(); off += 4096) {
      const size_t n = body.size() - off < 4096 ? body.size() - off : 4096;
      if (!sink.data(p + off, n)) {
        break;
      }
    }
    return res;
  }
  std::string origin, path;
  if (!networkUrl(url, &origin, &path, &res)) {
    return res;
  }
  httplib::Client cli(origin);
  configureClient(cli, timeoutMs);
  int httpStatus = -1;
  bool begun = false;
  auto r = cli.Get(
      path,
      [&](const httplib::Response& response) {
        httpStatus = response.status;
        if (response.status >= 300 && response.status < 400) {
          return true;  // redirect hop: httplib follows it
        }
        if (response.status != 200) {
          return false;  // nothing reaches the sink
        }
        const std::string len = response.get_header_value("Content-Length");
        begun = sink.begin(
            static_cast<size_t>(std::strtoull(len.c_str(), nullptr, 10)));
        return begun;
      },
      [&](const char* data, size_t n) {
        // bodies of redirect responses are ignored
        return !begun || sink.data(reinterpret_cast<const uint8_t*>(data), n);
      });
  if (!r) {
    if (httpStatus > 0) {  // stopped by us (HTTP error or sink refused)
      res.transportOk = true;
      res.status = httpStatus;
      return res;
    }
    std::snprintf(res.error, sizeof(res.error), "%s",
                  httplib::to_string(r.error()).c_str());
    return res;
  }
  res.transportOk = true;
  res.status = r->status;
  return res;
}

}  // namespace gmpc
