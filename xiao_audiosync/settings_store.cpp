#include "settings_store.h"

#include <Preferences.h>

namespace {
constexpr const char* kNamespace = "keniaudio";
constexpr const char* kKey = "json";
}  // namespace

Settings load_settings() {
  Settings s = default_settings();
  Preferences prefs;
  if (!prefs.begin(kNamespace, true)) return s;
  const String json = prefs.getString(kKey, "");
  prefs.end();
  if (json.length() > 0) settings_from_json(std::string(json.c_str()), s);
  return s;
}

void save_settings(const Settings& s) {
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) return;
  prefs.putString(kKey, settings_to_json(s, true).c_str());
  prefs.end();
}
