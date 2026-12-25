// I2C bus shared by the MAX30102, the MPU6050 and the OLED.
#pragma once
#include <Arduino.h>

const uint8_t MAX30102_ADDRESS       = 0x57;
const uint8_t MPU6050_ADDRESS        = 0x68;
const uint8_t OLED_ADDRESS           = 0x3C;
const uint8_t OLED_ALTERNATE_ADDRESS = 0x3D;

void setupI2C();
bool deviceAnswers(uint8_t address);
bool writeRegister(uint8_t address, uint8_t reg, uint8_t value);
bool readRegisters(uint8_t address, uint8_t firstReg, uint8_t *buffer, uint8_t length);
