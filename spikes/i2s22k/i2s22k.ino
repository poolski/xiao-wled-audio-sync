// Streams INMP441 audio over USB serial as binary frames:
//   0xA5 0x5A, uint16 LE sample count N, N x int16 LE samples (16 kHz mono)
#include <ESP_I2S.h>
#include <ESPAsyncWebServer.h>
AsyncWebServer server(80);

constexpr int8_t PIN_SCK = D1;  // GPIO0
constexpr int8_t PIN_WS = D0;   // GPIO1
constexpr int8_t PIN_SD = D2;   // GPIO25 (strapping pin; mic only drives it while clocked)

constexpr uint32_t SAMPLE_RATE = 22050;
constexpr size_t FRAME_SAMPLES = 256;

I2SClass i2s;
int32_t raw[FRAME_SAMPLES];
uint8_t frame[4 + FRAME_SAMPLES * 2];

void setup() {
  Serial.begin(115200);
  i2s.setPins(PIN_SCK, PIN_WS, -1, PIN_SD);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT)) {
    while (true) {
      Serial.println("ERROR: i2s.begin failed");
      delay(1000);
    }
  }
}

void loop() {
  size_t got = i2s.readBytes((char *)raw, sizeof(raw)) / sizeof(int32_t);
  if (got == 0) return;

  frame[0] = 0xA5;
  frame[1] = 0x5A;
  frame[2] = got & 0xFF;
  frame[3] = got >> 8;
  for (size_t i = 0; i < got; i++) {
    int16_t s = raw[i] >> 16;  // top 16 of the 24 data bits
    frame[4 + 2 * i] = s & 0xFF;
    frame[5 + 2 * i] = (s >> 8) & 0xFF;
  }
  Serial.write(frame, 4 + got * 2);
}
