// Wi-Fi station + setup AP ("Xiao Audio Sync", captive portal) + mDNS, driven by NetPolicy.
#pragma once
#include <mutex>
#include <string>

#include "net_policy.h"
#include "settings.h"

constexpr const char* kSetupApSsid = "Xiao Audio Sync";

// settings is read under lock on every net_loop(); it must outlive the network code.
void net_begin(const Settings& settings, std::mutex& lock);
void net_loop();
void net_credentials_changed();  // call after changing ssid/password in settings
NetState net_state();
bool net_ap_running();
std::string net_ip();            // station IP when connected, else the AP IP, else ""
