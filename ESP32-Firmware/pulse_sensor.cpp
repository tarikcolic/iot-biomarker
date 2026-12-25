#include "pulse_sensor.h"
#include "i2c_bus.h"
#include "measurement_window.h"
#include "settings.h"
#include "status_led.h"
#include <Wire.h>
#include "MAX30105.h"
#include "heartRate.h"

// ---------- MAX30102 configuration ----------
static const byte LED_CURRENT       = 0x1F;  // ~6 mA
static const byte SAMPLES_AVERAGED  = 4;     // 400 Hz / 4 = 100 samples/s
static const byte LED_MODE_RED_IR   = 2;     // red is needed for SpO2
static const int  RAW_SAMPLE_RATE   = 400;
static const int  LED_PULSE_US      = 411;   // gives 18-bit samples
static const int  ADC_RANGE_NA      = 4096;

// ---------- MAX30102 FIFO ----------
static const uint8_t FIFO_POINTERS_REG = 0x04;  // write pointer, overflow counter, read pointer
static const uint8_t FIFO_DATA_REG     = 0x07;
static const uint8_t FIFO_COUNTER_MASK = 0x1F;
static const int     FIFO_CAPACITY     = 32;
static const uint8_t BYTES_PER_SAMPLE  = 6;     // 3 bytes red + 3 bytes IR
static const uint8_t MAX_SAMPLES_PER_READ = 21;  // 21 x 6 bytes fits the 128-byte Wire buffer

static const int MS_PER_SAMPLE = 1000 / PULSE_SAMPLES_PER_SECOND;

// ---------- SpO2 filter ----------
static const float    DC_SMOOTHING          = 0.01f;  // ~1 s moving average
static const uint16_t FILTER_WARMUP_SAMPLES = 150;    // skip 1.5 s after the finger lands
static const uint16_t FINGER_ON_COUNT_LIMIT = 1000;   // stop counting, warm-up is long over

PulseStatus pulseStatus = {};

static MAX30105 sensor;

// Beat timing uses the sample counter, not millis(), so it stays exact even
// when the FIFO is drained in bursts.
static uint32_t sampleNumber     = 0;
static uint32_t lastBeatSample   = 0;  // 0 = no previous beat to measure from
static uint16_t fingerOnSamples  = 0;  // consecutive samples with the finger on

// Steady (DC) light level of each LED
static float redDc = 0, irDc = 0;

// Last few BPM values, averaged for the screen
static const byte RECENT_BPM_SIZE = 4;
static byte recentBpm[RECENT_BPM_SIZE] = {0};
static byte recentBpmNext  = 0;
static byte recentBpmCount = 0;

void setupPulseSensor() {
  if (!deviceAnswers(MAX30102_ADDRESS) || !sensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("[MAX30102] NOT FOUND. Check VIN, GND, SDA, SCL.");
    pulseStatus.connected = false;
    return;
  }
  sensor.setup(LED_CURRENT, SAMPLES_AVERAGED, LED_MODE_RED_IR,
               RAW_SAMPLE_RATE, LED_PULSE_US, ADC_RANGE_NA);
  sensor.setPulseAmplitudeRed(LED_CURRENT);
  sensor.setPulseAmplitudeIR(LED_CURRENT);
  pulseStatus.connected = true;
  Serial.println("[MAX30102] ready (red + IR, 100 samples/s)");
}

bool isFingerOn() {
  return pulseStatus.connected && pulseStatus.lastIrLevel >= FINGER_THRESHOLD;
}

// ---------- Beats ----------

// Call when beats may have been missed (finger lifted, samples lost, sensor paused):
// the next beat then starts a new chain instead of producing a false long interval.
static void breakBeatChain() {
  lastBeatSample = 0;
  fingerOnSamples = 0;
  recentBpmCount = 0;
  recentBpmNext = 0;
  pulseStatus.averageBpm = 0;
  addGapMarker();
}

// For the screen and LED only; the measurement window has its own maths.
static void showBeat(float bpm) {
  recentBpm[recentBpmNext] = (byte)bpm;
  recentBpmNext = (recentBpmNext + 1) % RECENT_BPM_SIZE;
  if (recentBpmCount < RECENT_BPM_SIZE) recentBpmCount++;

  int sum = 0;
  for (byte i = 0; i < recentBpmCount; i++) sum += recentBpm[i];
  pulseStatus.averageBpm = sum / recentBpmCount;

  pulseStatus.lastBeatMillis = millis();
  flashLedForBeat(pulseStatus.lastBeatMillis);
}

