#include "shared_state.h"

QueueHandle_t readingQueue;

volatile bool         monitoringPaused     = false;
volatile uint16_t     windowSeconds        = 60;
volatile NetworkState networkState         = NETWORK_WIFI_CONNECTING;
volatile uint8_t      bufferedReadingCount = 0;

const char *networkLabel() {
  switch (networkState) {
    case NETWORK_OK:           return "API ok";
    case NETWORK_PAUSED:       return "PAUSED";
    case NETWORK_KEY_REJECTED: return "KEY?";
    case NETWORK_API_ERROR:    return "API err";
    case NETWORK_URL_NOT_SET:  return "SET URL";
    default:                   return "WiFi..";
  }
}

bool isClockSynced(time_t unixTime) {
  const time_t NOVEMBER_2023 = 1700000000;
  return unixTime > NOVEMBER_2023;
}
