// SPDX-License-Identifier: MIT
#ifndef GM_NOTIFICATIONS_H
#define GM_NOTIFICATIONS_H
#include "app/platform.h"
#include "data/alarm_state.h"
namespace gm {
struct NotifyResult {
  bool enabled;
  bool ok;
  int status;
};
bool notificationsConfigured(const Config& cfg);
NotifyResult notifySend(const Config& cfg, HttpClient& http, unsigned channel,
                        const char* text);
// The message "the device is silent" waits on the ntfy server and is replaced
// (postponed) at every contact, so it arrives only when the contact stops.
struct SilentPlan {
  uint32_t delayMin;    // the message arrives after so long, 0 = not possible
  uint32_t refreshMin;  // postpone it when it is at least so old
};
SilentPlan silentPlan(const Config& cfg);
NotifyResult notifySilentArm(const Config& cfg, HttpClient& http,
                             const SilentPlan& plan);
NotifyResult notifySilentCancel(const Config& cfg, HttpClient& http);
void notifyText(const Config& cfg, const NotifyEvent& e, char* out, size_t cap);
}  // namespace gm
#endif