static void recordBeat() {
  bool hasPreviousBeat = lastBeatSample != 0;
  if (hasPreviousBeat) {
    uint32_t intervalMs = (sampleNumber - lastBeatSample) * MS_PER_SAMPLE;
    addBeatInterval(intervalMs);

    float bpm = 60000.0f / intervalMs;
    if (bpm > 30 && bpm < 220) showBeat(bpm);
  }
  lastBeatSample = sampleNumber;
}

// ---------- SpO2 ----------

// SpO2 comes from the ratio of the pulsing (AC) to the steady (DC) part of the
// light, red compared with IR. This collects the sums for that ratio.
static void addSpo2Sample(uint32_t red, uint32_t ir) {
  if (fingerOnSamples == 0) {  // finger just landed: start the filter here
    redDc = red;
    irDc = ir;
  }
  redDc += DC_SMOOTHING * ((float)red - redDc);
  irDc  += DC_SMOOTHING * ((float)ir - irDc);

  if (fingerOnSamples < FINGER_ON_COUNT_LIMIT) fingerOnSamples++;
  if (fingerOnSamples <= FILTER_WARMUP_SAMPLES) return;

  float redAc = (float)red - redDc;
  float irAc  = (float)ir - irDc;
  currentWindow.redAcSquaredSum += redAc * redAc;
  currentWindow.irAcSquaredSum  += irAc * irAc;
  currentWindow.redDcSum += redDc;
  currentWindow.irDcSum  += irDc;
  currentWindow.spo2SampleCount++;
}

// ---------- Reading samples ----------

static void processSample(uint32_t red, uint32_t ir) {
  sampleNumber++;
  pulseStatus.lastIrLevel = ir;
  currentWindow.pulseSampleCount++;

  // checkForBeat must see every sample to keep its filter in sync
  bool beatDetected = checkForBeat((int32_t)ir);

  if ((long)ir < FINGER_THRESHOLD) {
    bool fingerJustLifted = fingerOnSamples > 0 || lastBeatSample != 0;
    if (fingerJustLifted) breakBeatChain();
    return;
  }

  currentWindow.fingerOnSampleCount++;
  addSpo2Sample(red, ir);
  if (beatDetected) recordBeat();
}

// One LED value: 18 bits, most significant byte first.
static uint32_t decodeLedValue(const uint8_t *bytes) {
  uint32_t value = ((uint32_t)bytes[0] << 16) | ((uint32_t)bytes[1] << 8) | bytes[2];
  return value & 0x3FFFF;
}

// Reads the MAX30102 FIFO directly. The SparkFun library keeps only the last
// 4 samples it reads, which loses data whenever the loop is a little late;
// the chip itself holds 32 (320 ms).
void readPulseSamples() {
  uint8_t pointers[3];
  if (!readRegisters(MAX30102_ADDRESS, FIFO_POINTERS_REG, pointers, sizeof pointers)) {
    currentWindow.pulseReadFailed = true;
    return;
  }
  uint8_t writePointer = pointers[0] & FIFO_COUNTER_MASK;
  uint8_t lostSamples  = pointers[1] & FIFO_COUNTER_MASK;
  uint8_t readPointer  = pointers[2] & FIFO_COUNTER_MASK;

  int samplesWaiting = (writePointer - readPointer) & FIFO_COUNTER_MASK;
  if (lostSamples > 0) {  // FIFO was full and old samples were overwritten
    samplesWaiting = FIFO_CAPACITY;
    sampleNumber += lostSamples;
    breakBeatChain();
  }

  while (samplesWaiting > 0) {
    uint8_t samplesToRead = min(samplesWaiting, (int)MAX_SAMPLES_PER_READ);
    uint8_t buffer[MAX_SAMPLES_PER_READ * BYTES_PER_SAMPLE];
    if (!readRegisters(MAX30102_ADDRESS, FIFO_DATA_REG, buffer, samplesToRead * BYTES_PER_SAMPLE)) {
      currentWindow.pulseReadFailed = true;
      return;
    }
    for (uint8_t i = 0; i < samplesToRead; i++) {
      const uint8_t *sample = buffer + i * BYTES_PER_SAMPLE;
      uint32_t red = decodeLedValue(sample);
      uint32_t ir  = decodeLedValue(sample + 3);
      processSample(red, ir);
    }
    samplesWaiting -= samplesToRead;
  }
}

// ---------- Pause ----------

void sleepPulseSensor() {
  if (pulseStatus.connected) sensor.shutDown();  // LEDs off
  breakBeatChain();
}

void wakePulseSensor() {
  if (pulseStatus.connected) {
    sensor.wakeUp();
    sensor.clearFIFO();
  }
  breakBeatChain();
}
