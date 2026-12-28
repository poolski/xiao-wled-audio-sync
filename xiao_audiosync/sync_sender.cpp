#include "sync_sender.h"

#include <WiFi.h>
#include <WiFiUdp.h>

namespace {
WiFiUDP udp;
uint16_t syncPort = 11988;
std::vector<IPAddress> targets;
uint32_t sent = 0;
const IPAddress kMulticast(239, 0, 0, 1);

void send_to(const IPAddress& ip, const AudioSyncPacket& p) {
  if (udp.beginPacket(ip, syncPort)) {
    udp.write(reinterpret_cast<const uint8_t*>(&p), sizeof(p));
    if (udp.endPacket()) sent++;
  }
}
}  // namespace

void sync_sender_begin(uint16_t port) { syncPort = port; }

void sync_sender_set_unicast(const std::vector<std::string>& ips) {
  targets.clear();
  for (const std::string& s : ips) {
    IPAddress ip;
    if (ip.fromString(s.c_str())) targets.push_back(ip);
  }
}

void sync_sender_send(const AudioSyncPacket& p) {
  if (WiFi.status() != WL_CONNECTED) return;
  send_to(kMulticast, p);
  for (const IPAddress& ip : targets) send_to(ip, p);
}

uint32_t sync_sender_packets_sent() { return sent; }
