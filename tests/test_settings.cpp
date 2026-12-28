#include <string>

#include "check.h"
#include "settings.h"

static bool same(const Settings& a, const Settings& b) {
  bool eq = a.ssid == b.ssid && a.password == b.password && a.hostname == b.hostname && a.syncPort == b.syncPort &&
            a.unicastTargets == b.unicastTargets && a.audio.squelch == b.audio.squelch &&
            a.audio.gain == b.audio.gain && a.audio.agcMode == b.audio.agcMode &&
            a.audio.inputLevel == b.audio.inputLevel && a.audio.riseMs == b.audio.riseMs &&
            a.audio.fallMs == b.audio.fallMs && a.audio.scale == b.audio.scale && a.sending == b.sending &&
            a.mqtt.enabled == b.mqtt.enabled && a.mqtt.host == b.mqtt.host && a.mqtt.port == b.mqtt.port &&
            a.mqtt.user == b.mqtt.user && a.mqtt.password == b.mqtt.password && a.mqtt.prefix == b.mqtt.prefix &&
            a.mqtt.musicOffDelayS == b.mqtt.musicOffDelayS;
  for (int i = 0; i < kEqFilters; i++)
    eq = eq && a.eq[i].enabled == b.eq[i].enabled && a.eq[i].type == b.eq[i].type &&
         a.eq[i].freqHz == b.eq[i].freqHz && a.eq[i].gainDb == b.eq[i].gainDb && a.eq[i].q == b.eq[i].q;
  for (int i = 0; i < kBands; i++) eq = eq && a.bandCalDb[i] == b.bandCalDb[i] && a.barTrimDb[i] == b.barTrimDb[i] && a.noiseFloor[i] == b.noiseFloor[i];
  return eq && a.noiseLevel == b.noiseLevel;
}

static Settings changed() {
  Settings s = default_settings();
  s.ssid = "kitchen-2g";
  s.password = "p\"ss word";
  s.hostname = "mic-1";
  s.syncPort = 12000;
  s.unicastTargets = {"192.168.68.12", "192.168.68.13"};
  s.audio.squelch = 35;
  s.audio.gain = 40;
  s.audio.agcMode = 2;
  s.eq[2] = EqFilter{true, FilterType::Peaking, 1500.0f, 4.5f, 1.4f};
  s.bandCalDb[9] = -6.1f;
  s.barTrimDb[14] = -9.5f;
  s.noiseFloor[3] = 1.25f;
  s.noiseLevel = 4.5f;
  return s;
}

static void test_defaults() {
  Settings s = default_settings();
  CHECK(s.ssid.empty());
  CHECK(s.hostname == "xiao-audio-sync");
  CHECK(s.syncPort == 11988);
  CHECK(s.audio.squelch == 10 && s.audio.gain == 60 && s.audio.agcMode == 1 && s.audio.inputLevel == 128);
  CHECK(s.eq[0].type == FilterType::LowShelf && s.eq[0].freqHz == 100.0f);
  CHECK(s.eq[1].type == FilterType::Peaking && s.eq[1].freqHz == 300.0f && s.eq[1].q == 1.0f);
  CHECK(s.eq[2].freqHz == 1000.0f && s.eq[3].freqHz == 3000.0f);
  CHECK(s.eq[4].type == FilterType::HighShelf && s.eq[4].freqHz == 6000.0f && s.eq[4].q == 0.707f);
  for (int i = 0; i < kEqFilters; i++) CHECK(s.eq[i].gainDb == 0.0f);
  for (int i = 0; i < kBands; i++) CHECK(s.bandCalDb[i] == 0.0f);
  for (int i = 0; i < kBands; i++) CHECK(s.barTrimDb[i] == 0.0f);
  for (int i = 0; i < kBands; i++) CHECK(s.noiseFloor[i] == 0.0f);
  CHECK(s.noiseLevel == 0.0f);
}

static void test_round_trip() {
  const Settings a = changed();
  Settings b = default_settings();
  CHECK(settings_from_json(settings_to_json(a, true), b));
  CHECK(same(a, b));
}

static void test_password_hidden_and_kept() {
  const Settings a = changed();
  const std::string json = settings_to_json(a, false);
  CHECK(json.find("ss word") == std::string::npos);
  Settings b = a;
  CHECK(settings_from_json(json, b));
  CHECK(b.password == a.password);
}

static void test_garbage_leaves_settings_unchanged() {
  const Settings a = changed();
  Settings b = a;
  CHECK(!settings_from_json("{not json", b));
  CHECK(same(a, b));
  CHECK(!settings_from_json("", b));
  CHECK(same(a, b));
}

