#include "measurement_window.h"
#include "motion_sensor.h"
#include "pulse_sensor.h"
#include "temperature_sensor.h"
#include <algorithm>
#include <math.h>

// A plausible beat interval is 300..2000 ms (30..200 bpm). A normal one is also
// within 25 % of the window's median, which throws out missed and double-counted beats.
static const uint16_t MIN_INTERVAL_MS      = 300;
static const uint16_t MAX_INTERVAL_MS      = 2000;
static const float    MAX_MEDIAN_DEVIATION = 0.25f;

// Data needed before a value is reported
static const int      MIN_INTERVALS_FOR_HEART_RATE = 5;
static const int      MIN_DIFFERENCES_FOR_RMSSD    = 4;
static const uint32_t MIN_SAMPLES_FOR_SPO2         = 10 * PULSE_SAMPLES_PER_SECOND;

// Quality drops when the finger was on the sensor for less than this share of the window
static const float FULL_QUALITY_FINGER_SHARE = 0.8f;

MeasurementWindow currentWindow;

// ---------- Collecting ----------

void resetWindow() {
  memset(&currentWindow, 0, sizeof currentWindow);
  currentWindow.startMillis = millis();
}

static void appendInterval(uint16_t intervalMs) {
  currentWindow.beatIntervalsMs[currentWindow.beatIntervalsLength++] = intervalMs;
}

static bool isIntervalListFull() {
  return currentWindow.beatIntervalsLength >= MAX_BEAT_INTERVALS;
}

void addBeatInterval(uint32_t intervalMs) {
  if (intervalMs >= UINT16_MAX || isIntervalListFull()) return;
  appendInterval((uint16_t)intervalMs);
  currentWindow.measuredIntervalCount++;
}

void addGapMarker() {
  int length = currentWindow.beatIntervalsLength;
  if (length == 0 || isIntervalListFull()) return;

  bool alreadyMarked = currentWindow.beatIntervalsMs[length - 1] == GAP_MARKER;
  if (!alreadyMarked) appendInterval(GAP_MARKER);
}

// ---------- Heart rate, RMSSD and quality ----------

static bool isPlausibleInterval(uint16_t intervalMs) {
  return intervalMs >= MIN_INTERVAL_MS && intervalMs <= MAX_INTERVAL_MS;
}

// Gap markers (0) are never plausible, so they are never normal either.
static bool isNormalInterval(uint16_t intervalMs, float medianMs) {
  return isPlausibleInterval(intervalMs) &&
         fabsf(intervalMs - medianMs) <= MAX_MEDIAN_DEVIATION * medianMs;
}

// Median of the plausible intervals, 0 if there are none.
static float medianIntervalMs() {
  static uint16_t sorted[MAX_BEAT_INTERVALS];  // static: keeps 640 bytes off the task stack
  int count = 0;
  for (int i = 0; i < currentWindow.beatIntervalsLength; i++) {
    uint16_t intervalMs = currentWindow.beatIntervalsMs[i];
    if (isPlausibleInterval(intervalMs)) sorted[count++] = intervalMs;
  }
  if (count == 0) return 0;

  std::sort(sorted, sorted + count);
  int middle = count / 2;
  if (count % 2 == 1) return sorted[middle];
  return (sorted[middle - 1] + sorted[middle]) / 2.0f;
}

// RMSSD: root mean square of the differences between neighbouring intervals.
static float computeRmssdMs(float medianMs) {
  double squaredSum = 0;
  int differenceCount = 0;
  for (int i = 0; i + 1 < currentWindow.beatIntervalsLength; i++) {
    uint16_t current = currentWindow.beatIntervalsMs[i];
    uint16_t next    = currentWindow.beatIntervalsMs[i + 1];
    if (!isNormalInterval(current, medianMs) || !isNormalInterval(next, medianMs)) continue;

    double difference = (double)next - current;
    squaredSum += difference * difference;
    differenceCount++;
  }
  if (differenceCount < MIN_DIFFERENCES_FOR_RMSSD) return NAN;
  return sqrt(squaredSum / differenceCount);
}

