// MQTT client (esp-mqtt) for Home Assistant: discovery, states and commands, from Settings::mqtt.
// The esp-mqtt task only queues incoming commands; mqtt_loop() applies them and publishes, in the main loop.
#pragma once
#include <cstdint>
#include <string>

void mqtt_begin();
// volumeSmth: the smoothed volume of the last sync output (0..255), for "level" and "music playing".
void mqtt_loop(uint32_t nowMs, float volumeSmth);
std::string mqtt_state();  // "off", "connecting", "connected" or "error: <text>"
