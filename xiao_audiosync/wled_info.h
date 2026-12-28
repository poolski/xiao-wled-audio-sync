// Receiver status of a WLED board, from its /json/info (AudioReactive usermod entries in "u").
#pragma once
#include <string>

enum class RxStatus { Receiving, NoPackets, NotReceiveMode, NoAudioReactive, Unreachable };

// nameOut (optional) gets "name" if present. Bad JSON or missing keys give NoAudioReactive.
RxStatus parse_wled_info(const std::string& json, std::string* nameOut);

// "receiving", "no_packets", "not_receive", "no_audioreactive", "unreachable"
const char* rx_status_name(RxStatus s);
