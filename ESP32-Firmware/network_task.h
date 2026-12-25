// FreeRTOS task that keeps Wi-Fi connected and talks to the API
// (contract: docs/ESP32_CONNECTIVITY.md).
#pragma once

void checkApiSettings();  // call once in setup, before the task starts
void networkTask(void *);
