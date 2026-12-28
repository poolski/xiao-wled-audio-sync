#include "mqtt.h"

#include <Arduino.h>
#include <WiFi.h>
#include <mqtt_client.h>

#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include "app.h"
#include "ha_mqtt.h"
#include "net.h"
#include "receivers.h"
#include "version.h"
#include "web.h"

namespace {
constexpr uint32_t kConfigCheckMs = 1000;
constexpr uint32_t kStateCheckMs = 250;
constexpr uint32_t kLevelMinMs = 1000;
constexpr uint32_t kDiagnosticsMs = 60000;

enum class Err : int { None, Unreachable, Refused, Auth };

constexpr size_t kMaxOutgoing = 64;

// The client handle is created and destroyed in the main loop and used by the publish task.
std::mutex clientLock;
esp_mqtt_client_handle_t client = nullptr;
TaskHandle_t pubTask = nullptr;
std::mutex outLock;
std::deque<HaMessage> outgoing;
MqttSettings active;  // config of the running client
std::string activeHost;
std::atomic<bool> running{false};  // a client exists (read by the web task)
std::atomic<bool> connected{false};
std::atomic<bool> justConnected{false};
std::atomic<int> lastError{(int)Err::None};

std::mutex queueLock;
std::vector<std::pair<std::string, std::string>> queue;  // incoming topic, payload

std::map<std::string, std::string> published;  // state topic -> last payload sent
MusicDetector music;

bool same_config(const MqttSettings& a, const MqttSettings& b) {
  return a.enabled == b.enabled && a.host == b.host && a.port == b.port && a.user == b.user &&
         a.password == b.password && a.prefix == b.prefix;
}

void on_event(void*, esp_event_base_t, int32_t id, void* data) {
  auto* e = static_cast<esp_mqtt_event_handle_t>(data);
  switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
      lastError = (int)Err::None;
      connected = true;
      justConnected = true;
      break;
    case MQTT_EVENT_DISCONNECTED:
      connected = false;
      break;
    case MQTT_EVENT_DATA:
      // Commands are short; ignore messages split over several events.
      if (e->current_data_offset == 0 && e->data_len == e->total_data_len && e->data_len <= 256) {
        std::lock_guard<std::mutex> g(queueLock);
        if (queue.size() < 16) queue.emplace_back(std::string(e->topic, e->topic_len), std::string(e->data, e->data_len));
      }
      break;
    case MQTT_EVENT_ERROR:
      if (e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
        const auto rc = e->error_handle->connect_return_code;
        lastError = (int)(rc == MQTT_CONNECTION_REFUSE_BAD_USERNAME || rc == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED
                              ? Err::Auth
                              : Err::Refused);
      } else {
        lastError = (int)Err::Unreachable;
      }
      break;
    default:
      break;
  }
}

void stop_client() {
  if (!client) return;
  {
    std::lock_guard<std::mutex> g(clientLock);
    esp_mqtt_client_destroy(client);
    client = nullptr;
  }
  {
    std::lock_guard<std::mutex> g(outLock);
    outgoing.clear();
  }
  running = false;
  connected = false;
  justConnected = false;
}

void start_client(const MqttSettings& m, const std::string& host) {
  static std::string willTopic, clientId;
  willTopic = ha_availability_topic(host);
  clientId = host;
  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.hostname = m.host.c_str();
  cfg.broker.address.port = m.port;
  cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
  cfg.credentials.client_id = clientId.c_str();
  if (!m.user.empty()) cfg.credentials.username = m.user.c_str();
  if (!m.password.empty()) cfg.credentials.authentication.password = m.password.c_str();
  cfg.session.keepalive = 30;
  cfg.session.last_will.topic = willTopic.c_str();
  cfg.session.last_will.msg = "offline";
  cfg.session.last_will.qos = 1;
  cfg.session.last_will.retain = 1;
  cfg.buffer.size = 1024;
  cfg.buffer.out_size = 1536;  // discovery configs are up to about 700 bytes
  {
    std::lock_guard<std::mutex> g(clientLock);
    client = esp_mqtt_client_init(&cfg);
  }
  if (!client) {
    lastError = (int)Err::Unreachable;
    return;
  }
  esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, on_event, nullptr);
  esp_mqtt_client_start(client);
  running = true;
  Serial.printf("mqtt: connecting to %s:%u\n", m.host.c_str(), (unsigned)m.port);
}

// esp-mqtt sends enqueued messages at one per second (its poll interval), so a separate task sends them with
// esp_mqtt_client_publish(). That call can block on a bad network; the main loop and the sync never wait for it.
void publish_task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    for (;;) {
      HaMessage m;
      {
        std::lock_guard<std::mutex> g(outLock);
        if (outgoing.empty()) break;
        m = std::move(outgoing.front());
        outgoing.pop_front();
      }
      std::lock_guard<std::mutex> g(clientLock);
      if (client && connected)
        esp_mqtt_client_publish(client, m.topic.c_str(), m.payload.c_str(), (int)m.payload.size(), 0, m.retain);
    }
  }
}

void publish(const std::string& topic, const std::string& payload, bool retain) {
  {
    std::lock_guard<std::mutex> g(outLock);
    if (outgoing.size() >= kMaxOutgoing) outgoing.pop_front();
    outgoing.push_back(HaMessage{topic, payload, retain});
  }
  if (pubTask) xTaskNotifyGive(pubTask);
}

