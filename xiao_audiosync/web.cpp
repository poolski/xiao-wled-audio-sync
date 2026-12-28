#include "web.h"

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <Update.h>
#include <WiFi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>

#include "app.h"
#include "mqtt.h"
#include "net.h"
#include "receivers.h"
#include "settings_store.h"
#include "sync_sender.h"
#include "version.h"
#include "web_assets.h"

namespace {
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
std::atomic<bool> wifiChanged{false};
std::atomic<uint32_t> restartAtMs{0};  // 0: no restart requested
constexpr size_t kMaxBody = 4096;  // a settings backup is about 1.5 KB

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

void request_restart() { restartAtMs = millis() + 1000 | 1; }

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
    std::lock_guard<std::mutex> g(app_settings_lock());
    doc["ssid"] = app_settings().ssid;
    doc["hostname"] = app_settings().hostname;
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
  doc["version"] = XAS_VERSION;
  int rxOk = 0, rxTotal = 0;
  receivers_count(&rxOk, &rxTotal);
  doc["receivers"]["ok"] = rxOk;
  doc["receivers"]["total"] = rxTotal;
  doc["mqtt"] = mqtt_state();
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

void handle_get_settings(AsyncWebServerRequest* req) {
  std::string json;
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    json = settings_to_json(app_settings(), false);
  }
  req->send(200, "application/json", json.c_str());
}

// Wi-Fi and hostname are not changed here: Wi-Fi has its own endpoint, the hostname needs a restart.
// The same rule applies to a backup restore, so both use apply_import.
void handle_post_settings(AsyncWebServerRequest* req, const std::string& body) {
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    if (!apply_import(body, app_settings())) {
      send_error(req, 400, "invalid JSON");
      return;
    }
  }
  app_settings_changed();
  handle_get_settings(req);
}

void handle_export(AsyncWebServerRequest* req) {
  std::string json;
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    json = settings_export_json(app_settings());
  }
  AsyncWebServerResponse* res = req->beginResponse(200, "application/json", json.c_str());
  res->addHeader("Content-Disposition", "attachment; filename=\"xiao-audio-sync-settings.json\"");
  req->send(res);
}

// {"keepNetwork":true} keeps Wi-Fi and hostname. The settings are saved at once, then the device restarts.
void handle_reset(AsyncWebServerRequest* req, const std::string& body) {
  JsonDocument in;
  if (deserializeJson(in, body) || !in.is<JsonObject>()) {
    send_error(req, 400, "invalid JSON");
    return;
  }
  const bool keepNetwork = in["keepNetwork"] | true;
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    app_settings() = reset_settings(app_settings(), keepNetwork);
    save_settings(app_settings());
  }
  request_restart();
  JsonDocument doc;
  doc["ok"] = true;
  send_json(req, 200, doc);
}

void handle_info(AsyncWebServerRequest* req) {
  JsonDocument doc;
  doc["sampleRate"] = AudioDsp::kSampleRate;
  JsonArray ref = doc["pinkRef"].to<JsonArray>();
  for (int b = 0; b < kBands; b++) ref.add(pink_reference_db()[b]);
  JsonArray edges = doc["bandBins"].to<JsonArray>();
  for (int b = 0; b < kBands; b++) {
    JsonArray e = edges.add<JsonArray>();
    e.add(band_ranges()[b].from);
    e.add(band_ranges()[b].to);
  }
  send_json(req, 200, doc);
}

const char* cal_state_name(Calibrator::State s) {
  switch (s) {
    case Calibrator::State::Running:
      return "running";
    case Calibrator::State::Done:
      return "done";
    case Calibrator::State::Error:
      return "error";
    case Calibrator::State::Idle:
    default:
      return "idle";
  }
}

void handle_cal_status(AsyncWebServerRequest* req) {
  const CalStatus c = app_calibration_status();
  JsonDocument doc;
  doc["state"] = cal_state_name(c.state);
  doc["progress"] = c.progress;
  doc["message"] = c.message;
  doc["mode"] = c.mode == Calibrator::Mode::Silence ? "silence" : "pink";
  send_json(req, 200, doc);
}

void handle_wifi(AsyncWebServerRequest* req, const std::string& body) {
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    if (!apply_wifi_request(body, app_settings())) {
      send_error(req, 400, "SSID must be 1-32 characters; password empty or 8-63 characters");
      return;
    }
    save_settings(app_settings());
  }
  wifiChanged = true;
  JsonDocument doc;
  doc["ok"] = true;
  send_json(req, 200, doc);
}

// The DHCP and mDNS names are set at start, so a new hostname takes effect after a restart. The delay
// lets the reply reach the browser first.
void handle_hostname(AsyncWebServerRequest* req, const std::string& body) {
  std::string name;
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    if (!apply_hostname_request(body, app_settings())) {
      send_error(req, 400, "Name must be 1-63 characters: letters, digits and '-', not at the start or end");
      return;
    }
    save_settings(app_settings());
    name = app_settings().hostname;
  }
  request_restart();
  JsonDocument doc;
  doc["ok"] = true;
  doc["hostname"] = name;
  send_json(req, 200, doc);
}

// Firmware upload (multipart, field "file"). Update writes to the inactive OTA slot; the new image runs
// after the restart and is marked valid by app_loop after 60 s (rollback otherwise).
AsyncWebServerRequest* updateOwner = nullptr;  // the request that holds Update; async_tcp task only
bool updateFailed = false;