static void test_missing_keys_keep_values() {
  const Settings a = changed();
  Settings b = a;
  CHECK(settings_from_json(R"({"audio":{"gain":20}})", b));
  CHECK(b.audio.gain == 20);
  b.audio.gain = a.audio.gain;
  CHECK(same(a, b));
}

static void test_out_of_range_values_are_clamped() {
  Settings b = default_settings();
  CHECK(settings_from_json(
      R"({"syncPort":0,"audio":{"agc":9},"eq":[{"on":true,"type":"peaking","freq":5,"gain":50,"q":0}]})", b));
  CHECK(b.syncPort == 1);
  CHECK(b.audio.agcMode == 3);
  CHECK(b.eq[0].freqHz == 20.0f);
  CHECK(b.eq[0].gainDb == 12.0f);
  CHECK(b.eq[0].q == 0.1f);
}

static void test_unknown_filter_type_is_ignored() {
  Settings b = default_settings();
  CHECK(settings_from_json(R"({"eq":[{"type":"bandstop","gain":3}]})", b));
  CHECK(b.eq[0].type == FilterType::LowShelf);
  CHECK(b.eq[0].gainDb == 3.0f);
}

static void test_trim_is_clamped_and_partial_arrays_keep_the_rest() {
  Settings b = changed();
  CHECK(settings_from_json(R"({"trim":[-30,13,-3.5]})", b));
  CHECK(b.barTrimDb[0] == -24.0f);
  CHECK(b.barTrimDb[1] == 12.0f);
  CHECK(b.barTrimDb[2] == -3.5f);
  CHECK(b.barTrimDb[14] == -9.5f);
}

static void test_noise_values_are_not_negative() {
  Settings b = default_settings();
  CHECK(settings_from_json(R"({"noise":[-1,2.5],"noiseLevel":-3})", b));
  CHECK(b.noiseFloor[0] == 0.0f);
  CHECK(b.noiseFloor[1] == 2.5f);
  CHECK(b.noiseLevel == 0.0f);
}

static void test_hostname_request_accepts_and_lowercases() {
  Settings s = changed();
  CHECK(apply_hostname_request(R"({"hostname":"Mic-2"})", s));
  CHECK(s.hostname == "mic-2");
  CHECK(apply_hostname_request(R"({"hostname":"xiao-audio-sync"})", s));
  CHECK(s.hostname == "xiao-audio-sync");
  CHECK(apply_hostname_request(R"({"hostname":"a"})", s));
  CHECK(apply_hostname_request("{\"hostname\":\"" + std::string(63, 'a') + "\"}", s));
}

static void test_hostname_request_rejects_bad_names() {
  const Settings a = changed();
  for (const char* body : {R"({"hostname":""})", R"({"hostname":"-mic"})", R"({"hostname":"mic-"})",
                           R"({"hostname":"my mic"})", R"({"hostname":"mic_2"})", R"({"hostname":"mic.local"})",
                           R"({"hostname":"méc"})", R"({"hostname":5})", R"({})", "nope"}) {
    Settings s = a;
    CHECK(!apply_hostname_request(body, s));
    CHECK(s.hostname == a.hostname);
  }
  Settings s = a;
  CHECK(!apply_hostname_request("{\"hostname\":\"" + std::string(64, 'a') + "\"}", s));
}

static void test_stored_bad_hostname_is_ignored() {
  Settings s = default_settings();
  CHECK(settings_from_json(R"({"hostname":"bad name"})", s));
  CHECK(s.hostname == "xiao-audio-sync");
  CHECK(settings_from_json(R"({"hostname":"Mic-3"})", s));
  CHECK(s.hostname == "mic-3");
}

static void test_wifi_request_sets_credentials() {
  Settings s = changed();
  CHECK(apply_wifi_request(R"({"ssid":"friend-net","password":"12345678"})", s));
  CHECK(s.ssid == "friend-net" && s.password == "12345678");
}

static void test_wifi_request_empty_password_same_ssid_keeps_password() {
  Settings s = changed();
  CHECK(apply_wifi_request(R"({"ssid":"kitchen-2g","password":""})", s));
  CHECK(s.password == "p\"ss word");
  CHECK(apply_wifi_request(R"({"ssid":"kitchen-2g"})", s));
  CHECK(s.password == "p\"ss word");
}

