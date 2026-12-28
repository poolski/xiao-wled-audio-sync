#include "ha_mqtt.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
enum class Kind { Control, Config, Diagnostic, Sensor };

struct Entity {
  const char* component;
  const char* id;
  const char* name;
  Kind kind;
};

constexpr Entity kEntities[] = {
    {"switch", "sending", "Send sound to the lights", Kind::Control},
    {"select", "response", "Response", Kind::Control},
    {"number", "gain", "Gain", Kind::Config},
    {"number", "squelch", "Squelch", Kind::Config},
    {"select", "agc", "AGC", Kind::Config},
    {"button", "restart", "Restart", Kind::Config},
    {"binary_sensor", "music", "Music playing", Kind::Sensor},
    {"sensor", "level", "Sound level", Kind::Sensor},
    {"sensor", "receivers", "Lights receiving", Kind::Sensor},
    {"sensor", "rssi", "Wi-Fi signal", Kind::Diagnostic},
    {"sensor", "ip", "IP address", Kind::Diagnostic},
    {"sensor", "uptime", "Uptime", Kind::Diagnostic},
    {"sensor", "version", "Firmware version", Kind::Diagnostic},
};

constexpr const char* kAgcNames[] = {"off", "normal", "vivid", "lazy"};

bool has_command(const Entity& e) { return e.kind == Kind::Control || e.kind == Kind::Config; }

bool parse_number(const std::string& s, double* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  *out = std::strtod(s.c_str(), &end);
  return end && *end == '\0' && std::isfinite(*out);
}
}  // namespace

std::string ha_availability_topic(const std::string& host) { return host + "/status"; }

std::string ha_state_topic(const std::string& host, const char* entity) { return host + "/" + entity + "/state"; }

const char* ha_agc_name(uint8_t agcMode) { return kAgcNames[std::min<uint8_t>(agcMode, 3)]; }

std::vector<HaMessage> ha_discovery(const std::string& host, const std::string& prefix, const char* version) {
  std::vector<HaMessage> out;
  for (const Entity& e : kEntities) {
    JsonDocument d;
    const std::string uid = host + "_" + e.id;
    d["name"] = e.name;
    d["unique_id"] = uid;
    d["object_id"] = uid;
    d["has_entity_name"] = true;
    d["availability_topic"] = ha_availability_topic(host);
    if (std::string(e.component) != "button") d["state_topic"] = ha_state_topic(host, e.id);
    if (has_command(e)) d["command_topic"] = host + "/" + e.id + "/set";
    if (e.kind == Kind::Config) d["entity_category"] = "config";
    if (e.kind == Kind::Diagnostic) d["entity_category"] = "diagnostic";
    JsonObject dev = d["device"].to<JsonObject>();
    dev["identifiers"].to<JsonArray>().add(host);
    dev["name"] = "Xiao Audio Sync";
    dev["model"] = "XIAO ESP32-C5 + INMP441";
    dev["sw_version"] = version;
    dev["configuration_url"] = "http://" + host + ".local/";

    const std::string id = e.id;
    if (id == "response") {
      JsonArray o = d["options"].to<JsonArray>();
      for (const char* n : {"calm", "normal", "lively", "custom"}) o.add(n);
    } else if (id == "agc") {
      JsonArray o = d["options"].to<JsonArray>();
      for (const char* n : kAgcNames) o.add(n);
    } else if (id == "gain" || id == "squelch") {
      d["min"] = 0;
      d["max"] = 255;
      d["step"] = 1;
      d["mode"] = "slider";
    } else if (id == "restart") {
      d["device_class"] = "restart";
    } else if (id == "music") {
      d["device_class"] = "sound";
    } else if (id == "level" || id == "receivers") {
      d["state_class"] = "measurement";
    } else if (id == "rssi") {
      d["device_class"] = "signal_strength";
      d["unit_of_measurement"] = "dBm";
      d["state_class"] = "measurement";
    } else if (id == "uptime") {
      d["device_class"] = "duration";
      d["unit_of_measurement"] = "s";
    }
    HaMessage m{prefix + "/" + e.component + "/" + uid + "/config", "", true};
    serializeJson(d, m.payload);
    out.push_back(std::move(m));
  }
  return out;
}

CmdResult apply_ha_command(const std::string& topic, const std::string& payload, const std::string& host, Settings& s,
                           bool retained) {
  const std::string head = host + "/", tail = "/set";
  if (topic.size() <= head.size() + tail.size() || topic.compare(0, head.size(), head) != 0 ||
      topic.compare(topic.size() - tail.size(), tail.size(), tail) != 0)
    return CmdResult::Unknown;
  const std::string id = topic.substr(head.size(), topic.size() - head.size() - tail.size());
  const Entity* e = nullptr;
  for (const Entity& x : kEntities)
    if (id == x.id) e = &x;
  if (!e || !has_command(*e)) return CmdResult::Unknown;
  if (retained) return CmdResult::Invalid;

  if (id == "restart") return CmdResult::Restart;
  if (id == "sending") {
    if (payload != "ON" && payload != "OFF") return CmdResult::Invalid;
    s.sending = payload == "ON";
    return CmdResult::Ok;
  }
  if (id == "response") {
    Response r;
    if (!response_from_name(payload, &r) || r == Response::Custom) return CmdResult::Invalid;
    apply_response(r, s.audio);
    return CmdResult::Ok;
  }
  if (id == "agc") {
    for (uint8_t i = 0; i < 4; i++)
      if (payload == kAgcNames[i]) {
        s.audio.agcMode = i;
        return CmdResult::Ok;
      }
    return CmdResult::Invalid;
  }
  double v;  // gain, squelch
  if (!parse_number(payload, &v)) return CmdResult::Invalid;
  const uint8_t n = (uint8_t)std::clamp(v + 0.5, 0.0, 255.0);
  (id == "gain" ? s.audio.gain : s.audio.squelch) = n;
  return CmdResult::Ok;
}

void MusicDetector::update(uint32_t nowMs, float volume, uint16_t offDelayS) {
  const bool loud = volume >= kMinVolume;
  if (loud != loud_) {
    loud_ = loud;
    since_ = nowMs;
  }
  const uint32_t run = nowMs - since_;
  if (loud && !playing_ && run >= 3000) playing_ = true;
  if (!loud && playing_ && run >= (uint32_t)offDelayS * 1000) playing_ = false;
}