void handle_update_chunk(AsyncWebServerRequest* req, const String&, size_t index, uint8_t* data, size_t len,
                         bool final) {
  if (index == 0) {
    if (updateOwner) return;  // another upload is running
    updateOwner = req;
    req->onDisconnect([req]() {
      if (updateOwner != req) return;
      if (Update.isRunning()) Update.abort();
      updateOwner = nullptr;
    });
    updateFailed = !Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
    Serial.printf("ota: upload started%s\n", updateFailed ? ", begin failed" : "");
  }
  if (req != updateOwner || updateFailed) return;
  if (Update.write(data, len) != len) updateFailed = true;
  if (final && !updateFailed && !Update.end(true)) updateFailed = true;
}

void handle_update_done(AsyncWebServerRequest* req) {
  if (!updateOwner) {
    send_error(req, 400, "no firmware file in the request");
    return;
  }
  if (req != updateOwner) {
    send_error(req, 409, "another firmware upload is running");
    return;
  }
  updateOwner = nullptr;
  if (updateFailed || !Update.isFinished()) {
    String err = Update.errorString();
    if (Update.isRunning()) Update.abort();
    Serial.printf("ota: failed: %s\n", err.c_str());
    send_error(req, 400, err.c_str());
    return;
  }
  Serial.println("ota: image written, restarting");
  request_restart();
  JsonDocument doc;
  doc["ok"] = true;
  send_json(req, 200, doc);
}

void handle_mqtt(AsyncWebServerRequest* req, const std::string& body) {
  bool ok;
  std::string out;
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    ok = apply_mqtt_request(body, app_settings());
    if (ok) out = settings_to_json(app_settings(), false);
  }
  if (!ok) {
    send_error(req, 400, "invalid MQTT settings");
    return;
  }
  app_settings_changed();
  req->send(200, "application/json", out.c_str());
}

void handle_receivers(AsyncWebServerRequest* req) {
  uint32_t ageMs = 0;
  const std::vector<Receiver> list = receivers_list(&ageMs);
  JsonDocument doc;
  if (ageMs == UINT32_MAX) doc["ageMs"] = nullptr;
  else doc["ageMs"] = ageMs;
  JsonArray arr = doc["list"].to<JsonArray>();
  for (const Receiver& r : list) {
    JsonObject o = arr.add<JsonObject>();
    o["name"] = r.name;
    o["ip"] = r.ip;
    o["status"] = rx_status_name(r.status);
  }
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

void web_begin() {
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    AsyncWebServerResponse* res = req->beginResponse(200, "text/html", INDEX_HTML_GZ, sizeof(INDEX_HTML_GZ));
    res->addHeader("Content-Encoding", "gzip");
    res->addHeader("Cache-Control", "no-cache");
    req->send(res);
  });
  server.on("/api/status", HTTP_GET, handle_status);
  server.on("/api/scan", HTTP_GET, handle_scan);
  on_json_post("/api/wifi", handle_wifi);
  on_json_post("/api/hostname", handle_hostname);
  server.on("/api/info", HTTP_GET, handle_info);
  // A handler for "/x" also matches "/x/...", so the longer paths go first.
  server.on("/api/settings/export", HTTP_GET, handle_export);
  on_json_post("/api/settings/import", handle_post_settings);
  server.on("/api/settings", HTTP_GET, handle_get_settings);
  on_json_post("/api/settings", handle_post_settings);
  on_json_post("/api/reset", handle_reset);
  server.on("/api/update", HTTP_POST, handle_update_done, handle_update_chunk);
  server.on("/api/receivers/scan", HTTP_POST, [](AsyncWebServerRequest* req) {
    receivers_scan_now();
    handle_receivers(req);
  });
  server.on("/api/receivers", HTTP_GET, handle_receivers);
  on_json_post("/api/mqtt", handle_mqtt);
  server.on("/api/calibrate", HTTP_GET, handle_cal_status);
  server.on("/api/calibrate/silence", HTTP_POST, [](AsyncWebServerRequest* req) {
    app_calibration_start(Calibrator::Mode::Silence);
    handle_cal_status(req);
  });
  server.on("/api/calibrate/start", HTTP_POST, [](AsyncWebServerRequest* req) {
    app_calibration_start(Calibrator::Mode::Pink);
    handle_cal_status(req);
  });
  server.on("/api/calibrate/reset", HTTP_POST, [](AsyncWebServerRequest* req) {
    app_calibration_reset();
    handle_cal_status(req);
  });
  server.addHandler(&ws);
  server.onNotFound(handle_not_found);
  server.begin();
}

bool web_take_wifi_change() { return wifiChanged.exchange(false); }

void web_request_restart() { request_restart(); }

bool web_restart_due(uint32_t nowMs) {
  const uint32_t at = restartAtMs;
  return at != 0 && (int32_t)(nowMs - at) >= 0;
}

void web_push_live(const LiveFrame& f) {
  static uint32_t lastCleanup = 0;
  if (millis() - lastCleanup > 1000) {
    lastCleanup = millis();
    ws.cleanupClients(4);
  }
  if (ws.count() == 0 || !ws.availableForWriteAll()) return;
  JsonDocument doc;
  JsonArray b = doc["b"].to<JsonArray>();
  for (int i = 0; i < kBands; i++) b.add(f.out.bands[i]);
  JsonArray e = doc["e"].to<JsonArray>();
  for (int i = 0; i < kBands; i++) e.add(serialized(String(f.energy[i], 1)));
  doc["v"] = serialized(String(f.out.sampleSmth, 1));
  doc["p"] = f.out.peak;
  doc["f"] = (int)f.out.fftMajorPeak;
  std::string out;
  serializeJson(doc, out);
  ws.textAll(out.c_str(), out.size());
}
