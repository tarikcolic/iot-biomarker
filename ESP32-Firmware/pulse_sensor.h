// MAX30102: heartbeat detection and the red/IR signal for SpO2.
#pragma once
#include <Arduino.h>

const int PULSE_SAMPLES_PER_SECOND = 100;

struct PulseStatus {
  bool connected;
  int  averageBpm;               // last few beats, for the screen; 0 = not known yet
  long lastIrLevel;
  unsigned long lastBeatMillis;
};
extern PulseStatus pulseStatus;

void setupPulseSensor();
void readPulseSamples();  // call at least every 320 ms or samples are lost
void sleepPulseSensor();
void wakePulseSensor();
bool isFingerOn();
