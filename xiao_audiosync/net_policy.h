// When to open the setup AP and when to (re)try the router. Pure logic; net.cpp applies it.
//
// The AP and the station share one radio, so a station connect attempt moves the radio off the AP
// channel. Retries therefore pause while a phone is connected to the setup AP.
#pragma once
#include <cstdint>

enum class NetState { Connecting, Connected, SetupAp };

struct NetInputs {
  uint32_t nowMs;
  bool hasSsid;
  bool staConnected;
  int apClients;
};

struct NetActions {
  bool apOn;        // setup AP must be running
  bool connectNow;  // start a station connect attempt now
};

class NetPolicy {
 public:
  static constexpr uint32_t kApAfterMs = 30000;      // not connected this long -> open the AP
  static constexpr uint32_t kRetryEveryMs = 30000;   // station retry interval
  static constexpr uint32_t kApLingerMs = 60000;     // AP stays up this long after connecting

  NetActions update(const NetInputs& in);
  void credentials_changed() { pendingConnect_ = true; }
  NetState state() const { return state_; }

 private:
  bool started_ = false;
  bool apOn_ = false;
  bool wasConnected_ = false;
  bool pendingConnect_ = false;
  uint32_t downSinceMs_ = 0;
  uint32_t connectedSinceMs_ = 0;
  uint32_t lastAttemptMs_ = 0;
  NetState state_ = NetState::Connecting;
};
