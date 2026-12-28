#include "web.h"

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <WiFi.h>

#include <atomic>
#include <string>

#include "net.h"
#include "settings_store.h"
#include "sync_sender.h"
#include "web_assets.h"

namespace {
AsyncWebServer server(80);
Settings* cfg = nullptr;
std::mutex* cfgLock = nullptr;
std::atomic<bool> wifiChanged{false};
constexpr size_t kMaxBody = 2048;

const char* state_name(NetState s) {
  switch (s) {
    case NetState::Connected:
      return "connected";
    case NetState::SetupAp:
      return "setup_ap";
    case NetState::Connecting:
    default:
      return "connecting";
  }
}

void send_json(AsyncWebServerRequest* req, int code, const JsonDocument& doc) {
  std::string out;
  serializeJson(doc, out);
  req->send(code, "application/json", out.c_str());
}

void send_error(AsyncWebServerRequest* req, int code, const char* message) {
  JsonDocument doc;
  doc["error"] = message;
  send_json(req, code, doc);
}

// Registers a POST handler that receives the whole body as a string.
void on_json_post(const char* path, void (*handler)(AsyncWebServerRequest*, const std::string&)) {
  server.on(
      path, HTTP_POST,
      [handler](AsyncWebServerRequest* req) {
        auto* body = static_cast<std::string*>(req->_tempObject);
        if (!body) {
          send_error(req, 400, "empty body");
          return;
        }
        handler(req, *body);
        delete body;
        req->_tempObject = nullptr;
      },
      nullptr,
      [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
        if (total > kMaxBody) return;
        if (index == 0) {
          delete static_cast<std::string*>(req->_tempObject);
          req->_tempObject = new std::string();
        }
        static_cast<std::string*>(req->_tempObject)->append(reinterpret_cast<const char*>(data), len);
      });
}

void handle_status(AsyncWebServerRequest* req) {
  JsonDocument doc;
  {
    std::lock_guard<std::mutex> g(*cfgLock);
    doc["ssid"] = cfg->ssid;
    doc["hostname"] = cfg->hostname;
  }
  doc["state"] = state_name(net_state());
  doc["ip"] = net_ip();
  doc["ap"] = net_ap_running();
  doc["radioMode"] = (int)WiFi.getMode();  // 1 station, 2 AP, 3 both
  doc["apSsid"] = kSetupApSsid;
  if (WiFi.status() == WL_CONNECTED) {
    doc["rssi"] = WiFi.RSSI();
    doc["channel"] = WiFi.channel();
  }
  doc["packets"] = sync_sender_packets_sent();
  doc["uptime"] = millis() / 1000;
  send_json(req, 200, doc);
}

// Async scan: the first call starts it, later calls return the result when it is ready.
void handle_scan(AsyncWebServerRequest* req) {
  JsonDocument doc;
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    doc["scanning"] = true;
  } else if (n < 0) {
    WiFi.scanNetworks(true);
    doc["scanning"] = true;
  } else {
    JsonArray list = doc["networks"].to<JsonArray>();
    for (int i = 0; i < n; i++) {
      if (WiFi.SSID(i).isEmpty()) continue;
      JsonObject o = list.add<JsonObject>();
      o["ssid"] = WiFi.SSID(i);
      o["rssi"] = WiFi.RSSI(i);
      o["band"] = WiFi.channel(i) > 14 ? "5 GHz" : "2.4 GHz";
      o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    }
    WiFi.scanDelete();
    doc["scanning"] = false;
  }
  send_json(req, 200, doc);
}

void handle_wifi(AsyncWebServerRequest* req, const std::string& body) {
  {
    std::lock_guard<std::mutex> g(*cfgLock);
    if (!apply_wifi_request(body, *cfg)) {
      send_error(req, 400, "SSID must be 1-32 characters; password empty or 8-63 characters");
      return;
    }
    save_settings(*cfg);
  }
  wifiChanged = true;
  JsonDocument doc;
  doc["ok"] = true;
  send_json(req, 200, doc);
}

// Phones probe fixed URLs (generate_204, hotspot-detect.html, ...) to find a captive portal; on the setup
// AP every unknown request is sent to the UI.
void handle_not_found(AsyncWebServerRequest* req) {
  if (net_ap_running() && req->client()->localIP() == WiFi.softAPIP()) {
    req->redirect("http://" + WiFi.softAPIP().toString() + "/");
    return;
  }
  req->send(404, "text/plain", "not found");
}
}  // namespace

void web_begin(Settings& settings, std::mutex& lock) {
  cfg = &settings;
  cfgLock = &lock;
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    AsyncWebServerResponse* res = req->beginResponse(200, "text/html", INDEX_HTML_GZ, sizeof(INDEX_HTML_GZ));
    res->addHeader("Content-Encoding", "gzip");
    res->addHeader("Cache-Control", "no-cache");
    req->send(res);
  });
  server.on("/api/status", HTTP_GET, handle_status);
  server.on("/api/scan", HTTP_GET, handle_scan);
  on_json_post("/api/wifi", handle_wifi);
  server.onNotFound(handle_not_found);
  server.begin();
}

bool web_take_wifi_change() { return wifiChanged.exchange(false); }
