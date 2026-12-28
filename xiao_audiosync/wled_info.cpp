#include "wled_info.h"

#include <ArduinoJson.h>

#include <cstring>

namespace {
// True if v is an array with a string element that contains needle.
bool array_has(JsonVariantConst v, const char* needle) {
  if (!v.is<JsonArrayConst>()) return false;
  for (JsonVariantConst e : v.as<JsonArrayConst>())
    if (e.is<const char*>() && std::strstr(e.as<const char*>(), needle)) return true;
  return false;
}
}  // namespace

// WLED 16.0.1 audio_reactive.cpp addToJsonInfo(): "UDP Sound Sync" is ["receive mode", ...],
// ["send mode", ...] or ["off"], and only present while the usermod is enabled. In receive mode
// "Audio Source" contains " - receiving" if a packet arrived in the last 2.5 s.
RxStatus parse_wled_info(const std::string& json, std::string* nameOut) {
  JsonDocument filter;
  filter["name"] = true;
  filter["u"]["UDP Sound Sync"] = true;
  filter["u"]["Audio Source"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, json, DeserializationOption::Filter(filter)) || !doc.is<JsonObject>())
    return RxStatus::NoAudioReactive;
  if (nameOut && doc["name"].is<const char*>()) *nameOut = doc["name"].as<const char*>();

  JsonVariantConst sync = doc["u"]["UDP Sound Sync"];
  if (array_has(sync, "receive mode"))
    return array_has(doc["u"]["Audio Source"], " - receiving") ? RxStatus::Receiving : RxStatus::NoPackets;
  if (array_has(sync, "send mode") || array_has(sync, "off")) return RxStatus::NotReceiveMode;
  return RxStatus::NoAudioReactive;
}

const char* rx_status_name(RxStatus s) {
  switch (s) {
    case RxStatus::Receiving:
      return "receiving";
    case RxStatus::NoPackets:
      return "no_packets";
    case RxStatus::NotReceiveMode:
      return "not_receive";
    case RxStatus::Unreachable:
      return "unreachable";
    case RxStatus::NoAudioReactive:
    default:
      return "no_audioreactive";
  }
}
