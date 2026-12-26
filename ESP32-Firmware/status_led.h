// Status LED: heartbeat flashes, upload results and the SOS signal.
#pragma once
#include <Arduino.h>

enum LedPattern : uint8_t {
  LED_NONE,          // only heartbeat flashes
  LED_UPLOAD_OK,     // 2 quick blinks
  LED_UPLOAD_ERROR,  // fast blinking for 5 s
  LED_SOS            // SOS in Morse code, 3 times (~20 s); other patterns do not interrupt it
};

void setupLed();                              // includes a short self-test
void startLedPattern(LedPattern pattern);     // may be called from any task
void flashLedForBeat(unsigned long beatMillis);
void updateLed();                             // call often, never blocks
