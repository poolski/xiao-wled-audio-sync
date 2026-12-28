// All user settings, and their JSON form (used for NVS storage and the web API).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "audio_dsp.h"
#include "eq.h"

struct Settings {
  std::string ssid;
  std::string password;
  std::string hostname = "keni-audio";
  uint16_t syncPort = 11988;
  std::vector<std::string> unicastTargets;
  AudioDsp::Params audio;
  EqFilter eq[kEqFilters];
  float bandCalDb[kBands];
};

Settings default_settings();

std::string settings_to_json(const Settings& s, bool includePassword);

// Merges the keys present in json into inOut, clamping values to their valid ranges.
// Returns false and leaves inOut unchanged if json is not a JSON object.
bool settings_from_json(const std::string& json, Settings& inOut);
