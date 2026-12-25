// SSD1306 128x64 OLED.
#pragma once

void setupScreen();
void showSensorCheck();  // boot summary, stays on for 2 s
bool isScreenConnected();
void drawScreen();       // takes ~25 ms