static void test_wifi_request_empty_password_new_ssid_is_open_network() {
  Settings s = changed();
  CHECK(apply_wifi_request(R"({"ssid":"cafe","password":""})", s));
  CHECK(s.ssid == "cafe" && s.password.empty());
}

static void test_wifi_request_rejects_bad_input() {
  const Settings a = changed();
  Settings s = a;
  CHECK(!apply_wifi_request("nope", s));
  CHECK(!apply_wifi_request(R"({"password":"12345678"})", s));
  CHECK(!apply_wifi_request(R"({"ssid":""})", s));
  CHECK(!apply_wifi_request(R"({"ssid":"123456789012345678901234567890123"})", s));  // 33 bytes
  CHECK(!apply_wifi_request(R"({"ssid":"x","password":"short"})", s));
  CHECK(!apply_wifi_request(std::string(R"({"ssid":"x","password":")") + std::string(64, 'a') + "\"}", s));
  CHECK(same(a, s));
}

static void test_round_trip_response_fields() {
  Settings a = default_settings();
  a.audio.riseMs = 40;
  a.audio.fallMs = 700;
  a.audio.scale = 1;
  Settings b = default_settings();
  CHECK(settings_from_json(settings_to_json(a, true), b));
  CHECK(b.audio.riseMs == 40);
  CHECK(b.audio.fallMs == 700);
  CHECK(b.audio.scale == 1);
}

static void test_clamps_rise_fall_scale() {
  Settings s = default_settings();
  CHECK(settings_from_json(R"({"audio":{"riseMs":5,"fallMs":10,"scale":7}})", s));
  CHECK(s.audio.riseMs == 10);
  CHECK(s.audio.fallMs == 50);
  CHECK(s.audio.scale == 3);
  CHECK(settings_from_json(R"({"audio":{"riseMs":9000,"fallMs":9000}})", s));
  CHECK(s.audio.riseMs == 500);
  CHECK(s.audio.fallMs == 2000);
}

// JSON as stored by the firmware before these keys existed.
static void test_old_json_keeps_defaults() {
  Settings s = default_settings();
  CHECK(settings_from_json(R"({"wifi":{"ssid":"x"},"hostname":"xiao-audio-sync","syncPort":11988,"unicast":[],)"
                           R"("audio":{"squelch":10,"gain":60,"agc":1,"inputLevel":128}})",
                           s));
  CHECK(s.audio.riseMs == 17);
  CHECK(s.audio.fallMs == 125);
  CHECK(s.audio.scale == 3);
  CHECK(s.sending);
}

static void test_preset_names_round_trip() {
  for (Response r : {Response::Calm, Response::Normal, Response::Lively, Response::Custom}) {
    Response back = Response::Custom;
    CHECK(response_from_name(response_name(r), &back));
    CHECK(back == r);
  }
  Response x;
  CHECK(!response_from_name("loud", &x));
}

static void test_presets_match() {
  AudioDsp::Params p;
  CHECK(match_response(p) == Response::Normal);
  apply_response(Response::Calm, p);
  CHECK(p.scale == 1 && p.riseMs == 50 && p.fallMs == 500);
  CHECK(match_response(p) == Response::Calm);
  apply_response(Response::Lively, p);
  CHECK(p.scale == 2 && p.riseMs == 10 && p.fallMs == 60);
  CHECK(match_response(p) == Response::Lively);
  apply_response(Response::Custom, p);
  CHECK(match_response(p) == Response::Lively);
  apply_response(Response::Normal, p);
  p.fallMs = 126;
  CHECK(match_response(p) == Response::Custom);
}

static void test_json_has_response_name() {
  Settings s = default_settings();
  CHECK(settings_to_json(s, false).find(R"("response":"normal")") != std::string::npos);
}

static void test_post_response_then_explicit() {
  Settings s = default_settings();
  CHECK(settings_from_json(R"({"response":"calm","audio":{"fallMs":300}})", s));
  CHECK(s.audio.scale == 1);
  CHECK(s.audio.riseMs == 50);
  CHECK(s.audio.fallMs == 300);
}

static void test_sending_false_round_trip() {
  Settings a = default_settings();
  CHECK(a.sending);
  a.sending = false;
  Settings b = default_settings();
  CHECK(settings_from_json(settings_to_json(a, false), b));
  CHECK(!b.sending);
}

static Settings configured() {
  Settings s = default_settings();
  s.ssid = "home";
  s.password = "secret-pass";
  s.hostname = "kitchen-mic";
  s.syncPort = 12000;
  s.unicastTargets = {"192.168.1.20"};
  s.bandCalDb[3] = 4.5f;
  s.barTrimDb[5] = -6.0f;
  s.eq[2].gainDb = 3.0f;
  return s;
}

