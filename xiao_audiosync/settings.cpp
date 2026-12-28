#include "settings.h"

#include <ArduinoJson.h>

#include <algorithm>

namespace {
const char* type_name(FilterType t) {
  switch (t) {
    case FilterType::LowShelf:
      return "lowshelf";
    case FilterType::HighShelf:
      return "highshelf";
    case FilterType::Peaking:
    default:
      return "peaking";
  }
}

bool normalize_hostname(const char* in, std::string& out) {
  if (!in) return false;
  std::string n(in);
  if (n.empty() || n.size() > 63 || n.front() == '-' || n.back() == '-') return false;
  for (char& ch : n) {
    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
    if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return false;
  }
  out = n;
  return true;
}

bool parse_type(const char* name, FilterType& out) {
  if (!name) return false;
  const std::string n(name);
  if (n == "lowshelf") out = FilterType::LowShelf;
  else if (n == "peaking") out = FilterType::Peaking;
  else if (n == "highshelf") out = FilterType::HighShelf;
  else return false;
  return true;
}

template <typename T>
void read_clamped(JsonVariantConst v, T& out, double lo, double hi) {
  if (v.is<double>() || v.is<long>()) out = (T)std::clamp(v.as<double>(), lo, hi);
}
struct Preset {
  Response r;
  const char* name;
  uint8_t scale;
  uint16_t riseMs, fallMs;
};
constexpr Preset kPresets[] = {
    {Response::Calm, "calm", 1, 50, 500},
    {Response::Normal, "normal", 3, 17, 125},
    {Response::Lively, "lively", 2, 10, 60},
};
}  // namespace

void apply_response(Response r, AudioDsp::Params& p) {
  for (const Preset& k : kPresets)
    if (k.r == r) {
      p.scale = k.scale;
      p.riseMs = k.riseMs;
      p.fallMs = k.fallMs;
    }
}

Response match_response(const AudioDsp::Params& p) {
  for (const Preset& k : kPresets)
    if (p.scale == k.scale && p.riseMs == k.riseMs && p.fallMs == k.fallMs) return k.r;
  return Response::Custom;
}

const char* response_name(Response r) {
  for (const Preset& k : kPresets)
    if (k.r == r) return k.name;
  return "custom";
}

bool response_from_name(const std::string& name, Response* out) {
  for (Response r : {Response::Calm, Response::Normal, Response::Lively, Response::Custom})
    if (name == response_name(r)) {
      *out = r;
      return true;
    }
  return false;
}

Settings default_settings() {
  Settings s;
  s.eq[0] = EqFilter{true, FilterType::LowShelf, 100.0f, 0.0f, 0.707f};
  s.eq[1] = EqFilter{true, FilterType::Peaking, 300.0f, 0.0f, 1.0f};
  s.eq[2] = EqFilter{true, FilterType::Peaking, 1000.0f, 0.0f, 1.0f};
  s.eq[3] = EqFilter{true, FilterType::Peaking, 3000.0f, 0.0f, 1.0f};
  s.eq[4] = EqFilter{true, FilterType::HighShelf, 6000.0f, 0.0f, 0.707f};
  std::fill(s.bandCalDb, s.bandCalDb + kBands, 0.0f);
  std::fill(s.barTrimDb, s.barTrimDb + kBands, 0.0f);
  std::fill(s.noiseFloor, s.noiseFloor + kBands, 0.0f);
  return s;
}

