// Status LED: heartbeat flashes and upload results.
#pragma once
#include <Arduino.h>

enum LedPattern : uint8_t {
  LED_NONE,          // only heartbeat flashes
  LED_UPLOAD_OK,     // 2 quick blinks
  LED_UPLOAD_ERROR   // fast blinking for 5 s
};

void setupLed();                              // includes a short self-test
void startLedPattern(LedPattern pattern);     // may be called from any task
void flashLedForBeat(unsigned long beatMillis);
void updateLed();                             // call often, never blocks
