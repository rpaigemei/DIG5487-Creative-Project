/*

Neo the Comfort Cat

Neo is a crocheted cat, made with african flower patches, with sound reactive lights instide and capacitive touch patches.
This project is meant to represent the feeling of anxiety (represented by the lights) while having something or someone 
to calm you down (represented by the cat). The lights respond to the noise level in the environment. In its calm state, 
blue lights slowly pulse. As the room gets louder, the lights will change to red, through a purple transition and the 
pulsing becomes faster. When the lights reach red, it is at its most panicked state. When a person pets the cat at one 
of its touch sensors, the lights will slowly return to its calm state. I used off-white and tie-dye acrylic yarn to make 
the patches that make up most of the body. The patches that serve as touch patches are crocheted fully with the tie-dye 
yarn and conductive thread. I used the Motion Sparkle Mini and Neopixel lights for the interaction and output.

*/


// SPDX-FileCopyrightText: 2025 Liz Clark for Adafruit Industries
// SPDX-License-Identifier: MIT
//
// Sound-Reactive Blue→Purple→Red NeoPixel Color that holds peak,
// with capacitive-touch fade-to-blue reset and pulsing (Sparkle Motion Mini / ESP32)

#include <Arduino.h>
#include <driver/i2s.h>
#include <Adafruit_NeoPixel.h>

// ---------------------------
// Configuration
// ---------------------------
#define I2S_SAMPLE_RATE   16000
#define I2S_SAMPLE_BITS   I2S_BITS_PER_SAMPLE_16BIT
#define I2S_PORT          I2S_NUM_0
#define I2S_BCLK_PIN      23
#define I2S_WS_PIN        10
#define I2S_DATA_IN_PIN   9

#define BLOCK_1 33
#define BLOCK_2 32
#define NUM_PIXELS 60

#define TOUCH_GPIO 27
#define TOUCH_HOLD_MS 500
#define FADE_DURATION_MS 10000

Adafruit_NeoPixel STRIP_1(NUM_PIXELS, BLOCK_1, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel STRIP_2(NUM_PIXELS, BLOCK_2, NEO_GRB + NEO_KHZ800);

// ---------------------------
// Globals
// ---------------------------
float heldT = 0.0;   // 0 = blue, 1 = red
bool fading = false;
unsigned long fadeStart = 0;
float startT = 0.0;

// ---------------------------
// I2S setup
// ---------------------------
void i2sInit() {
  i2s_config_t i2s_config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = I2S_SAMPLE_RATE,
    .bits_per_sample = I2S_SAMPLE_BITS,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_I2S_MSB,
    .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
    .dma_buf_count = 4,
    .dma_buf_len = 512,
    .use_apll = false,
    .tx_desc_auto_clear = false,
    .fixed_mclk = 0
  };

  i2s_pin_config_t pin_config = {
    .bck_io_num = I2S_BCLK_PIN,
    .ws_io_num = I2S_WS_PIN,
    .data_out_num = I2S_PIN_NO_CHANGE,
    .data_in_num = I2S_DATA_IN_PIN
  };

  i2s_driver_install(I2S_PORT, &i2s_config, 0, nullptr);
  i2s_set_pin(I2S_PORT, &pin_config);
}

// ---------------------------
// Pulse Helper
// ---------------------------
float getPulseMultiplier(float t) {
  // Pulse period in milliseconds
  float minPeriod = 2000; // slowest at blue
  float maxPeriod = 500;  // fastest at red
  float period = minPeriod + (maxPeriod - minPeriod) * t;
  float phase = (millis() % (int)period) / period; // 0..1
  float pulse = 0.7 + 0.3 * sin(phase * 2 * PI);   // scale 0.7..1.0
  return pulse;
}

// ---------------------------
// Set LED Color with Pulse
// ---------------------------
void setStripsColor(float t, float pulseT) {
  t = constrain(t, 0.0, 1.0);
  pulseT = constrain(pulseT, 0.0, 1.0);

  uint8_t r, g, b;
  if (t < 0.5) {
    float tt = t / 0.5;
    r = (uint8_t)(128 * tt);
    g = 0;
    b = (uint8_t)(255 - 127 * tt);
  } else {
    float tt = (t - 0.5) / 0.5;
    r = (uint8_t)(128 + 127 * tt);
    g = 0;
    b = (uint8_t)(128 * (1.0 - tt));
  }

  // Apply pulse using pulseT
  float pulse = getPulseMultiplier(pulseT);
  r = (uint8_t)(r * pulse);
  g = (uint8_t)(g * pulse);
  b = (uint8_t)(b * pulse);

  uint32_t color = STRIP_1.Color(r, g, b);
  for (uint16_t i = 0; i < STRIP_1.numPixels(); i++) STRIP_1.setPixelColor(i, color);
  STRIP_1.show();
  for (uint16_t i = 0; i < STRIP_2.numPixels(); i++) STRIP_2.setPixelColor(i, color);
  STRIP_2.show();
}

// ---------------------------
// Setup
// ---------------------------
void setup() {
  Serial.begin(115200);
  while (!Serial) delay(10);
  Serial.println("Sparkle Motion Mini - Blue→Purple→Red with Pulse & Fade Fix");

  STRIP_1.begin();
  STRIP_2.begin();
  STRIP_1.setBrightness(100);
  STRIP_2.setBrightness(100);

  i2sInit();

  setStripsColor(heldT, heldT);
}

// ---------------------------
// Loop
// ---------------------------
void loop() {
  const int bufferLen = 256;
  int16_t buffer[bufferLen];
  size_t bytesRead = 0;
  i2s_read(I2S_PORT, (void*)buffer, bufferLen * sizeof(int16_t), &bytesRead, portMAX_DELAY);

  uint32_t avg = 0;
  for (int i = 0; i < bufferLen; i++) avg += abs(buffer[i]);
  avg /= bufferLen;

  float newT = map(avg, 75, 1250, 0, 1000) / 1000.0;
  newT = constrain(newT, 0.0, 1.0);

  if (newT > heldT && !fading) {
    heldT = newT;
    Serial.printf("New peak! avg=%lu t=%.3f\n", avg, heldT);
  }

  // Touch handling
  static unsigned long touchStart = 0;
  static bool touching = false;
  int touchVal = touchRead(TOUCH_GPIO);
  bool touchedNow = (touchVal < 400);

  // Serial.println(touchVal);

  if (touchedNow && !touching) {
    touching = true;
    touchStart = millis();
  } else if (!touchedNow && touching) {
    touching = false;
  }

  if (touching && (millis() - touchStart > TOUCH_HOLD_MS) && !fading) {
    Serial.println("Touch reset → starting fade to blue");
    fading = true;
    fadeStart = millis();
    startT = heldT; // store color at fade start
  }
  
  // Fade animation
  float displayT = heldT;
  float pulseT = heldT; // default pulse speed when not fading

  if (fading) {
    unsigned long elapsed = millis() - fadeStart;

    if (elapsed >= FADE_DURATION_MS) {
      fading = false;
      heldT = 0.0;
      displayT = 0.0;

      // ⭐ pulse fully off at end of fade
      pulseT = 0.0;

    } else {
      float tNorm = (float)elapsed / FADE_DURATION_MS;

      // Color fades toward blue
      displayT = startT * (1.0 - tNorm);
      heldT    = displayT;

      // ⭐ stop pulse during fade
      pulseT = 0.0;
    }
  }

  setStripsColor(displayT, pulseT);
  delay(20);
}