// Share of beats with normal intervals, reduced when the finger was often off the sensor.
static float computeQuality(int normalIntervalCount) {
  float normalShare = (float)normalIntervalCount / currentWindow.measuredIntervalCount;
  float fingerShare = currentWindow.pulseSampleCount
                        ? (float)currentWindow.fingerOnSampleCount / currentWindow.pulseSampleCount
                        : 0;
  return normalShare * fminf(1.0f, fingerShare / FULL_QUALITY_FINGER_SHARE);
}

// ---------- SpO2 ----------

// Uncalibrated (Maxim's generic curve); the dashboard labels it that way.
static float computeSpo2Percent() {
  const MeasurementWindow &w = currentWindow;
  if (w.spo2SampleCount < MIN_SAMPLES_FOR_SPO2) return NAN;
  if (w.redDcSum <= 0 || w.irDcSum <= 0) return NAN;

  double redAc = sqrt(w.redAcSquaredSum / w.spo2SampleCount);
  double redDc = w.redDcSum / w.spo2SampleCount;
  double irAc  = sqrt(w.irAcSquaredSum / w.spo2SampleCount);
  double irDc  = w.irDcSum / w.spo2SampleCount;
  if (irAc <= 0) return NAN;

  double ratio = (redAc / redDc) / (irAc / irDc);
  bool ratioIsRealistic = ratio > 0.2 && ratio < 1.8;
  if (!ratioIsRealistic) return NAN;

  double spo2 = -45.060 * ratio * ratio + 30.354 * ratio + 94.845;
  return (float)constrain(spo2, 0.0, 100.0);
}

// ---------- Closing a window ----------

// Fills in heart rate, RMSSD, SpO2 and quality if there were enough normal beats.
static void computePulseValues(Reading &reading) {
  float medianMs = medianIntervalMs();

  int normalCount = 0;
  float normalSumMs = 0;
  for (int i = 0; i < currentWindow.beatIntervalsLength; i++) {
    uint16_t intervalMs = currentWindow.beatIntervalsMs[i];
    if (!isNormalInterval(intervalMs, medianMs)) continue;
    normalCount++;
    normalSumMs += intervalMs;
  }
  if (normalCount < MIN_INTERVALS_FOR_HEART_RATE) return;

  float averageIntervalMs = normalSumMs / normalCount;
  reading.heartRateBpm = 60000.0f / averageIntervalMs;
  reading.rmssdMs      = computeRmssdMs(medianMs);
  reading.spo2Percent  = computeSpo2Percent();
  reading.quality      = computeQuality(normalCount);
}

// One error code per reading, most important first. Empty = no error.
static const char *findErrorCode() {
  if (!pulseStatus.connected)                                        return "E_PPG_INIT";
  if (currentWindow.pulseReadFailed)                                 return "E_PPG_READ";
  if (!motionStatus.connected || currentWindow.motionReadFailed)     return "E_IMU";
  if (!skinTempStatus.connected || currentWindow.skinTempReadFailed) return "E_TEMP";
  return "";
}

Reading finishWindow() {
  const MeasurementWindow &w = currentWindow;

  Reading reading = {};
  reading.heartRateBpm = NAN;
  reading.rmssdMs      = NAN;
  reading.spo2Percent  = NAN;
  reading.skinTempC    = NAN;
  reading.motionRmsG   = NAN;
  reading.quality      = 0;

  reading.endMillis = millis();
  time_t now = time(nullptr);
  reading.unixTime = isClockSynced(now) ? (uint32_t)now : 0;

  computePulseValues(reading);
  if (w.skinTempSampleCount > 0) reading.skinTempC  = w.skinTempSum / w.skinTempSampleCount;
  if (w.motionSampleCount > 0)   reading.motionRmsG = sqrt(w.motionSquaredSum / w.motionSampleCount);

  strlcpy(reading.error, findErrorCode(), sizeof reading.error);
  return reading;
}
