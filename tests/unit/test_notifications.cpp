// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "app/notifications.h"
namespace {
class CaptureHttp : public gm::HttpClient {
 public:
  std::string url, body;
  const char* response = "{\"ok\" : true}";
  gm::HttpResult postJson(const char* u, const char* b, size_t n, uint32_t,
                          char* resp, size_t cap) override {
    url = u;
    body.assign(b, n);
    std::snprintf(resp, cap, "%s", response);
    gm::HttpResult r = {};
    r.transportOk = true;
    r.status = 200;
    return r;
  }
  gm::HttpResult get(const char* u, uint32_t, char*, size_t) override {
    url = u;
    gm::HttpResult r = {};
    r.transportOk = true;
    r.status = 200;
    return r;
  }
  gm::HttpResult download(const char*, uint32_t, gm::DownloadSink&) override {
    return {};
  }
};
}  // namespace
TEST(Notifications, NtfyJsonUsesServerOriginAndTopic) {
  gm::Config c;
  gm::configDefaults(&c, "mock://thingspeak");
  std::strcpy(c.notifyNtfyUrl, "https://ntfy.sh/silos");
  CaptureHttp http;
  const auto r = gm::notifySend(c, http, 0, "Alarm \"punkt 1\"");
  EXPECT_TRUE(r.enabled);
  EXPECT_TRUE(r.ok);
  EXPECT_EQ(http.url, "https://ntfy.sh");
  EXPECT_NE(http.body.find("\"topic\":\"silos\""), std::string::npos);
  EXPECT_NE(http.body.find("\"priority\":4"), std::string::npos);
  EXPECT_NE(http.body.find("\\\"punkt 1\\\""), std::string::npos);
}
TEST(Notifications, TelegramPayloadAndApiFailure) {
  gm::Config c;
  gm::configDefaults(&c, "mock://thingspeak");
  std::strcpy(c.notifyTgToken, "123:secret");
  std::strcpy(c.notifyTgChat, "-123");
  CaptureHttp http;
  EXPECT_TRUE(gm::notifySend(c, http, 1, "Test").ok);
  EXPECT_EQ(http.url, "https://api.telegram.org/bot123:secret/sendMessage");
  EXPECT_EQ(http.body, "{\"chat_id\":\"-123\",\"text\":\"Test\"}");
  http.response = "{\"ok\":false}";
  EXPECT_FALSE(gm::notifySend(c, http, 1, "Test").ok);
  c.notifyTgChat[0] = 0;
  EXPECT_FALSE(gm::notifySend(c, http, 1, "Test").enabled);
}
TEST(Notifications, SilenceMessageWaitsOnTheServerAndCanBeCancelled) {
  gm::Config c;
  gm::configDefaults(&c, "mock://thingspeak");
  std::strcpy(c.notifyNtfyUrl, "https://ntfy.sh/silos");
  c.uploadIntervalS = 3600;
  CaptureHttp http;
  const gm::SilentPlan p = gm::silentPlan(c);
  EXPECT_EQ(p.delayMin, 12u * 60);
  EXPECT_EQ(p.refreshMin, 6u * 60);
  EXPECT_TRUE(gm::notifySilentArm(c, http, p).ok);
  EXPECT_EQ(http.url, "https://ntfy.sh");
  EXPECT_NE(http.body.find("\"topic\":\"silos\""), std::string::npos);
  EXPECT_NE(http.body.find("\"delay\":\"720m\""), std::string::npos);
  EXPECT_NE(http.body.find("od ponad 6 h"), std::string::npos) << http.body;
  const size_t at = http.body.find("\"sequence_id\":\"silent-");
  ASSERT_NE(at, std::string::npos);
  const std::string id = http.body.substr(at + 15, 15);
  EXPECT_TRUE(gm::notifySilentCancel(c, http).ok);
  EXPECT_EQ(http.url, "https://ntfy.sh/silos/" + id + "/delete");
  // an ordinary message is neither delayed nor a replacement
  gm::notifySend(c, http, 0, "Test");
  EXPECT_EQ(http.body.find("delay"), std::string::npos);
  EXPECT_EQ(http.body.find("sequence_id"), std::string::npos);
}
TEST(Notifications, SilenceMessageLeavesRoomForTheEconomyMode) {
  gm::Config c;
  gm::configDefaults(&c, "mock://thingspeak");
  EXPECT_EQ(gm::silentPlan(c).delayMin, 0u);  // no ntfy
  std::strcpy(c.notifyNtfyUrl, "https://ntfy.sh/silos");
  for (uint32_t hours : {1u, 3u, 6u, 12u, 17u}) {
    for (uint32_t silent : {1u, 12u, 72u}) {
      c.uploadIntervalS = hours * 3600;
      c.alarmSilentH = silent;
      const gm::SilentPlan p = gm::silentPlan(c);
      EXPECT_LE(p.delayMin, 72u * 60);
      EXPECT_GE(p.delayMin, silent * 60);
      // a window of the economy mode falls between a refresh and the message
      EXPECT_GT(p.delayMin - p.refreshMin, hours * 4 * 60) << hours;
    }
  }
  // windows open only at a measurement: 80 h apart in economy
  c.measureIntervalS = 16 * 3600;
  c.uploadIntervalS = 17 * 3600;
  EXPECT_EQ(gm::silentPlan(c).delayMin, 0u);
  c.measureIntervalS = 900;
  c.uploadIntervalS = 18 * 3600;  // 72 h in economy: longer than ntfy allows
  EXPECT_EQ(gm::silentPlan(c).delayMin, 0u);
  c.uploadIntervalS = 3600;
  c.alarmSilentH = 0;
  EXPECT_EQ(gm::silentPlan(c).delayMin, 0u);
}
