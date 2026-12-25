// FreeRTOS task that reads the sensors, draws the screen and closes the windows.
//
// Everything that touches I2C or OneWire runs here (after setup), so the bus
// never needs a lock. OLED drawing lives here for the same reason.
#pragma once

void sensorTask(void *);
