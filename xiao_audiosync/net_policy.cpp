#include "net_policy.h"

NetActions NetPolicy::update(const NetInputs& in) {
  const uint32_t now = in.nowMs;
  bool connectNow = false;

  if (!started_) {
    started_ = true;
    downSinceMs_ = now;
    lastAttemptMs_ = now;
    connectNow = in.hasSsid;
  }

  if (!in.hasSsid) {
    apOn_ = true;
    state_ = NetState::SetupAp;
    pendingConnect_ = false;
    return NetActions{true, false};
  }

  if (pendingConnect_) {
    pendingConnect_ = false;
    connectNow = true;
    lastAttemptMs_ = now;
  }

  if (in.staConnected) {
    if (!wasConnected_) {
      wasConnected_ = true;
      connectedSinceMs_ = now;
    }
    if (apOn_ && now - connectedSinceMs_ >= kApLingerMs) apOn_ = false;
    state_ = NetState::Connected;
    return NetActions{apOn_, connectNow};
  }

  if (wasConnected_) {
    wasConnected_ = false;
    downSinceMs_ = now;
  }
  if (now - downSinceMs_ >= kApAfterMs) apOn_ = true;
  if (!connectNow && in.apClients == 0 && now - lastAttemptMs_ >= kRetryEveryMs) {
    connectNow = true;
    lastAttemptMs_ = now;
  }
  state_ = apOn_ ? NetState::SetupAp : NetState::Connecting;
  return NetActions{apOn_, connectNow};
}
