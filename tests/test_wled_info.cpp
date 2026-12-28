// Parsing of WLED /json/info for the receivers panel.
#include <string>

#include "check.h"
#include "wled_info.h"

// Real /json/info of a QuinLED Dig-Octa with WLED 16.0.1 and its own mic, in send mode (from Kyrill,
// 2026-12-28; MAC, BSSID, device ID and IP replaced).
static const std::string kSendMode = R"json({"ver":"16.0.1","vid":2605010,"cn":"Niji","release":"Dig-Octa-ESP32-8L","repo":"intermittech/QuinLED-Firmware","deviceId":"000000000000000000000000000000000000000000","leds":{"count":264,"pwr":120,"fps":0,"maxpwr":4000,"maxseg":32,"bootps":1,"matrix":{"w":8,"h":33},"seglc":[0],"lc":0,"rgbw":true,"wv":0,"cct":0},"str":false,"name":"kitchen-wall-02","udpport":21324,"simplifiedui":false,"live":false,"liveseg":-1,"lm":"","lip":"","ws":1,"fxcount":220,"palcount":75,"cpalcount":0,"umpalcount":3,"cpalmax":129,"umpalnames":["AudioReactive: Ratio","AudioReactive: Hue","AudioReactive: Spectrum"],"maps":[{"id":0}],"wifi":{"bssid":"00:11:22:33:44:55","rssi":-73,"signal":54,"channel":11,"ap":true},"fs":{"u":28,"t":983,"pmt":0},"ndc":2,"arch":"esp32","core":"4.4.8.240628","clock":240,"flash":16,"lwip":0,"bootloaderSHA256":"0000000000000000000000000000000000000000000000000000000000000000","freeheap":86988,"uptime":32792,"time":"1970-1-1, 09:06:32","um":[32,13,39],"u":{"AudioReactive":["<button class=\"btn btn-xs\" onclick=\"requestJson({AudioReactive:{enabled:false}});\"><i class=\"icons on\">&#xe08f;</i></button>"],"Audio Input Level":["<div class=\"slider\"><div class=\"sliderwrap il\"><input class=\"noslide\" onchange=\"requestJson({AudioReactive:{inputLevel:parseInt(this.value)}});\" oninput=\"updateTrail(this);\" max=255 min=0 type=\"range\" value=128 /><div class=\"sliderdisplay\"></div></div></div>"],"Audio Source":["I2S digital"," - peak  44%"],"Sound Processing":["running"],"Manual Gain":[1.31,"x"],"UDP Sound Sync":["send mode"," v2"],"MultiRelay":["1"," relays"]},"opt":79,"brand":"QuinLED","product":"Dig-Octa-ESP32-8L","mac":"001122334455","ip":"192.168.1.12"})json";

// The same board as a receiver: "u" as WLED 16.0.1 builds it (audio_reactive.cpp lines 1828-1903).
static std::string with_u(const std::string& u) {
  return R"({"ver":"16.0.1","name":"kitchen-wall-01","u":)" + u + "}";
}

static void test_parse_send_mode_sample() {
  std::string name;
  CHECK(parse_wled_info(kSendMode, &name) == RxStatus::NotReceiveMode);
  CHECK(name == "kitchen-wall-02");
}

static void test_parse_receiving() {
  std::string name;
  CHECK(parse_wled_info(with_u(R"({"AudioReactive":["<button>"],"Audio Source":["UDP sound sync"," - receiving"],)"
                                R"("UDP Sound Sync":["receive mode"," v2"]})"),
                         &name) == RxStatus::Receiving);
  CHECK(name == "kitchen-wall-01");
}

static void test_parse_receive_idle() {
  CHECK(parse_wled_info(with_u(R"({"Audio Source":["UDP sound sync"," - idle"],"UDP Sound Sync":["receive mode"]})"),
                        nullptr) == RxStatus::NoPackets);
  CHECK(parse_wled_info(
            with_u(R"({"Audio Source":["UDP sound sync"," - no connection"],"UDP Sound Sync":["receive mode"]})"),
            nullptr) == RxStatus::NoPackets);
}

static void test_parse_off() {
  CHECK(parse_wled_info(with_u(R"({"UDP Sound Sync":["off"]})"), nullptr) == RxStatus::NotReceiveMode);
}

static void test_parse_audioreactive_disabled() {
  // WLED adds only the on/off button while the usermod is disabled.
  CHECK(parse_wled_info(with_u(R"({"AudioReactive":["<button>"]})"), nullptr) == RxStatus::NoAudioReactive);
}

static void test_parse_missing_u() {
  CHECK(parse_wled_info(R"({"ver":"16.0.1","name":"x"})", nullptr) == RxStatus::NoAudioReactive);
}

static void test_parse_wrong_types() {
  CHECK(parse_wled_info(with_u(R"({"UDP Sound Sync":5})"), nullptr) == RxStatus::NoAudioReactive);
  CHECK(parse_wled_info(with_u(R"({"UDP Sound Sync":[5]})"), nullptr) == RxStatus::NoAudioReactive);
  CHECK(parse_wled_info(with_u(R"({"UDP Sound Sync":["receive mode"],"Audio Source":"x"})"), nullptr) ==
        RxStatus::NoPackets);
  CHECK(parse_wled_info(R"({"u":[]})", nullptr) == RxStatus::NoAudioReactive);
}

static void test_parse_bad_json() {
  std::string name = "keep";
  CHECK(parse_wled_info("<html>", &name) == RxStatus::NoAudioReactive);
  CHECK(parse_wled_info("", nullptr) == RxStatus::NoAudioReactive);
}

static void test_status_names() {
  CHECK(std::string(rx_status_name(RxStatus::Receiving)) == "receiving");
  CHECK(std::string(rx_status_name(RxStatus::NoPackets)) == "no_packets");
  CHECK(std::string(rx_status_name(RxStatus::NotReceiveMode)) == "not_receive");
  CHECK(std::string(rx_status_name(RxStatus::NoAudioReactive)) == "no_audioreactive");
  CHECK(std::string(rx_status_name(RxStatus::Unreachable)) == "unreachable");
}

TEST_MAIN(test_parse_send_mode_sample(); test_parse_receiving(); test_parse_receive_idle(); test_parse_off();
          test_parse_audioreactive_disabled(); test_parse_missing_u(); test_parse_wrong_types(); test_parse_bad_json();
          test_status_names();)
