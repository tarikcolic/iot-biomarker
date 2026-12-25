// MPU6050: acceleration and rotation.
#pragma once
#include <Arduino.h>

struct MotionStatus {
  bool  connected;
  bool  lastReadOk;
  float accelX, accelY, accelZ;  // g
  unsigned long lastMovedMillis;  // 0 = has not moved since boot
};
extern MotionStatus motionStatus;

void setupMotionSensor();
void readMotion();
bool isMoving();
