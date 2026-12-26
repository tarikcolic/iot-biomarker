#include "status_led.h"
#include "settings.h"

static const uint32_t BEAT_FLASH_MS = 60;

static const uint32_t OK_BLINK_MS      = 100;  // 2 x (100 ms on, 100 ms off)
static const uint32_t OK_PATTERN_MS    = 400;
static const uint32_t ERROR_BLINK_MS   = 50;   // 10 Hz for 5 s
static const uint32_t ERROR_PATTERN_MS = 5000;

// SOS in Morse code, one character per time unit: dot = 1 unit on, dash = 3 on,
// 1 off inside a letter, 3 off between letters, 7 off before the repeat.
static const char     SOS_UNITS[]    = "10101" "000" "11101110111" "000" "10101" "0000000";
static const uint32_t SOS_UNIT_COUNT = sizeof(SOS_UNITS) - 1;
static const uint32_t SOS_UNIT_MS    = 200;
static const uint32_t SOS_REPEATS    = 3;
static const uint32_t SOS_PATTERN_MS = SOS_REPEATS * SOS_UNIT_COUNT * SOS_UNIT_MS;

// Set by networkTask, played by sensorTask
static volatile uint8_t  currentPattern   = LED_NONE;
static volatile uint32_t patternStartedAt = 0;

static unsigned long beatFlashEndsAt = 0;

void setupLed() {
  pinMode(LED_PIN, OUTPUT);
  for (int i = 0; i < 3; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(150);
    digitalWrite(LED_PIN, LOW);
    delay(150);
  }
}

void startLedPattern(LedPattern pattern) {
  if (currentPattern == LED_SOS && pattern != LED_SOS) return;
  patternStartedAt = millis();
  currentPattern = pattern;
}

void flashLedForBeat(unsigned long beatMillis) {
  beatFlashEndsAt = beatMillis + BEAT_FLASH_MS;
}

// Each blink is an "on" phase followed by an equally long "off" phase.
static bool isBlinkOn(uint32_t elapsedMs, uint32_t phaseMs) {
  return (elapsedMs / phaseMs) % 2 == 0;
}

void updateLed() {
  uint32_t elapsedMs = millis() - patternStartedAt;
  bool ledOn = false;

  if (currentPattern == LED_UPLOAD_OK) {
    if (elapsedMs >= OK_PATTERN_MS) currentPattern = LED_NONE;
    else                            ledOn = isBlinkOn(elapsedMs, OK_BLINK_MS);
  } else if (currentPattern == LED_UPLOAD_ERROR) {
    if (elapsedMs >= ERROR_PATTERN_MS) currentPattern = LED_NONE;
    else                               ledOn = isBlinkOn(elapsedMs, ERROR_BLINK_MS);
  } else if (currentPattern == LED_SOS) {
    if (elapsedMs >= SOS_PATTERN_MS) currentPattern = LED_NONE;
    else                             ledOn = SOS_UNITS[(elapsedMs / SOS_UNIT_MS) % SOS_UNIT_COUNT] == '1';
  }

  // Heartbeat flashes show only when no pattern is playing
  if (currentPattern == LED_NONE) {
    ledOn = beatFlashEndsAt != 0 && millis() < beatFlashEndsAt;
  }

  digitalWrite(LED_PIN, ledOn ? HIGH : LOW);

}
