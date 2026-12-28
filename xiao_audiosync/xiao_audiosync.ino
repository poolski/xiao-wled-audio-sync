// XIAO ESP32-C5 + INMP441 -> WLED V2 audio sync sender. See app.cpp.
#include <Arduino.h>

#include "app.h"

void setup() {
  Serial.begin(115200);
  delay(500);
  app_begin();
}

void loop() {
  app_loop();
  delay(1);
}
