// HTTP server: UI page, status, Wi-Fi scan and provisioning, captive-portal redirect.
#pragma once
#include <mutex>

#include "settings.h"

// settings is shared with the main loop and guarded by lock.
void web_begin(Settings& settings, std::mutex& lock);

// True once after /api/wifi saved new credentials; the main loop then calls net_credentials_changed().
bool web_take_wifi_change();
