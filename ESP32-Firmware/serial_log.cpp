#include "serial_log.h"
#include "motion_sensor.h"
#include "pulse_sensor.h"
#include "temperature_sensor.h"
#include <math.h>

static void printPulseStatus() {
  Serial.print("Pulse: ");
  if (!pulseStatus.connected)           Serial.print("missing");
  else if (!isFingerOn())               Serial.printf("no finger (IR %ld)", pulseStatus.lastIrLevel);
  else if (pulseStatus.averageBpm == 0) Serial.printf("waiting (IR %ld)", pulseStatus.lastIrLevel);
  else Serial.printf("%d BPM (IR %ld)", pulseStatus.averageBpm, pulseStatus.lastIrLevel);
}

static void printSkinTempStatus() {
  Serial.print("Temp: ");
  if (!skinTempStatus.connected)          Serial.print("missing");
  else if (isnan(skinTempStatus.celsius)) Serial.print("error");
  else                                    Serial.printf("%.2f C", skinTempStatus.celsius);
}

static void printMotionStatus() {
  Serial.print("Motion: ");
  if (!motionStatus.connected)       Serial.print("missing");
  else if (!motionStatus.lastReadOk) Serial.print("error");
  else Serial.printf("%s, accel %+.2f %+.2f %+.2f g", isMoving() ? "moving" : "still",
                     motionStatus.accelX, motionStatus.accelY, motionStatus.accelZ);
}

void printStatus() {
  Serial.printf("[%s] ", networkLabel());
  if (monitoringPaused) {
    Serial.println("monitoring paused from the dashboard");
    return;
  }
  printPulseStatus();
  Serial.print("  |  ");
  printSkinTempStatus();
  Serial.print("  |  ");
  printMotionStatus();
  Serial.println();
}

// Prints e.g. "HR 72.5 ", or "HR -- " when the value is not available.
static void printValue(const char *name, float value, int decimals, const char *unit) {
  if (isnan(value)) Serial.printf("%s -- ", name);
  else              Serial.printf("%s %.*f%s ", name, decimals, value, unit);
}

void printReading(const Reading &reading) {
  Serial.print("[WINDOW] ");
  printValue("HR",     reading.heartRateBpm, 1, "");
  printValue("RMSSD",  reading.rmssdMs,      1, " ms");
  printValue("SpO2",   reading.spo2Percent,  1, "%");
  printValue("skin",   reading.skinTempC,    2, " C");
  printValue("motion", reading.motionRmsG,   4, " g");
  Serial.printf("quality %.2f", reading.quality);
  if (reading.error[0] != '\0') Serial.printf(" error %s", reading.error);
  Serial.println();
}
