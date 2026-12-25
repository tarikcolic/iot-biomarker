// Human-readable measurements on the Serial Monitor.
#pragma once
#include "shared_state.h"

void printStatus();                         // live values, one line
void printReading(const Reading &reading);  // result of a finished window
