#include "net.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>

namespace {
const Settings* cfg = nullptr;
std::mutex* cfgLock = nullptr;
NetPolicy policy;
DNSServer dns;
bool apRunning = false;
bool mdnsRunning = false;
std::string hostname;

void start_ap() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(kSetupApSsid);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", WiFi.softAPIP());
  apRunning = true;
  Serial.printf("net: setup AP \"%s\" at %s\n", kSetupApSsid, WiFi.softAPIP().toString().c_str());
}

void stop_ap() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apRunning = false;
  Serial.println("net: setup AP stopped");
}
}  // namespace

void net_begin(const Settings& settings, std::mutex& lock) {
  cfg = &settings;
  cfgLock = &lock;
  {
    std::lock_guard<std::mutex> g(lock);
    hostname = settings.hostname;
  }
  WiFi.persistent(false);
  WiFi.setHostname(hostname.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);  // NetPolicy owns retries
  // The default fast scan joins the first access point with the SSID, even a distant one (seen: -95 dBm,
  // 4-way handshake timeouts for minutes). A full scan joins the strongest.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  // Why a connect attempt failed or a connection dropped (to diagnose slow rejoins, e.g. with the AP on).
  WiFi.onEvent(
      [](WiFiEvent_t, WiFiEventInfo_t info) {
        const auto reason = (wifi_err_reason_t)info.wifi_sta_disconnected.reason;
        Serial.printf("net: station disconnected, reason %d (%s), rssi %d, setup AP %s\n", (int)reason,
                      WiFi.disconnectReasonName(reason), info.wifi_sta_disconnected.rssi, apRunning ? "on" : "off");
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

void net_loop() {
  std::string ssid, password;
  {
    std::lock_guard<std::mutex> g(*cfgLock);
    ssid = cfg->ssid;
    password = cfg->password;
  }
  const bool connected = WiFi.status() == WL_CONNECTED;
  const NetActions a =
      policy.update(NetInputs{millis(), !ssid.empty(), connected, apRunning ? (int)WiFi.softAPgetStationNum() : 0});

  if (a.apOn && !apRunning) start_ap();
  if (!a.apOn && apRunning) stop_ap();
  if (a.connectNow) {
    Serial.printf("net: connecting to \"%s\"\n", ssid.c_str());
    WiFi.disconnect(false, false);
    WiFi.begin(ssid.c_str(), password.empty() ? nullptr : password.c_str());
  }
  if (apRunning) dns.processNextRequest();

  if (connected && !mdnsRunning) {
    mdnsRunning = MDNS.begin(hostname.c_str());
    if (mdnsRunning) MDNS.addService("http", "tcp", 80);
    Serial.printf("net: connected, ip %s, rssi %d, channel %d, http://%s.local/\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI(), WiFi.channel(), hostname.c_str());
  } else if (!connected && mdnsRunning) {
    MDNS.end();
    mdnsRunning = false;
    Serial.println("net: disconnected");
  }
}

void net_credentials_changed() { policy.credentials_changed(); }

NetState net_state() { return policy.state(); }

bool net_ap_running() { return apRunning; }

std::string net_ip() {
  if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString().c_str();
  if (apRunning) return WiFi.softAPIP().toString().c_str();
  return "";
}
