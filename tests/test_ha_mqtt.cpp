#include <ArduinoJson.h>

#include <set>
#include <string>

#include "check.h"
#include "ha_mqtt.h"
#include "settings.h"

static const std::string kHost = "xiao-audio-sync";

static const HaMessage* find_config(const std::vector<HaMessage>& msgs, const std::string& topic) {
  for (const HaMessage& m : msgs)
    if (m.topic == topic) return &m;
  return nullptr;
}

static void test_discovery_has_all_entities() {
  const std::vector<HaMessage> msgs = ha_discovery(kHost, "homeassistant", "v1");
  CHECK(msgs.size() == 13);
  const char* expected[] = {"switch/xiao-audio-sync_sending",  "select/xiao-audio-sync_response",
                            "number/xiao-audio-sync_gain",     "number/xiao-audio-sync_squelch",
                            "select/xiao-audio-sync_agc",      "button/xiao-audio-sync_restart",
                            "binary_sensor/xiao-audio-sync_music", "sensor/xiao-audio-sync_level",
                            "sensor/xiao-audio-sync_receivers", "sensor/xiao-audio-sync_rssi",
                            "sensor/xiao-audio-sync_ip",       "sensor/xiao-audio-sync_uptime",
                            "sensor/xiao-audio-sync_version"};
  for (const char* e : expected) CHECK(find_config(msgs, std::string("homeassistant/") + e + "/config") != nullptr);
  std::set<std::string> topics;
  for (const HaMessage& m : msgs) {
    CHECK(m.retain);
    CHECK(!m.payload.empty());
    topics.insert(m.topic);
  }
  CHECK(topics.size() == 13);
  CHECK(ha_discovery(kHost, "ha", "v1")[0].topic.rfind("ha/", 0) == 0);
}

static void test_discovery_payload_fields() {
  const std::vector<HaMessage> msgs = ha_discovery(kHost, "homeassistant", "abc123");
  const HaMessage* gain = find_config(msgs, "homeassistant/number/xiao-audio-sync_gain/config");
  CHECK(gain != nullptr);
  if (!gain) return;
  JsonDocument d;
  CHECK(!deserializeJson(d, gain->payload));
  CHECK(std::string(d["unique_id"] | "") == "xiao-audio-sync_gain");
  CHECK(std::string(d["state_topic"] | "") == "xiao-audio-sync/gain/state");
  CHECK(std::string(d["command_topic"] | "") == "xiao-audio-sync/gain/set");
  CHECK(std::string(d["availability_topic"] | "") == "xiao-audio-sync/status");
  CHECK(std::string(d["device"]["identifiers"][0] | "") == "xiao-audio-sync");
  CHECK(std::string(d["device"]["name"] | "") == "Xiao Audio Sync");
  CHECK(std::string(d["device"]["sw_version"] | "") == "abc123");
  CHECK((d["min"] | -1) == 0 && (d["max"] | -1) == 255);

  JsonDocument r;
  CHECK(!deserializeJson(r, find_config(msgs, "homeassistant/select/xiao-audio-sync_response/config")->payload));
  std::set<std::string> opts;
  for (JsonVariantConst o : r["options"].as<JsonArrayConst>()) opts.insert(o.as<const char*>());
  CHECK(opts == std::set<std::string>({"calm", "normal", "lively", "custom"}));

  JsonDocument v;
  CHECK(!deserializeJson(v, find_config(msgs, "homeassistant/sensor/xiao-audio-sync_version/config")->payload));
  CHECK(std::string(v["entity_category"] | "") == "diagnostic");
  CHECK(v["command_topic"].isNull());
}

static void test_cmd_sending_off() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/sending/set", "OFF", kHost, s) == CmdResult::Ok);
  CHECK(!s.sending);
  CHECK(apply_ha_command("xiao-audio-sync/sending/set", "ON", kHost, s) == CmdResult::Ok);
  CHECK(s.sending);
}

static void test_cmd_response_calm() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/response/set", "calm", kHost, s) == CmdResult::Ok);
  CHECK(match_response(s.audio) == Response::Calm);
  CHECK(apply_ha_command("xiao-audio-sync/response/set", "custom", kHost, s) == CmdResult::Invalid);
  CHECK(match_response(s.audio) == Response::Calm);
}

static void test_cmd_gain_clamps() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/gain/set", "80.0", kHost, s) == CmdResult::Ok);
  CHECK(s.audio.gain == 80);
  CHECK(apply_ha_command("xiao-audio-sync/gain/set", "400", kHost, s) == CmdResult::Ok);
  CHECK(s.audio.gain == 255);
  CHECK(apply_ha_command("xiao-audio-sync/squelch/set", "-3", kHost, s) == CmdResult::Ok);
  CHECK(s.audio.squelch == 0);
}