// Publishes payload on the state topic of entity if it differs from the last one sent.
void publish_state(const char* entity, const std::string& payload, bool retain = true) {
  const std::string topic = ha_state_topic(activeHost, entity);
  auto it = published.find(topic);
  if (it != published.end() && it->second == payload) return;
  published[topic] = payload;
  publish(topic, payload, retain);
}

void announce() {
  publish(ha_availability_topic(activeHost), "online", true);
  for (const HaMessage& m : ha_discovery(activeHost, active.prefix, XAS_VERSION)) publish(m.topic, m.payload, m.retain);
  published.clear();  // send every state again
}

void publish_diagnostics(uint32_t nowMs) {
  publish(ha_state_topic(activeHost, "rssi"), std::to_string(WiFi.RSSI()), false);
  publish(ha_state_topic(activeHost, "ip"), net_ip(), true);
  publish(ha_state_topic(activeHost, "uptime"), std::to_string(nowMs / 1000), false);
  publish(ha_state_topic(activeHost, "version"), XAS_VERSION, true);
}

void handle_commands() {
  std::vector<std::pair<std::string, std::string>> cmds;
  {
    std::lock_guard<std::mutex> g(queueLock);
    cmds.swap(queue);
  }
  for (const auto& [topic, payload] : cmds) {
    if (topic == active.prefix + "/status") {  // Home Assistant restarted: send discovery and states again
      if (payload == "online") announce();
      continue;
    }
    CmdResult r;
    {
      std::lock_guard<std::mutex> g(app_settings_lock());
      r = apply_ha_command(topic, payload, activeHost, app_settings());
    }
    if (r == CmdResult::Ok) app_settings_changed();
    if (r == CmdResult::Restart) web_request_restart();
    if (r == CmdResult::Invalid) Serial.printf("mqtt: ignored \"%s\" on %s\n", payload.c_str(), topic.c_str());
  }
}
}  // namespace

void mqtt_begin() { xTaskCreate(publish_task, "mqttpub", 4096, nullptr, 1, &pubTask); }

void mqtt_loop(uint32_t nowMs, float volumeSmth) {
  static uint32_t lastConfig = 0, lastState = 0, lastLevel = 0, lastDiag = 0;
  static Settings snap;

  if (nowMs - lastConfig >= kConfigCheckMs || !lastConfig) {
    lastConfig = nowMs | 1;
    std::string host;
    {
      std::lock_guard<std::mutex> g(app_settings_lock());
      snap = app_settings();
    }
    const bool want = snap.mqtt.enabled && !snap.mqtt.host.empty() && net_state() == NetState::Connected;
    if (client && (!want || !same_config(snap.mqtt, active) || snap.hostname != activeHost)) {
      Serial.println("mqtt: stopping");
      stop_client();
    }
    if (!snap.mqtt.enabled) lastError = (int)Err::None;
    if (want && !client) {
      active = snap.mqtt;
      activeHost = snap.hostname;
      lastError = (int)Err::None;
      start_client(active, activeHost);
    }
  }
  if (!client) return;

  if (justConnected.exchange(false)) {
    Serial.println("mqtt: connected");
    esp_mqtt_client_subscribe(client, (activeHost + "/+/set").c_str(), 0);
    esp_mqtt_client_subscribe(client, (active.prefix + "/status").c_str(), 0);
    announce();
    lastDiag = 0;
  }
  handle_commands();

  if (nowMs - lastState < kStateCheckMs) return;
  lastState = nowMs;
  {
    std::lock_guard<std::mutex> g(app_settings_lock());
    const Settings& s = app_settings();
    snap.sending = s.sending;
    snap.audio = s.audio;
    snap.mqtt.musicOffDelayS = s.mqtt.musicOffDelayS;
  }
  music.update(nowMs, volumeSmth, snap.mqtt.musicOffDelayS);
  if (!connected) return;

  publish_state("sending", snap.sending ? "ON" : "OFF");
  publish_state("response", response_name(match_response(snap.audio)));
  publish_state("gain", std::to_string(snap.audio.gain));
  publish_state("squelch", std::to_string(snap.audio.squelch));
  publish_state("agc", ha_agc_name(snap.audio.agcMode));
  publish_state("music", music.playing() ? "ON" : "OFF");
  int ok = 0, total = 0;
  receivers_count(&ok, &total);
  publish_state("receivers", std::to_string(ok));
  if (nowMs - lastLevel >= kLevelMinMs) {
    lastLevel = nowMs;
    publish_state("level", std::to_string((int)(volumeSmth + 0.5f)), false);
  }
  if (!lastDiag || nowMs - lastDiag >= kDiagnosticsMs) {
    lastDiag = nowMs | 1;
    publish_diagnostics(nowMs);
  }
}

std::string mqtt_state() {
  if (connected) return "connected";
  switch ((Err)lastError.load()) {
    case Err::Auth:
      return "error: wrong user name or password";
    case Err::Refused:
      return "error: the broker refused the connection";
    case Err::Unreachable:
      return "error: cannot reach the broker";
    case Err::None:
    default:
      return running ? "connecting" : "off";
  }
}
