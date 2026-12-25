#include "temperature_sensor.h"
#include "measurement_window.h"
#include "settings.h"
#include <DallasTemperature.h>
#include <OneWire.h>
#include <math.h>

static const uint8_t  RESOLUTION_BITS  = 12;
static const uint32_t READ_INTERVAL_MS = 1000;  // a 12-bit conversion takes ~750 ms
static const float    POWER_ON_VALUE_C = 85.0f;  // reported when no conversion has run

SkinTempStatus skinTempStatus = {false, NAN};

static OneWire oneWire(TEMPERATURE_PIN);
static DallasTemperature sensorBus(&oneWire);
static DeviceAddress sensorAddress;
static unsigned long conversionStartedAt = 0;

static void startConversion() {
  sensorBus.requestTemperaturesByAddress(sensorAddress);
  conversionStartedAt = millis();
}

void setupTemperatureSensor() {
  sensorBus.begin();
  if (sensorBus.getDeviceCount() == 0 || !sensorBus.getAddress(sensorAddress, 0)) {
    Serial.printf("[DS18B20] NOT FOUND on GPIO%d. Check DAT, VCC, GND, screw terminals.\n",
                  TEMPERATURE_PIN);
    skinTempStatus.connected = false;
    return;
  }
  sensorBus.setResolution(sensorAddress, RESOLUTION_BITS);
  sensorBus.setWaitForConversion(false);
  startConversion();
  skinTempStatus.connected = true;
  Serial.println("[DS18B20] ready");
}

void readSkinTemperature() {
  if (millis() - conversionStartedAt < READ_INTERVAL_MS) return;

  float celsius = sensorBus.getTempC(sensorAddress);
  bool readFailed = celsius == DEVICE_DISCONNECTED_C || celsius == POWER_ON_VALUE_C;
  if (readFailed) {
    skinTempStatus.celsius = NAN;
    currentWindow.skinTempReadFailed = true;
  } else {
    skinTempStatus.celsius = celsius;
    currentWindow.skinTempSum += celsius;
    currentWindow.skinTempSampleCount++;
  }
  startConversion();
}