std::string settings_to_json(const Settings& s, bool includePassword) {
  JsonDocument doc;
  doc["wifi"]["ssid"] = s.ssid;
  if (includePassword) doc["wifi"]["password"] = s.password;
  doc["hostname"] = s.hostname;
  doc["syncPort"] = s.syncPort;
  JsonArray uni = doc["unicast"].to<JsonArray>();
  for (const std::string& ip : s.unicastTargets) uni.add(ip);
  doc["audio"]["squelch"] = s.audio.squelch;
  doc["audio"]["gain"] = s.audio.gain;
  doc["audio"]["agc"] = s.audio.agcMode;
  doc["audio"]["inputLevel"] = s.audio.inputLevel;
  doc["audio"]["riseMs"] = s.audio.riseMs;
  doc["audio"]["fallMs"] = s.audio.fallMs;
  doc["audio"]["scale"] = s.audio.scale;
  doc["audio"]["balance"] = s.audio.balance;
  doc["audio"]["balanceS"] = s.audio.balanceS;
  doc["response"] = response_name(match_response(s.audio));
  doc["sending"] = s.sending;
  JsonArray eq = doc["eq"].to<JsonArray>();
  for (const EqFilter& f : s.eq) {
    JsonObject o = eq.add<JsonObject>();
    o["on"] = f.enabled;
    o["type"] = type_name(f.type);
    o["freq"] = f.freqHz;
    o["gain"] = f.gainDb;
    o["q"] = f.q;
  }
  JsonArray cal = doc["cal"].to<JsonArray>();
  for (float v : s.bandCalDb) cal.add(v);
  JsonArray trim = doc["trim"].to<JsonArray>();
  for (float v : s.barTrimDb) trim.add(v);
  JsonArray noise = doc["noise"].to<JsonArray>();
  for (float v : s.noiseFloor) noise.add(v);
  doc["noiseLevel"] = s.noiseLevel;
  JsonObject mq = doc["mqtt"].to<JsonObject>();
  mq["enabled"] = s.mqtt.enabled;
  mq["host"] = s.mqtt.host;
  mq["port"] = s.mqtt.port;
  mq["user"] = s.mqtt.user;
  if (includePassword) mq["password"] = s.mqtt.password;
  mq["prefix"] = s.mqtt.prefix;
  mq["musicOffDelayS"] = s.mqtt.musicOffDelayS;
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool settings_from_json(const std::string& json, Settings& inOut) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonObject>()) return false;
  Settings s = inOut;

  if (doc["wifi"]["ssid"].is<const char*>()) s.ssid = doc["wifi"]["ssid"].as<const char*>();
  if (doc["wifi"]["password"].is<const char*>()) s.password = doc["wifi"]["password"].as<const char*>();
  if (doc["hostname"].is<const char*>()) normalize_hostname(doc["hostname"].as<const char*>(), s.hostname);
  read_clamped(doc["syncPort"], s.syncPort, 1, 65535);
  if (doc["unicast"].is<JsonArrayConst>()) {
    s.unicastTargets.clear();
    for (JsonVariantConst ip : doc["unicast"].as<JsonArrayConst>())
      if (ip.is<const char*>()) s.unicastTargets.push_back(ip.as<const char*>());
  }

  Response preset;
  if (doc["response"].is<const char*>() && response_from_name(doc["response"].as<const char*>(), &preset))
    apply_response(preset, s.audio);
  if (doc["sending"].is<bool>()) s.sending = doc["sending"].as<bool>();
  JsonVariantConst audio = doc["audio"];
  read_clamped(audio["squelch"], s.audio.squelch, 0, 255);
  read_clamped(audio["gain"], s.audio.gain, 0, 255);
  read_clamped(audio["agc"], s.audio.agcMode, 0, 3);
  read_clamped(audio["inputLevel"], s.audio.inputLevel, 0, 255);
  read_clamped(audio["riseMs"], s.audio.riseMs, 10, 500);
  read_clamped(audio["fallMs"], s.audio.fallMs, 50, 2000);
  read_clamped(audio["scale"], s.audio.scale, 0, 3);
  read_clamped(audio["balance"], s.audio.balance, 0, 100);
  read_clamped(audio["balanceS"], s.audio.balanceS, 5, 60);

  if (doc["eq"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonVariantConst o : doc["eq"].as<JsonArrayConst>()) {
      if (i >= kEqFilters) break;
      EqFilter& f = s.eq[i++];
      if (o["on"].is<bool>()) f.enabled = o["on"].as<bool>();
      parse_type(o["type"].as<const char*>(), f.type);
      read_clamped(o["freq"], f.freqHz, 20, 10000);
      read_clamped(o["gain"], f.gainDb, -12, 12);
      read_clamped(o["q"], f.q, 0.1, 10);
    }
  }
  if (doc["cal"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonVariantConst v : doc["cal"].as<JsonArrayConst>()) {
      if (i >= kBands) break;
      read_clamped(v, s.bandCalDb[i++], -12, 12);
    }
  }
  if (doc["trim"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonVariantConst v : doc["trim"].as<JsonArrayConst>()) {
      if (i >= kBands) break;
      read_clamped(v, s.barTrimDb[i++], -24, 12);
    }
  }
  if (doc["noise"].is<JsonArrayConst>()) {
    int i = 0;
    for (JsonVariantConst v : doc["noise"].as<JsonArrayConst>()) {
      if (i >= kBands) break;
      read_clamped(v, s.noiseFloor[i++], 0, 1e7);
    }
  }
  read_clamped(doc["noiseLevel"], s.noiseLevel, 0, 32768);

  JsonVariantConst mq = doc["mqtt"];
  if (mq["enabled"].is<bool>()) s.mqtt.enabled = mq["enabled"].as<bool>();
  if (mq["host"].is<const char*>()) s.mqtt.host = mq["host"].as<const char*>();
  read_clamped(mq["port"], s.mqtt.port, 1, 65535);
  if (mq["user"].is<const char*>()) s.mqtt.user = mq["user"].as<const char*>();
  if (mq["password"].is<const char*>()) s.mqtt.password = mq["password"].as<const char*>();
  if (mq["prefix"].is<const char*>() && *mq["prefix"].as<const char*>()) s.mqtt.prefix = mq["prefix"].as<const char*>();
  read_clamped(mq["musicOffDelayS"], s.mqtt.musicOffDelayS, 5, 3600);

  inOut = s;
  return true;
}

