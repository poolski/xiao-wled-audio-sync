#include "mqtt.h"

#include <Arduino.h>
#include <WiFi.h>
#include <mqtt_client.h>

#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

#include "app.h"
#include "ha_mqtt.h"
#include "net.h"
#include "receivers.h"
#include "version.h"
#include "web.h"

// Threads: the main loop decides what the client should be (Want) and makes the state messages; the "mqtt"
// task owns the esp-mqtt client (start, stop, subscribe, publish), because these calls can block for
// seconds when the broker is slow or unreachable and the main loop sends the sync every 22 ms. The esp-mqtt
// event task only sets flags and queues incoming messages.
namespace {
constexpr uint32_t kConfigCheckMs = 1000;
constexpr uint32_t kStateCheckMs = 250;
constexpr uint32_t kLevelMinMs = 1000;
constexpr uint32_t kDiagnosticsMs = 60000;
constexpr size_t kMaxOutgoing = 64;

enum class Err : int { None, Unreachable, Refused, Auth };

struct Want {
  bool on = false;
  MqttSettings m;
  std::string host;
};

struct Incoming {
  std::string topic, payload;
  bool retain;
};

bool same_config(const MqttSettings& a, const MqttSettings& b) {
  return a.enabled == b.enabled && a.host == b.host && a.port == b.port && a.user == b.user &&
         a.password == b.password && a.prefix == b.prefix;
}

bool same_want(const Want& a, const Want& b) { return a.on == b.on && a.host == b.host && same_config(a.m, b.m); }

// Shared between the tasks.
TaskHandle_t task = nullptr;
std::mutex wantLock;
Want want;
std::atomic<uint32_t> wantGen{0};
std::atomic<bool> running{false};
std::atomic<bool> connected{false};
std::atomic<bool> justConnected{false};
std::atomic<bool> announceRequested{false};
std::atomic<bool> resendStates{false};
std::atomic<int> lastError{(int)Err::None};
std::mutex inLock;
std::vector<Incoming> incoming;
std::mutex outLock;
std::deque<HaMessage> outgoing;

// Owned by the mqtt task.
esp_mqtt_client_handle_t client = nullptr;
Want active;
uint32_t activeGen = 0;

// Owned by the main loop.
Want posted;
std::map<std::string, std::string> published;  // state topic -> last payload sent
MusicDetector music;

void wake() {
  if (task) xTaskNotifyGive(task);
}

void on_event(void*, esp_event_base_t, int32_t id, void* data) {
  auto* e = static_cast<esp_mqtt_event_handle_t>(data);
  switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
      lastError = (int)Err::None;
      connected = true;
      justConnected = true;
      wake();
      break;
    case MQTT_EVENT_DISCONNECTED:
      connected = false;
      break;
    case MQTT_EVENT_DATA:
      // Commands are short; ignore messages split over several events.
      if (e->current_data_offset == 0 && e->data_len == e->total_data_len && e->data_len <= 256) {
        std::lock_guard<std::mutex> g(inLock);
        if (incoming.size() < 16)
          incoming.push_back({std::string(e->topic, e->topic_len), std::string(e->data, e->data_len), e->retain});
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

// ---- mqtt task ----

void task_stop() {
  if (!client) return;
  Serial.println("mqtt: stopping");
  // A clean disconnect does not trigger the last will, so say "offline" first.
  if (connected) esp_mqtt_client_publish(client, ha_availability_topic(active.host).c_str(), "offline", 0, 0, 1);
  esp_mqtt_client_destroy(client);
  client = nullptr;
  running = false;
  connected = false;
  justConnected = false;
  std::lock_guard<std::mutex> g(outLock);
  outgoing.clear();
}

void task_start() {
  static std::string willTopic, clientId;
  willTopic = ha_availability_topic(active.host);
  clientId = active.host;
  const MqttSettings& m = active.m;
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
  cfg.task.priority = 2;       // below the audio task (5); the default is 5
  lastError = (int)Err::None;
  client = esp_mqtt_client_init(&cfg);
  if (!client) {
    lastError = (int)Err::Unreachable;
    return;
  }
  esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, on_event, nullptr);
  esp_mqtt_client_start(client);
  running = true;
  Serial.printf("mqtt: connecting to %s:%u\n", m.host.c_str(), (unsigned)m.port);
}

void task_publish(const HaMessage& m) {
  // esp_mqtt_client_enqueue() would send at one message per second (the esp-mqtt poll interval).
  if (client && connected)
    esp_mqtt_client_publish(client, m.topic.c_str(), m.payload.c_str(), (int)m.payload.size(), 0, m.retain);
}

void task_announce() {
  task_publish({ha_availability_topic(active.host), "online", true});
  for (const HaMessage& m : ha_discovery(active.host, active.m.prefix, XAS_VERSION)) task_publish(m);
  resendStates = true;  // the main loop sends every state again
}

void mqtt_task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    if (wantGen != activeGen) {
      Want w;
      {
        std::lock_guard<std::mutex> g(wantLock);
        w = want;
        activeGen = wantGen;
      }
      if (client && !same_want(w, active)) task_stop();
      if (w.on && !client) {
        active = w;
        task_start();
      }
      if (!w.on) lastError = (int)Err::None;
    }
    if (client && justConnected.exchange(false)) {
      Serial.println("mqtt: connected");
      esp_mqtt_client_subscribe(client, (active.host + "/+/set").c_str(), 0);
      esp_mqtt_client_subscribe(client, (active.m.prefix + "/status").c_str(), 0);
      task_announce();
    }
    if (client && announceRequested.exchange(false)) task_announce();
    for (;;) {
      HaMessage m;
      {
        std::lock_guard<std::mutex> g(outLock);
        if (outgoing.empty()) break;
        m = std::move(outgoing.front());
        outgoing.pop_front();
      }
      task_publish(m);
    }
  }
}

