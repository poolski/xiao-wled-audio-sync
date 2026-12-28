// HTTP server: UI page, settings, calibration, live WebSocket, Wi-Fi provisioning, captive portal.
#pragma once

#include "app.h"

void web_begin();

// True once after /api/wifi saved new credentials; the main loop then calls net_credentials_changed().
bool web_take_wifi_change();

// True when the delay after a restart request (hostname, reset, firmware update) has passed; the main loop
// then restarts.
bool web_restart_due(uint32_t nowMs);

// Restarts the device about 1 s from now (through web_restart_due), as a restart from the UI does.
void web_request_restart();

// Sends a live frame to the WebSocket clients, if any. Main loop only.
void web_push_live(const LiveFrame& f);
