// HTTP server: UI page, settings, calibration, live WebSocket, Wi-Fi provisioning, captive portal.
#pragma once

#include "app.h"

void web_begin();

// True once after /api/wifi saved new credentials; the main loop then calls net_credentials_changed().
bool web_take_wifi_change();

// Sends a live frame to the WebSocket clients, if any. Main loop only.
void web_push_live(const LiveFrame& f);
