#include "oled_screen.h"
#include "i2c_bus.h"
#include "measurement_window.h"
#include "motion_sensor.h"
#include "pulse_sensor.h"
#include "secrets.h"
#include "shared_state.h"
#include "temperature_sensor.h"
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>

static const int NO_RESET_PIN = -1;
static const unsigned long HEART_DOT_MS = 200;  // the dot stays filled this long after a beat

static Adafruit_SSD1306 oled(128, 64, &Wire, NO_RESET_PIN);
static bool screenConnected = false;

bool isScreenConnected() { return screenConnected; }

void setupScreen() {
  uint8_t address = 0;
  if (deviceAnswers(OLED_ADDRESS))                address = OLED_ADDRESS;
  else if (deviceAnswers(OLED_ALTERNATE_ADDRESS)) address = OLED_ALTERNATE_ADDRESS;

  if (address == 0) {
    Serial.println("[OLED] NOT FOUND. Check VCC, GND, SDA, SCL (match by label).");
    return;
  }

  const bool resetScreen = true;
  const bool restartWire = false;  // the library would restart Wire on the default pins
  if (!oled.begin(SSD1306_SWITCHCAPVCC, address, resetScreen, restartWire)) {
    Serial.println("[OLED] found but failed to start (out of memory?)");
    return;
  }
  screenConnected = true;
  Serial.printf("[OLED] ready at 0x%02X\n", address);

  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.println("Starting...");
  oled.display();
}

void showSensorCheck() {
  if (!screenConnected) return;
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.println("Sensor check");
  oled.println();
  oled.printf("Heart:  %s\n", pulseStatus.connected    ? "OK" : "MISSING");
  oled.printf("Temp:   %s\n", skinTempStatus.connected ? "OK" : "MISSING");
  oled.printf("Motion: %s\n", motionStatus.connected   ? "OK" : "MISSING");
  oled.println();
  oled.printf("WiFi: %s\n", WIFI_SSID);
  oled.display();
  delay(2000);
}

// ---------- Parts of the main screen, top to bottom ----------

// Network status, number of buffered readings and a heart dot that fills on each beat
static void drawHeader() {
  oled.setCursor(0, 0);
  oled.print(networkLabel());
  if (bufferedReadingCount > 0) oled.printf(" buf%d", bufferedReadingCount);

  bool justBeat = pulseStatus.averageBpm > 0 &&
                  millis() - pulseStatus.lastBeatMillis < HEART_DOT_MS;
  if (justBeat) oled.fillCircle(122, 4, 4, SSD1306_WHITE);
  else          oled.drawCircle(122, 4, 4, SSD1306_WHITE);
}

static void drawPausedMessage() {
  oled.setTextSize(2);
  oled.setCursor(0, 20);
  oled.println("PAUSED");
  oled.setTextSize(1);
  oled.setCursor(0, 44);
  oled.println("Resume from the");
  oled.println("dashboard");
}

static void drawHeartRate() {
  oled.setCursor(0, 12);
  if (!pulseStatus.connected) {
    oled.print("pulse sensor missing");
    return;
  }
  oled.setTextSize(3);
  if (!isFingerOn())                    oled.print("--");
  else if (pulseStatus.averageBpm == 0) oled.print("..");
  else                                  oled.print(pulseStatus.averageBpm);

  oled.setTextSize(1);
  oled.setCursor(64, 14);
  oled.print("BPM");
}

// Seconds until the current window is sent
static void drawCountdown() {
  uint32_t elapsedSeconds = (millis() - currentWindow.startMillis) / 1000;
  uint32_t secondsLeft = elapsedSeconds < windowSeconds ? windowSeconds - elapsedSeconds : 0;
  oled.setCursor(64, 28);
  oled.printf("send %2lus", (unsigned long)secondsLeft);
}

static void drawHint() {
  oled.setCursor(0, 40);
  if (pulseStatus.connected && !isFingerOn()) oled.print("place finger");
  else if (isFingerOn() && isMoving())        oled.print("hold still");
}

static void drawSkinTemperature() {
  oled.setCursor(0, 48);
  oled.print("Skin   ");
  if (!skinTempStatus.connected)          oled.print("missing");
  else if (isnan(skinTempStatus.celsius)) oled.print("error");
  else                                    oled.printf("%.1f C", skinTempStatus.celsius);
}

static void drawMotion() {
  oled.setCursor(0, 56);
  oled.print("Motion ");
  if (!motionStatus.connected)       oled.print("missing");
  else if (!motionStatus.lastReadOk) oled.print("error");
  else                               oled.print(isMoving() ? "moving" : "still");
}

void drawScreen() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);

  drawHeader();
  if (monitoringPaused) {
    drawPausedMessage();
  } else {
    drawHeartRate();
    drawCountdown();
    drawHint();
    drawSkinTemperature();
    drawMotion();
  }
  oled.display();
}
