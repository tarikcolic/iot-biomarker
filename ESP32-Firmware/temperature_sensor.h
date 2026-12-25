// DS18B20: skin temperature.
#pragma once
#include <Arduino.h>

struct SkinTempStatus {
  bool  connected;
  float celsius;  // NAN = last read failed or no reading yet
};
extern SkinTempStatus skinTempStatus;

void setupTemperatureSensor();
void readSkinTemperature();  // call often; takes a new value once per second
