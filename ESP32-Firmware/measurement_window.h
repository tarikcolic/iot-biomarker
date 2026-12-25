// Collects sensor samples for one measurement window (60 s by default) and
// turns them into a Reading.
#pragma once
#include <Arduino.h>
#include "shared_state.h"

const int      MAX_BEAT_INTERVALS = 320;  // 220 bpm for 60 s plus gap markers
const uint16_t GAP_MARKER         = 0;    // stored between beats when the finger was lifted

struct MeasurementWindow {
  uint32_t startMillis;

  // Heart rate and RMSSD
  uint16_t beatIntervalsMs[MAX_BEAT_INTERVALS];  // beat-to-beat times and gap markers
  uint16_t beatIntervalsLength;                  // entries used, gap markers included
  uint16_t measuredIntervalCount;                // entries used, gap markers not counted
  uint32_t pulseSampleCount;
  uint32_t fingerOnSampleCount;

  // SpO2: pulsing (AC) and steady (DC) part of the red and IR light
  double   redAcSquaredSum, irAcSquaredSum;
  double   redDcSum, irDcSum;
  uint32_t spo2SampleCount;

  // Motion: acceleration without gravity
  double   motionSquaredSum;
  uint32_t motionSampleCount;

  // Skin temperature
  float    skinTempSum;
  uint16_t skinTempSampleCount;

  bool pulseReadFailed, motionReadFailed, skinTempReadFailed;
};

extern MeasurementWindow currentWindow;

void resetWindow();
void addBeatInterval(uint32_t intervalMs);
void addGapMarker();  // the next interval must not be compared with the previous one
Reading finishWindow();