bool apply_wifi_request(const std::string& json, Settings& inOut) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc["ssid"].is<const char*>()) return false;
  const std::string ssid = doc["ssid"].as<const char*>();
  std::string password = doc["password"].is<const char*>() ? doc["password"].as<const char*>() : "";
  if (ssid.empty() || ssid.size() > 32) return false;
  if (!password.empty() && (password.size() < 8 || password.size() > 63)) return false;
  if (password.empty() && ssid == inOut.ssid) password = inOut.password;
  inOut.ssid = ssid;
  inOut.password = password;
  return true;
}

bool apply_hostname_request(const std::string& json, Settings& inOut) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc["hostname"].is<const char*>()) return false;
  return normalize_hostname(doc["hostname"].as<const char*>(), inOut.hostname);
}

bool apply_mqtt_request(const std::string& json, Settings& inOut) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonObject>()) return false;
  MqttSettings m = inOut.mqtt;
  if (doc["enabled"].is<bool>()) m.enabled = doc["enabled"].as<bool>();
  if (doc["host"].is<const char*>()) m.host = doc["host"].as<const char*>();
  if (doc["user"].is<const char*>()) m.user = doc["user"].as<const char*>();
  if (!doc["port"].isNull()) {
    const long port = doc["port"].as<long>();
    if (!doc["port"].is<long>() || port < 1 || port > 65535) return false;
    m.port = (uint16_t)port;
  }
  if (doc["prefix"].is<const char*>()) m.prefix = doc["prefix"].as<const char*>();
  if (m.prefix.empty()) m.prefix = "homeassistant";
  read_clamped(doc["musicOffDelayS"], m.musicOffDelayS, 5, 3600);
  const std::string password = doc["password"].is<const char*>() ? doc["password"].as<const char*>() : "";
  if (!password.empty()) m.password = password;
  else if (m.host != inOut.mqtt.host || m.user != inOut.mqtt.user) m.password.clear();
  if (m.host.size() > 64 || m.prefix.size() > 64 || (m.enabled && m.host.empty())) return false;
  inOut.mqtt = m;
  return true;
}

std::string settings_export_json(const Settings& s) {
  JsonDocument doc;
  deserializeJson(doc, settings_to_json(s, false));
  doc.remove("wifi");
  std::string out;
  serializeJson(doc, out);
  return out;
}

bool apply_import(const std::string& json, Settings& inOut) {
  Settings s = inOut;
  if (!settings_from_json(json, s)) return false;
  s.ssid = inOut.ssid;
  s.password = inOut.password;
  s.hostname = inOut.hostname;
  s.mqtt.password = inOut.mqtt.password;
  inOut = s;
  return true;
}

Settings reset_settings(const Settings& cur, bool keepNetwork) {
  Settings s = default_settings();
  if (keepNetwork) {
    s.ssid = cur.ssid;
    s.password = cur.password;
    s.hostname = cur.hostname;
  }
  return s;
}
