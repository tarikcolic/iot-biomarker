#include "motion_sensor.h"
#include "i2c_bus.h"
#include "measurement_window.h"
#include "settings.h"
#include <math.h>

// ---------- MPU6050 registers ----------
static const uint8_t CONFIG_REG       = 0x1A;
static const uint8_t GYRO_CONFIG_REG  = 0x1B;
static const uint8_t ACCEL_CONFIG_REG = 0x1C;
static const uint8_t ACCEL_DATA_REG   = 0x3B;  // accel, temperature, gyro: 14 bytes in a row
static const uint8_t POWER_REG        = 0x6B;
static const uint8_t WHO_AM_I_REG     = 0x75;

static const uint8_t WAKE_UP             = 0x00;
static const uint8_t LOW_PASS_44_HZ      = 0x03;
static const uint8_t ACCEL_RANGE_2_G     = 0x00;
static const uint8_t GYRO_RANGE_250_DPS  = 0x00;

// Raw units per g and per degree/second at the ranges above
static const double ACCEL_UNITS_PER_G  = 16384.0;
static const double GYRO_UNITS_PER_DPS = 131.0;

static const uint32_t MOVING_HOLD_MS = 1500;  // "moving" stays on this long after a movement

MotionStatus motionStatus = {};

void setupMotionSensor() {
  uint8_t chipId = 0;
  if (!readRegisters(MPU6050_ADDRESS, WHO_AM_I_REG, &chipId, 1)) {
    Serial.println("[MPU6050] NOT FOUND. Check VCC, GND, SDA, SCL.");
    motionStatus.connected = false;
    return;
  }
  writeRegister(MPU6050_ADDRESS, POWER_REG, WAKE_UP);
  delay(100);
  writeRegister(MPU6050_ADDRESS, CONFIG_REG, LOW_PASS_44_HZ);
  writeRegister(MPU6050_ADDRESS, ACCEL_CONFIG_REG, ACCEL_RANGE_2_G);
  writeRegister(MPU6050_ADDRESS, GYRO_CONFIG_REG, GYRO_RANGE_250_DPS);
  motionStatus.connected = true;
  Serial.printf("[MPU6050] ready (WHO_AM_I 0x%02X)\n", chipId);
}

static int16_t decodeInt16(const uint8_t *bytes) {
  return (int16_t)((bytes[0] << 8) | bytes[1]);
}

static float vectorLength(float x, float y, float z) {
  return sqrt(x * x + y * y + z * z);
}

void readMotion() {
  uint8_t data[14];
  motionStatus.lastReadOk = readRegisters(MPU6050_ADDRESS, ACCEL_DATA_REG, data, sizeof data);
  if (!motionStatus.lastReadOk) {
    currentWindow.motionReadFailed = true;
    return;
  }

  motionStatus.accelX = decodeInt16(data + 0) / ACCEL_UNITS_PER_G;
  motionStatus.accelY = decodeInt16(data + 2) / ACCEL_UNITS_PER_G;
  motionStatus.accelZ = decodeInt16(data + 4) / ACCEL_UNITS_PER_G;
  // bytes 6 and 7 are the chip temperature, not used
  float gyroX = decodeInt16(data + 8) / GYRO_UNITS_PER_DPS;
  float gyroY = decodeInt16(data + 10) / GYRO_UNITS_PER_DPS;
  float gyroZ = decodeInt16(data + 12) / GYRO_UNITS_PER_DPS;

  float totalAccel = vectorLength(motionStatus.accelX, motionStatus.accelY, motionStatus.accelZ);
  float rotation   = vectorLength(gyroX, gyroY, gyroZ);
  float accelWithoutGravity = totalAccel - 1.0f;

  currentWindow.motionSquaredSum += accelWithoutGravity * accelWithoutGravity;
  currentWindow.motionSampleCount++;

  bool movedNow = fabs(accelWithoutGravity) > MOVING_ACCEL_G || rotation > MOVING_GYRO_DPS;
  if (movedNow) motionStatus.lastMovedMillis = millis();
}

bool isMoving() {
  return motionStatus.connected && motionStatus.lastMovedMillis != 0 &&
         millis() - motionStatus.lastMovedMillis < MOVING_HOLD_MS;
}
