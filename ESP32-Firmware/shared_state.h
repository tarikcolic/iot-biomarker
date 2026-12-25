// Everything sensorTask and networkTask share.
#pragma once
#include <Arduino.h>

// The result of one measurement window. NAN = not available.
struct Reading {
  uint32_t unixTime;   // end of the window, 0 = clock not synced
  uint32_t endMillis;  // millis() at the end of the window (to compute its age)
  float heartRateBpm;
  float rmssdMs;
  float spo2Percent;
  float skinTempC;
  float motionRmsG;
  float quality;       // 0..1
  char  error[24];     // empty = no error
};

enum NetworkState : uint8_t {
  NETWORK_WIFI_CONNECTING,
  NETWORK_OK,
  NETWORK_PAUSED,
  NETWORK_KEY_REJECTED,
  NETWORK_API_ERROR,
  NETWORK_URL_NOT_SET
};

extern QueueHandle_t readingQueue;  // sensorTask -> networkTask

// Written by networkTask, read by sensorTask
extern volatile bool         monitoringPaused;      // paused from the dashboard
extern volatile uint16_t     windowSeconds;         // adopted from the server's intervalS
extern volatile NetworkState networkState;
extern volatile uint8_t      bufferedReadingCount;  // for the screen

// Short network status for the screen and the serial log
const char *networkLabel();

// False while the clock still counts from 1970, i.e. before NTP has answered
bool isClockSynced(time_t unixTime);
