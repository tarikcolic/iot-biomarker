// Pins and settings you may want to change.
// Wi-Fi, API address and device key are in secrets.h.
#pragma once
#include <Arduino.h>

#define FIRMWARE_VERSION "1.1.0"

// ---------- Pins ----------
const int SDA_PIN         = 6;
const int SCL_PIN         = 7;
const int TEMPERATURE_PIN = 4;
const int LED_PIN         = 3;

// ---------- Detection thresholds ----------
const long  FINGER_THRESHOLD = 50000;  // IR level meaning "finger on the sensor"
const float MOVING_GYRO_DPS  = 30.0;   // rotation faster than this = moving
const float MOVING_ACCEL_G   = 0.15;   // acceleration this far from 1 g = moving

// ---------- Network ----------
const bool     LOW_TX_POWER          = true;   // many SuperMini boards only connect at 8.5 dBm
const int      MAX_BUFFERED_READINGS = 30;     // kept while offline (server max batch)
const uint32_t CHECK_IN_INTERVAL_MS  = 5000;   // how soon an SOS or a pause from the dashboard arrives
const uint32_t HTTP_TIMEOUT_MS       = 15000;  // first request after a Vercel cold start is slow
