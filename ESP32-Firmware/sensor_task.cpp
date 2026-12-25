#include "sensor_task.h"
#include "measurement_window.h"
#include "motion_sensor.h"
#include "oled_screen.h"
#include "pulse_sensor.h"
#include "serial_log.h"
#include "shared_state.h"
#include "status_led.h"
#include "temperature_sensor.h"

static const uint32_t LOOP_DELAY_MS      = 10;    // the pulse FIFO fills in 320 ms, so this is plenty
static const uint32_t MOTION_INTERVAL_MS = 40;    // 25 Hz
static const uint32_t SCREEN_INTERVAL_MS = 250;
static const uint32_t STATUS_INTERVAL_MS = 1000;

static bool sensorsAsleep = false;

static void sleepSensors() {
  sleepPulseSensor();
  sensorsAsleep = true;
  Serial.println("[MONITOR] paused by the dashboard: sensors off, check-ins continue");
}

static void wakeSensors() {
  wakePulseSensor();
  sensorsAsleep = false;
  resetWindow();
  Serial.printf("[MONITOR] resumed: new %u s window started\n", (unsigned)windowSeconds);
}

// A loose breadboard wire should not need a reboot: retry once per window.
static void retryMissingSensors() {
  if (!pulseStatus.connected)    setupPulseSensor();
  if (!motionStatus.connected)   setupMotionSensor();
  if (!skinTempStatus.connected) setupTemperatureSensor();
}

static void closeWindow() {
  Reading reading = finishWindow();
  printReading(reading);
  if (xQueueSend(readingQueue, &reading, 0) != pdTRUE) {
    Serial.println("[WINDOW] queue full, reading dropped");
  }
  resetWindow();
  retryMissingSensors();
}

void sensorTask(void *) {
  unsigned long lastMotionAt = 0, lastScreenAt = 0, lastStatusAt = 0;
  resetWindow();

  for (;;) {
    unsigned long now = millis();

    if (monitoringPaused && !sensorsAsleep) sleepSensors();
    if (!monitoringPaused && sensorsAsleep) {
      wakeSensors();
      now = millis();  // the new window starts after the old "now", which would end it at once
    }

    if (!sensorsAsleep) {
      if (pulseStatus.connected)    readPulseSamples();
      if (skinTempStatus.connected) readSkinTemperature();
      if (motionStatus.connected && now - lastMotionAt >= MOTION_INTERVAL_MS) {
        lastMotionAt = now;
        readMotion();
      }

      bool windowIsOver = now - currentWindow.startMillis >= (uint32_t)windowSeconds * 1000UL;
      if (windowIsOver) closeWindow();
    }

    updateLed();

    if (isScreenConnected() && now - lastScreenAt >= SCREEN_INTERVAL_MS) {
      lastScreenAt = now;
      // Empty the pulse FIFO first, because drawing takes ~25 ms
      if (pulseStatus.connected && !sensorsAsleep) readPulseSamples();
      drawScreen();
    }

    if (now - lastStatusAt >= STATUS_INTERVAL_MS) {
      lastStatusAt = now;
      printStatus();
    }

    vTaskDelay(pdMS_TO_TICKS(LOOP_DELAY_MS));
  }
}
