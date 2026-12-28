// Settings persistence in NVS (namespace "keniaudio", one JSON blob).
#pragma once
#include "settings.h"

// Missing or unreadable settings give default_settings().
Settings load_settings();
void save_settings(const Settings& s);
