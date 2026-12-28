// Home Assistant MQTT integration, Arduino-free: discovery messages, command handling and the
// "music playing" detector. Topics: <host>/status (availability), <host>/<entity>/state, <host>/<entity>/set,
// and discovery configs at <prefix>/<component>/<host>_<entity>/config.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "settings.h"

struct HaMessage {
  std::string topic, payload;
  bool retain;
};

// One retained discovery config per entity (13): switch sending, select response, number gain and squelch,
// select agc, button restart, binary_sensor music, sensor level and receivers, diagnostic sensors rssi, ip,
// uptime and version.
std::vector<HaMessage> ha_discovery(const std::string& host, const std::string& prefix, const char* version);

std::string ha_availability_topic(const std::string& host);              // <host>/status
std::string ha_state_topic(const std::string& host, const char* entity);  // <host>/<entity>/state
const char* ha_agc_name(uint8_t agcMode);                                // off, normal, vivid, lazy

enum class CmdResult { Ok, Restart, Unknown, Invalid };

// Applies a message on <host>/<entity>/set to s. Unknown: not a command topic of this device.
// Invalid: a known topic with a payload it cannot use, or a retained message; s is unchanged. Retained
// commands are refused: the broker would send them again at each connect (a retained restart = a loop).
CmdResult apply_ha_command(const std::string& topic, const std::string& payload, const std::string& host, Settings& s,
                           bool retained = false);

// "Music playing": on after sound for 3 s without a break, off after quiet for offDelayS without a break.
// volume is the smoothed volume after the squelch gate and the gain (0 while the gate is closed); sound is
// a volume of 2 or more.
class MusicDetector {
 public:
  static constexpr float kMinVolume = 2.0f;
  void update(uint32_t nowMs, float volume, uint16_t offDelayS);
  bool playing() const { return playing_; }

 private:
  bool playing_ = false;
  bool loud_ = false;
  uint32_t since_ = 0;  // start of the current loud or quiet run
};
