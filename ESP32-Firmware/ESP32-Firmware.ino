/*
  MonkeysPaw wearable monitor firmware
  ESP32-C3 SuperMini + MAX30102 (pulse, SpO2) + MPU6050 (motion)
  + DS18B20 (skin temperature) + SSD1306 OLED + status LED

  Every 60 s the device closes a measurement window, computes
  HR, RMSSD, SpO2, skin temperature, motion RMS and signal quality, and POSTs it
  to the API (contract: docs/ESP32_CONNECTIVITY.md). Readings that cannot be sent
  (no Wi-Fi, server down) are buffered, up to 30, and sent later with their
  original timestamps. In between it checks in every 5 s; pause/resume and SOS from
  the dashboard arrive in each reply.

  Settings: Wi-Fi, API address and device key are in secrets.h (same folder).

  Libraries (Arduino Library Manager):
    - SparkFun MAX3010x Pulse and Proximity Sensor Library
    - OneWire (Paul Stoffregen), version 2.3.8 or newer
    - DallasTemperature (Miles Burton)
    - Adafruit SSD1306 (accept the prompt to also install Adafruit GFX)
    - ArduinoJson (Benoit Blanchon), version 7.x

  Board: Nologo ESP32C3 Super Mini (or ESP32C3 Dev Module), USB CDC On Boot: Enabled
  Serial Monitor: 115200 baud

  LED (GPIO3): short flash on every heartbeat; 2 quick blinks = reading stored
  by the server; fast blinking for 5 s = upload refused (bad key / bad data);
  Morse SOS (3 times, ~20 s) = "Send SOS" pressed on the dashboard.

  Where to find what:
    settings.h            pins, thresholds, timeouts
    sensor_task           reads the sensors, draws the screen, closes the windows
      pulse_sensor        MAX30102: heartbeats and the SpO2 signal
      motion_sensor       MPU6050
      temperature_sensor  DS18B20
      measurement_window  turns 60 s of samples into HR, RMSSD, SpO2, quality...
      oled_screen, serial_log, status_led, i2c_bus
    network_task          Wi-Fi, offline buffer, requests to the API
    shared_state          the data the two tasks exchange
*/

#include "i2c_bus.h"
#include "motion_sensor.h"
#include "network_task.h"
#include "oled_screen.h"
#include "pulse_sensor.h"
#include "sensor_task.h"
#include "settings.h"
#include "shared_state.h"
#include "status_led.h"
#include "temperature_sensor.h"

const int READING_QUEUE_LENGTH = 4;

// Sampling outranks networking, so a slow HTTPS request never makes the
// MAX30102 FIFO overflow.
const int SENSOR_TASK_PRIORITY  = 3;
const int NETWORK_TASK_PRIORITY = 2;

const int SENSOR_TASK_STACK_BYTES  = 8192;
const int NETWORK_TASK_STACK_BYTES = 12288;

// Waits up to 3 s for the Serial Monitor, so its first lines are not lost.
void setupSerial() {
  Serial.begin(115200);
  unsigned long startedAt = millis();
  while (!Serial && millis() - startedAt < 3000) {}
}

void setup() {
  setupSerial();
  setupLed();

  Serial.printf("\n=== MonkeysPaw firmware %s ===\n", FIRMWARE_VERSION);
  checkApiSettings();

  setupI2C();
  setupScreen();
  setupPulseSensor();
  setupMotionSensor();
  setupTemperatureSensor();
  showSensorCheck();

  readingQueue = xQueueCreate(READING_QUEUE_LENGTH, sizeof(Reading));
  xTaskCreate(sensorTask, "sensor", SENSOR_TASK_STACK_BYTES, nullptr, SENSOR_TASK_PRIORITY, nullptr);
  xTaskCreate(networkTask, "net", NETWORK_TASK_STACK_BYTES, nullptr, NETWORK_TASK_PRIORITY, nullptr);
}

void loop() {
  vTaskDelete(nullptr);  // all work happens in sensorTask and networkTask
}