static void test_cmd_agc_vivid() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/agc/set", "vivid", kHost, s) == CmdResult::Ok);
  CHECK(s.audio.agcMode == 2);
  CHECK(apply_ha_command("xiao-audio-sync/agc/set", "off", kHost, s) == CmdResult::Ok);
  CHECK(s.audio.agcMode == 0);
}

static void test_cmd_restart() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/restart/set", "PRESS", kHost, s) == CmdResult::Restart);
}

static void test_cmd_unknown_topic() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/volume/set", "1", kHost, s) == CmdResult::Unknown);
  CHECK(apply_ha_command("other-host/gain/set", "1", kHost, s) == CmdResult::Unknown);
  CHECK(apply_ha_command("xiao-audio-sync/gain/state", "1", kHost, s) == CmdResult::Unknown);
  CHECK(apply_ha_command("xiao-audio-sync/music/set", "ON", kHost, s) == CmdResult::Unknown);  // read-only
}

static void test_cmd_invalid_payload() {
  Settings s = default_settings();
  const Settings before = s;
  CHECK(apply_ha_command("xiao-audio-sync/sending/set", "maybe", kHost, s) == CmdResult::Invalid);
  CHECK(apply_ha_command("xiao-audio-sync/gain/set", "loud", kHost, s) == CmdResult::Invalid);
  CHECK(apply_ha_command("xiao-audio-sync/gain/set", "", kHost, s) == CmdResult::Invalid);
  CHECK(apply_ha_command("xiao-audio-sync/agc/set", "turbo", kHost, s) == CmdResult::Invalid);
  CHECK(s.sending == before.sending && s.audio.gain == before.audio.gain && s.audio.agcMode == before.audio.agcMode);
}

// Volume samples every 100 ms from t0 for durMs. The volume is already gated by the squelch (0 below it).
static uint32_t feed(MusicDetector& m, uint32_t t0, uint32_t durMs, float vol) {
  for (uint32_t t = t0; t < t0 + durMs; t += 100) m.update(t, vol, 60);
  return t0 + durMs;
}

static void test_music_on_after_3s() {
  MusicDetector m;
  CHECK(!m.playing());
  uint32_t t = feed(m, 1000, 2900, 12);  // well below the squelch value (28): the volume is after the gate
  CHECK(!m.playing());
  t = feed(m, t, 300, 50);
  CHECK(m.playing());
}

static void test_music_stays_off_on_short_burst() {
  MusicDetector m;
  uint32_t t = feed(m, 0, 2000, 50);
  t = feed(m, t, 200, 0);  // a gap restarts the 3 s count
  t = feed(m, t, 2000, 50);
  CHECK(!m.playing());
}

static void test_music_off_after_delay() {
  MusicDetector m;
  uint32_t t = feed(m, 0, 4000, 50);
  CHECK(m.playing());
  t = feed(m, t, 59000, 0);
  CHECK(m.playing());
  t = feed(m, t, 1500, 0);
  CHECK(!m.playing());
}

static void test_music_short_quiet_keeps_on() {
  MusicDetector m;
  uint32_t t = feed(m, 0, 4000, 50);
  t = feed(m, t, 30000, 1.5f);  // below 2 counts as quiet
  t = feed(m, t, 200, 50);      // sound again resets the off timer
  t = feed(m, t, 40000, 0);
  CHECK(m.playing());
}

static void test_cmd_retained_ignored() {
  Settings s = default_settings();
  CHECK(apply_ha_command("xiao-audio-sync/restart/set", "PRESS", kHost, s, true) == CmdResult::Invalid);
  CHECK(apply_ha_command("xiao-audio-sync/sending/set", "OFF", kHost, s, true) == CmdResult::Invalid);
  CHECK(s.sending);
  CHECK(apply_ha_command("xiao-audio-sync/restart/set", "PRESS", kHost, s, false) == CmdResult::Restart);
}

static void test_cmd_gain_not_finite() {
  Settings s = default_settings();
  const uint8_t gain = s.audio.gain;
  CHECK(apply_ha_command("xiao-audio-sync/gain/set", "nan", kHost, s) == CmdResult::Invalid);
  CHECK(apply_ha_command("xiao-audio-sync/gain/set", "inf", kHost, s) == CmdResult::Invalid);
  CHECK(apply_ha_command("xiao-audio-sync/squelch/set", "-nan", kHost, s) == CmdResult::Invalid);
  CHECK(s.audio.gain == gain);
}

TEST_MAIN(test_cmd_retained_ignored(); test_cmd_gain_not_finite();
          test_discovery_has_all_entities(); test_discovery_payload_fields(); test_cmd_sending_off();
          test_cmd_response_calm(); test_cmd_gain_clamps(); test_cmd_agc_vivid(); test_cmd_restart();
          test_cmd_unknown_topic(); test_cmd_invalid_payload(); test_music_on_after_3s();
          test_music_stays_off_on_short_burst(); test_music_off_after_delay(); test_music_short_quiet_keeps_on();)
