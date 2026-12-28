// All user settings, and their JSON form (used for NVS storage and the web API).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "audio_dsp.h"
#include "eq.h"

// MQTT client for Home Assistant (discovery under prefix). The password is never sent to the web UI.
struct MqttSettings {
  bool enabled = false;
  std::string host;
  uint16_t port = 1883;
  std::string user;
  std::string password;
  std::string prefix = "homeassistant";
  uint16_t musicOffDelayS = 60;  // "music playing" turns off after this much quiet
};

struct Settings {
  std::string ssid;
  std::string password;
  std::string hostname = "xiao-audio-sync";
  uint16_t syncPort = 11988;
  std::vector<std::string> unicastTargets;
  AudioDsp::Params audio;
  EqFilter eq[kEqFilters];
  float bandCalDb[kBands];
  float barTrimDb[kBands];  // applied to the sent 0..255 bars, before their limit
  float noiseFloor[kBands];  // band energies measured in silence (AudioDsp::noise_measurements); 0: not measured
  float noiseLevel = 0;      // peak smoothed level in silence, for a squelch suggestion
  bool sending = true;       // false: pause, no sync packets
  MqttSettings mqtt;
};

// Bar response presets (smoothing times and scaling mode). Custom: values that match no preset.
enum class Response { Calm, Normal, Lively, Custom };
void apply_response(Response r, AudioDsp::Params& p);  // Custom changes nothing
Response match_response(const AudioDsp::Params& p);
const char* response_name(Response r);  // "calm", "normal", "lively", "custom"
bool response_from_name(const std::string& name, Response* out);

Settings default_settings();

std::string settings_to_json(const Settings& s, bool includePassword);

// Merges the keys present in json into inOut, clamping values to their valid ranges.
// Returns false and leaves inOut unchanged if json is not a JSON object.
bool settings_from_json(const std::string& json, Settings& inOut);

// Applies a Wi-Fi form post {"ssid":..., "password":...}. An empty or missing password keeps the stored
// one if the SSID is unchanged (the UI never sees the password), and means an open network otherwise.
// Returns false and leaves inOut unchanged for an SSID outside 1..32 bytes or a password outside 8..63.
bool apply_wifi_request(const std::string& json, Settings& inOut);

// Applies {"hostname":...}. The name is lowercased and must be one DNS label (RFC 1123): 1..63 of a-z,
// 0-9 and '-', not starting or ending with '-'. Returns false and leaves inOut unchanged otherwise.
bool apply_hostname_request(const std::string& json, Settings& inOut);

// Applies the MQTT form {"enabled","host","port","user","password","prefix","musicOffDelayS"}. An empty or
// missing password keeps the stored one if host and user are unchanged, and means no password otherwise.
// musicOffDelayS is clamped to 5..3600; an empty prefix means "homeassistant". Returns false and leaves
// inOut unchanged for bad JSON, a port outside 1..65535, a host over 64 bytes, or enabled without a host.
bool apply_mqtt_request(const std::string& json, Settings& inOut);

// Settings for a backup file: settings_to_json without the Wi-Fi block and without any password.
std::string settings_export_json(const Settings& s);

// Restores a backup: merges like settings_from_json, but keeps Wi-Fi, hostname and passwords (Wi-Fi, MQTT).
// Returns false and leaves inOut unchanged if json is not a JSON object.
bool apply_import(const std::string& json, Settings& inOut);

// Default settings; with keepNetwork, the Wi-Fi credentials and hostname of cur are kept.
Settings reset_settings(const Settings& cur, bool keepNetwork);