static void test_export_has_no_wifi_or_passwords() {
  const std::string j = settings_export_json(configured());
  CHECK(j.find("wifi") == std::string::npos);
  CHECK(j.find("password") == std::string::npos);
  CHECK(j.find("secret-pass") == std::string::npos);
  CHECK(j.find("12000") != std::string::npos);
}

static void test_import_keeps_network() {
  Settings target = default_settings();
  target.ssid = "friend";
  target.password = "friend-pass";
  target.hostname = "xiao-audio-sync";
  CHECK(apply_import(R"({"wifi":{"ssid":"other","password":"other-pass"},"hostname":"other-name"})", target));
  CHECK(target.ssid == "friend");
  CHECK(target.password == "friend-pass");
  CHECK(target.hostname == "xiao-audio-sync");
}

static void test_import_applies_rest() {
  Settings target = default_settings();
  CHECK(apply_import(settings_export_json(configured()), target));
  CHECK(target.syncPort == 12000);
  CHECK(target.unicastTargets.size() == 1 && target.unicastTargets[0] == "192.168.1.20");
  CHECK_NEAR(target.bandCalDb[3], 4.5, 1e-4);
  CHECK_NEAR(target.barTrimDb[5], -6.0, 1e-4);
  CHECK_NEAR(target.eq[2].gainDb, 3.0, 1e-4);
}

static void test_import_clamps() {
  Settings target = default_settings();
  CHECK(apply_import(R"({"trim":[99]})", target));
  CHECK_NEAR(target.barTrimDb[0], 12.0, 1e-4);
}

static void test_import_bad_json_is_rejected() {
  Settings target = configured();
  const Settings before = target;
  CHECK(!apply_import("not json", target));
  CHECK(same(target, before));
}

static void test_reset_keep_network() {
  const Settings r = reset_settings(configured(), true);
  CHECK(r.ssid == "home");
  CHECK(r.password == "secret-pass");
  CHECK(r.hostname == "kitchen-mic");
  CHECK(r.syncPort == 11988);
  CHECK(r.unicastTargets.empty());
  CHECK(r.bandCalDb[3] == 0.0f);
  CHECK(r.barTrimDb[5] == 0.0f);
  CHECK(r.eq[2].gainDb == 0.0f);
}

static void test_reset_full() {
  CHECK(same(reset_settings(configured(), false), default_settings()));
}

static void test_balance_round_trip_and_clamp() {
  Settings s = default_settings();
  CHECK(settings_from_json(R"({"audio":{"balance":70,"balanceS":20}})", s));
  Settings b = default_settings();
  CHECK(settings_from_json(settings_to_json(s, false), b));
  CHECK(b.audio.balance == 70 && b.audio.balanceS == 20);
  CHECK(settings_from_json(R"({"audio":{"balance":150,"balanceS":2}})", s));
  CHECK(s.audio.balance == 100 && s.audio.balanceS == 5);
  CHECK(settings_from_json(R"({"audio":{"balanceS":99}})", s));
  CHECK(s.audio.balanceS == 60);
}

static void test_old_json_keeps_balance_off() {
  Settings s = default_settings();
  CHECK(settings_from_json(R"({"audio":{"squelch":10,"gain":60,"agc":1,"inputLevel":128,"riseMs":17}})", s));
  CHECK(s.audio.balance == 0);
  CHECK(s.audio.balanceS == 15);
}

static Settings with_mqtt() {
  Settings s = default_settings();
  s.mqtt.enabled = true;
  s.mqtt.host = "homeassistant.local";
  s.mqtt.port = 1884;
  s.mqtt.user = "xas";
  s.mqtt.password = "s3cret pw";
  s.mqtt.prefix = "ha";
  s.mqtt.musicOffDelayS = 120;
  return s;
}

static void test_mqtt_round_trip_without_password() {
  const Settings s = with_mqtt();
  Settings full = default_settings();
  CHECK(settings_from_json(settings_to_json(s, true), full));
  CHECK(same(full, s));  // NVS form keeps everything
  const std::string pub = settings_to_json(s, false);
  CHECK(pub.find("s3cret") == std::string::npos);
  Settings b = default_settings();
  CHECK(settings_from_json(pub, b));
  CHECK(b.mqtt.enabled && b.mqtt.host == "homeassistant.local" && b.mqtt.port == 1884 && b.mqtt.user == "xas" &&
        b.mqtt.prefix == "ha" && b.mqtt.musicOffDelayS == 120 && b.mqtt.password.empty());
  CHECK(settings_export_json(s).find("s3cret") == std::string::npos);
  Settings d = default_settings();
  CHECK(!d.mqtt.enabled && d.mqtt.port == 1883 && d.mqtt.prefix == "homeassistant" && d.mqtt.musicOffDelayS == 60);
}

