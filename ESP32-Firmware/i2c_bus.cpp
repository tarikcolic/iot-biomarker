#include "i2c_bus.h"
#include "settings.h"
#include <Wire.h>

static const uint32_t I2C_CLOCK_HZ = 400000;

bool deviceAnswers(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

bool writeRegister(uint8_t address, uint8_t reg, uint8_t value) {
  Wire.beginTransmission(address);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readRegisters(uint8_t address, uint8_t firstReg, uint8_t *buffer, uint8_t length) {
  Wire.beginTransmission(address);
  Wire.write(firstReg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(address, length) != length) return false;
  for (uint8_t i = 0; i < length; i++) buffer[i] = Wire.read();
  return true;
}

static void startBus(int sda, int scl) {
  Wire.end();
  Wire.begin(sda, scl);
}

static bool anyDeviceAnswers() {
  return deviceAnswers(MAX30102_ADDRESS) || deviceAnswers(MPU6050_ADDRESS) ||
         deviceAnswers(OLED_ADDRESS) || deviceAnswers(OLED_ALTERNATE_ADDRESS);
}

// Tries the expected pins first, then swapped wires and the board's default pins.
void setupI2C() {
  struct PinPair { int sda, scl; };
  const PinPair candidates[] = {
    {SDA_PIN, SCL_PIN}, {SCL_PIN, SDA_PIN}, {8, 9}, {9, 8}
  };

  for (const PinPair &pins : candidates) {
    startBus(pins.sda, pins.scl);
    if (!anyDeviceAnswers()) continue;

    if (pins.sda == SDA_PIN && pins.scl == SCL_PIN) {
      Serial.printf("[I2C] bus working on SDA=GPIO%d, SCL=GPIO%d\n", pins.sda, pins.scl);
    } else {
      Serial.printf("[I2C] devices found on SDA=GPIO%d, SCL=GPIO%d instead of %d/%d. "
                    "Using that for now.\n", pins.sda, pins.scl, SDA_PIN, SCL_PIN);
    }
    Wire.setClock(I2C_CLOCK_HZ);
    return;
  }

  startBus(SDA_PIN, SCL_PIN);
  Wire.setClock(I2C_CLOCK_HZ);
  Serial.println("[I2C] nothing answered. Check rail power and the SDA/SCL wires.");
}
