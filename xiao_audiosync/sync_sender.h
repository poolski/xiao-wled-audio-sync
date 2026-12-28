// Sends WLED V2 sound-sync packets to multicast 239.0.0.1 and to optional unicast targets.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "sync_packet.h"

void sync_sender_begin(uint16_t port);
void sync_sender_set_unicast(const std::vector<std::string>& ips);
void sync_sender_send(const AudioSyncPacket& p);
uint32_t sync_sender_packets_sent();