static void test_mqtt_password_kept() {
  Settings s = with_mqtt();
  CHECK(apply_mqtt_request(R"({"enabled":true,"host":"homeassistant.local","user":"xas","password":"","port":1885})", s));
  CHECK(s.mqtt.password == "s3cret pw" && s.mqtt.port == 1885);
  CHECK(apply_mqtt_request(R"({"enabled":true,"host":"homeassistant.local","user":"xas","password":"new"})", s));
  CHECK(s.mqtt.password == "new");
  CHECK(apply_mqtt_request(R"({"enabled":true,"host":"broker.lan","user":"xas"})", s));
  CHECK(s.mqtt.password.empty());  // new broker: the old password does not follow
  Settings t = with_mqtt();
  CHECK(apply_import(settings_export_json(default_settings()), t));
  CHECK(t.mqtt.password == "s3cret pw");  // a restore never changes passwords
  Settings r = reset_settings(with_mqtt(), true);
  CHECK(!r.mqtt.enabled && r.mqtt.host.empty() && r.mqtt.password.empty());  // reset keeps only Wi-Fi and hostname
}

static void test_mqtt_clamps() {
  Settings s = with_mqtt();
  CHECK(apply_mqtt_request(R"({"enabled":true,"host":"b","musicOffDelayS":1})", s));
  CHECK(s.mqtt.musicOffDelayS == 5);
  CHECK(apply_mqtt_request(R"({"enabled":true,"host":"b","musicOffDelayS":99999})", s));
  CHECK(s.mqtt.musicOffDelayS == 3600);
  const Settings before = s;
  CHECK(!apply_mqtt_request(R"({"enabled":true,"host":"b","port":0})", s));
  CHECK(!apply_mqtt_request(R"({"enabled":true,"host":"b","port":70000})", s));
  CHECK(!apply_mqtt_request(std::string(R"({"enabled":true,"host":")") + std::string(65, 'h') + "\"}", s));
  CHECK(!apply_mqtt_request(R"({"enabled":true,"host":""})", s));  // enabled needs a broker
  CHECK(!apply_mqtt_request("not json", s));
  CHECK(same(s, before));
  CHECK(apply_mqtt_request(R"({"enabled":false,"host":""})", s));
  CHECK(!s.mqtt.enabled);
  CHECK(apply_mqtt_request(R"({"enabled":true,"host":"b","prefix":""})", s));
  CHECK(s.mqtt.prefix == "homeassistant");  // empty prefix: the HA default
  Settings j = default_settings();
  CHECK(settings_from_json(R"({"mqtt":{"port":0,"musicOffDelayS":2}})", j));
  CHECK(j.mqtt.port == 1 && j.mqtt.musicOffDelayS == 5);
}

TEST_MAIN(test_mqtt_round_trip_without_password(); test_mqtt_password_kept(); test_mqtt_clamps();
          test_balance_round_trip_and_clamp(); test_old_json_keeps_balance_off();
          test_export_has_no_wifi_or_passwords(); test_import_keeps_network(); test_import_applies_rest();
          test_import_clamps(); test_import_bad_json_is_rejected(); test_reset_keep_network(); test_reset_full();
          test_round_trip_response_fields(); test_clamps_rise_fall_scale(); test_old_json_keeps_defaults();
          test_preset_names_round_trip(); test_presets_match(); test_json_has_response_name();
          test_post_response_then_explicit(); test_sending_false_round_trip();
          test_wifi_request_sets_credentials(); test_wifi_request_empty_password_same_ssid_keeps_password();
          test_wifi_request_empty_password_new_ssid_is_open_network(); test_wifi_request_rejects_bad_input();
          test_defaults(); test_round_trip(); test_password_hidden_and_kept(); test_garbage_leaves_settings_unchanged();
          test_missing_keys_keep_values(); test_out_of_range_values_are_clamped(); test_unknown_filter_type_is_ignored();
          test_trim_is_clamped_and_partial_arrays_keep_the_rest(); test_noise_values_are_not_negative();
          test_hostname_request_accepts_and_lowercases(); test_hostname_request_rejects_bad_names();
          test_stored_bad_hostname_is_ignored();)
