#include "receivers.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include <atomic>

namespace {
constexpr uint32_t kScanIntervalMs = 5 * 60 * 1000;
constexpr uint32_t kPollIntervalMs = 30 * 1000;
constexpr uint16_t kHttpTimeoutMs = 2000;

const Settings* settingsPtr = nullptr;
std::mutex* settingsLockPtr = nullptr;

std::mutex listLock;
std::vector<Receiver> list;
uint32_t polledAtMs = 0;
bool polled = false;
std::atomic<bool> scanRequest{true};

struct Target {
  std::string ip;
  std::string name;   // from mDNS; empty for unicast targets
  uint16_t port = 80;  // from mDNS; WLED uses 80
};

std::vector<Target> find_boards() {
  std::vector<Target> out;
  const int n = MDNS.queryService("wled", "tcp");
  for (int i = 0; i < n; i++) {
    const IPAddress ip = MDNS.address(i);
    if (ip == IPAddress(0, 0, 0, 0)) continue;  // answer without an IPv4 address
    Target t{ip.toString().c_str(), MDNS.hostname(i).c_str(), MDNS.port(i)};
    bool dup = false;
    for (const Target& o : out) dup = dup || (o.ip == t.ip && o.port == t.port);
    if (!dup) out.push_back(t);
  }
  return out;
}

Receiver poll(const Target& t) {
  Receiver r{t.name.empty() ? t.ip : t.name, t.ip, RxStatus::Unreachable};
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);
  const std::string url = "http://" + t.ip + ":" + std::to_string(t.port) + "/json/info";
  if (!http.begin(client, url.c_str())) return r;
  if (http.GET() == 200) {
    std::string name;
    r.status = parse_wled_info(http.getString().c_str(), &name);
    if (!name.empty()) r.name = name;
  }
  http.end();
  return r;
}

void task(void*) {
  std::vector<Target> found;
  uint32_t scannedAt = 0, lastPoll = 0;
  bool everPolled = false;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500));
    if (WiFi.status() != WL_CONNECTED) continue;
    const uint32_t now = millis();
    const bool scan = scanRequest.exchange(false) || (now - scannedAt >= kScanIntervalMs && everPolled);
    if (scan) {
      // mDNS answers are not reliable: a board that a scan misses stays while it still answers HTTP.
      std::vector<Target> fresh = find_boards();
      std::vector<Target> merged = fresh;
      {
        std::lock_guard<std::mutex> g(listLock);
        for (const Target& old : found) {
          bool inFresh = false, reachable = false;
          for (const Target& t : fresh) inFresh = inFresh || (t.ip == old.ip && t.port == old.port);
          for (const Receiver& r : list) reachable = reachable || (r.ip == old.ip && r.status != RxStatus::Unreachable);
          if (!inFresh && reachable) merged.push_back(old);
        }
      }
      found = std::move(merged);
      scannedAt = millis();
    }
    if (!scan && everPolled && now - lastPoll < kPollIntervalMs) continue;

    std::vector<Target> targets = found;
    {
      std::lock_guard<std::mutex> g(*settingsLockPtr);
      for (const std::string& ip : settingsPtr->unicastTargets) {
        bool dup = false;
        for (const Target& t : targets) dup = dup || t.ip == ip;
        if (!dup) targets.push_back({ip, "", 80});
      }
    }
    std::vector<Receiver> results;
    for (const Target& t : targets) results.push_back(poll(t));
    lastPoll = millis();
    everPolled = true;
    std::lock_guard<std::mutex> g(listLock);
    list = std::move(results);
    polledAtMs = lastPoll;
    polled = true;
  }
}
}  // namespace

void receivers_begin(const Settings& settings, std::mutex& lock) {
  settingsPtr = &settings;
  settingsLockPtr = &lock;
  xTaskCreate(task, "receivers", 8192, nullptr, 1, nullptr);
}

void receivers_scan_now() { scanRequest = true; }

std::vector<Receiver> receivers_list(uint32_t* ageMs) {
  std::lock_guard<std::mutex> g(listLock);
  if (ageMs) *ageMs = polled ? millis() - polledAtMs : UINT32_MAX;
  return list;
}

void receivers_count(int* receiving, int* total) {
  std::lock_guard<std::mutex> g(listLock);
  int ok = 0;
  for (const Receiver& r : list) ok += r.status == RxStatus::Receiving;
  if (receiving) *receiving = ok;
  if (total) *total = (int)list.size();
}