// ---- main loop ----

void publish(const std::string& topic, const std::string& payload, bool retain) {
  {
    std::lock_guard<std::mutex> g(outLock);
    if (outgoing.size() >= kMaxOutgoing) outgoing.pop_front();
    outgoing.push_back(HaMessage{topic, payload, retain});
  }
  wake();
}

// Publishes payload on the state topic of entity if it differs from the last one sent.
void publish_state(const char* entity, const std::string& payload, bool retain = true) {
  const std::string topic = ha_state_topic(posted.host, entity);
  auto it = published.find(topic);
  if (it != published.end() && it->second == payload) return;
  published[topic] = payload;
  publish(topic, payload, retain);
}

void publish_diagnostics(uint32_t nowMs) {
  publish(ha_state_topic(posted.host, "rssi"), std::to_string(WiFi.RSSI()), false);
  publish(ha_state_topic(posted.host, "ip"), net_ip(), true);
  publish(ha_state_topic(posted.host, "uptime"), std::to_string(nowMs / 1000), false);
  publish(ha_state_topic(posted.host, "version"), XAS_VERSION, true);
}

void handle_commands() {
  std::vector<Incoming> cmds;
  {
    std::lock_guard<std::mutex> g(inLock);
    cmds.swap(incoming);
  }
  for (const Incoming& in : cmds) {
    if (in.topic == posted.m.prefix + "/status") {  // Home Assistant restarted: send discovery and states again
      if (in.payload == "online") {
        announceRequested = true;
        wake();
      }
      continue;
    }
    CmdResult r;
    {
      std::lock_guard<std::mutex> g(app_settings_lock());
      r = apply_ha_command(in.topic, in.payload, posted.host, app_settings(), in.retain);
    }
    if (r == CmdResult::Ok) app_settings_changed();
    if (r == CmdResult::Restart) web_request_restart();
    if (r == CmdResult::Invalid)
      Serial.printf("mqtt: ignored \"%s\" on %s%s\n", in.payload.c_str(), in.topic.c_str(), in.retain ? " (retained)" : "");
  }
}
}  // namespace

void mqtt_begin() { xTaskCreate(mqtt_task, "mqtt", 6144, nullptr, 1, &task); }

void mqtt_loop(uint32_t nowMs, float volumeSmth) {
  static uint32_t lastConfig = 0, lastState = 0, lastLevel = 0, lastDiag = 0;
  static Settings snap;

  if (!lastConfig || nowMs - lastConfig >= kConfigCheckMs) {
    lastConfig = nowMs | 1;
    {
      std::lock_guard<std::mutex> g(app_settings_lock());
      snap = app_settings();
    }
    Want w;
    w.on = snap.mqtt.enabled && !snap.mqtt.host.empty() && net_state() == NetState::Connected;
    w.m = snap.mqtt;
    w.host = snap.hostname;
    if (!same_want(w, posted)) {
      posted = w;
      published.clear();
      {
        std::lock_guard<std::mutex> g(wantLock);
        want = w;
        ++wantGen;
      }
      wake();
    }
  }
  if (!posted.on) return;

  handle_commands();
  if (resendStates.exchange(false)) {
    published.clear();
    lastDiag = 0;
  }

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
