/*
  MonkeysPaw wearable monitor firmware
  ESP32-C3 SuperMini + MAX30102 (pulse, SpO2) + MPU6050 (motion)
  + DS18B20 (skin temperature) + SSD1306 OLED + status LED

  Every 60 s the device closes a measurement window, computes
  HR, RMSSD, SpO2, skin temperature, motion RMS and signal quality, and POSTs it
  to the API (contract: docs/ESP32_CONNECTIVITY.md). Readings that cannot be sent
  (no Wi-Fi, server down) are buffered, up to 30, and sent later with their
  original timestamps. Pause/resume from the dashboard arrives in each reply.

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
  by the server; fast blinking for 5 s = upload refused (bad key / bad data).
*/

#include <Wire.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <time.h>
#include <sys/time.h>
#include "MAX30105.h"
#include "heartRate.h"
#include "secrets.h"

#define FW_VERSION "1.0.0"

// ---------- Pins ----------
const int SDA_PIN  = 6;
const int SCL_PIN  = 7;
const int TEMP_PIN = 4;
const int LED_PIN  = 3;

// ---------- Settings ----------
const uint8_t MAX30102_ADDR    = 0x57;
const uint8_t MPU6050_ADDR     = 0x68;
const long    FINGER_THRESHOLD = 50000;  // IR level meaning "finger on the sensor"
const float   MOVING_GYRO_DPS  = 30.0;   // rotation faster than this = moving
const float   MOVING_ACCEL_G   = 0.15;   // acceleration this far from 1 g = moving
const int     PPG_HZ           = 100;    // 400 samples/s averaged by 4
const int     SAMPLE_MS        = 1000 / PPG_HZ;
const bool    LOW_TX_POWER     = true;   // many SuperMini boards only connect at 8.5 dBm
const int     BUF_SIZE         = 30;     // readings kept while offline (server max batch)
const uint32_t HTTP_TIMEOUT_MS = 15000;  // first request after a Vercel cold start is slow

// ---------- Shared between the two tasks ----------
struct Reading {
  uint32_t ts;          // Unix seconds at the end of the window, 0 = clock not synced
  uint32_t endMillis;   // millis() at the end of the window (for ageS)
  float hr, rmssd, spo2, skinTempC, motionRms, quality;  // NAN = not available
  char error[24];
};

enum NetState : uint8_t { NET_WIFI, NET_OK, NET_PAUSED, NET_AUTH, NET_ERR, NET_NO_URL };
enum LedPattern : uint8_t { LED_NONE, LED_OK, LED_ERROR };

QueueHandle_t readingQueue;
volatile bool     monitoringPaused = false;  // set by netTask from the server reply
volatile uint16_t windowSeconds    = 60;     // adopted from the server's intervalS
volatile NetState netState         = NET_WIFI;
volatile uint8_t  bufferedCount    = 0;
volatile uint8_t  ledPattern       = LED_NONE;
volatile uint32_t ledPatternStart  = 0;

void startLed(LedPattern p) {
  ledPatternStart = millis();
  ledPattern = p;
}

// =====================================================================
//                              SENSOR SIDE
//  Everything that touches I2C or OneWire runs in sensorTask, so the
//  bus never needs a lock. OLED drawing lives here for the same reason.
// =====================================================================

MAX30105 pulse;
OneWire oneWire(TEMP_PIN);
DallasTemperature tempBus(&oneWire);
DeviceAddress tempAddr;
Adafruit_SSD1306 oled(128, 64, &Wire, -1);

bool pulseOk = false, tempOk = false, mpuOk = false, oledOk = false;
bool sensorsAsleep = false;

// Live values for the screen and serial log
const byte RATE_SIZE = 4;
byte rates[RATE_SIZE] = {0};
byte rateSpot = 0, ratesFilled = 0;
int  bpmAvg = 0;
long lastIR = 0;
unsigned long lastBeatMillis = 0, beatLedOffAt = 0;
float skinC = NAN;
float ax = 0, ay = 0, az = 0, gx = 0, gy = 0, gz = 0;
bool  mpuReadOk = false;
unsigned long lastMovedAt = 0;
unsigned long tempRequestedAt = 0;

// Beat timing uses the sample counter, not millis(), so it stays exact even
// when the FIFO is drained in bursts.
uint32_t sampleIdx = 0, lastBeatIdx = 0;
float dcRed = 0, dcIr = 0;
uint16_t fingerRun = 0;  // consecutive finger-on samples (SpO2 filter warm-up)

// One measurement window
const int MAX_IBIS = 320;  // 220 bpm for 60 s plus gap markers
struct Window {
  uint32_t startMs;
  uint16_t ibi[MAX_IBIS];  // beat-to-beat intervals in ms; 0 = gap (finger lifted)
  uint16_t nIbi;
  uint16_t intervals;      // real intervals (gap markers not counted)
  uint32_t ppgSamples, fingerSamples;
  double   acRedSq, acIrSq, dcRedSum, dcIrSum;
  uint32_t spo2N;
  double   motionSq;
  uint32_t motionN;
  float    tempSum;
  uint16_t tempN;
  bool     ppgError, imuError, tempError;
} win;

void resetWindow() {
  memset(&win, 0, sizeof win);
  win.startMs = millis();
}

// ---------- I2C helpers ----------

bool deviceAnswers(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

bool busHasSensor(int sda, int scl) {
  Wire.end();
  Wire.begin(sda, scl);
  return deviceAnswers(MAX30102_ADDR) || deviceAnswers(MPU6050_ADDR) ||
         deviceAnswers(0x3C) || deviceAnswers(0x3D);
}

bool i2cWrite(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool i2cRead(uint8_t addr, uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

// ---------- Sensor setup ----------

void setupI2C() {
  const int pairs[][2] = {
    {SDA_PIN, SCL_PIN}, {SCL_PIN, SDA_PIN}, {8, 9}, {9, 8}
  };
  for (auto &p : pairs) {
    if (busHasSensor(p[0], p[1])) {
      if (p[0] == SDA_PIN && p[1] == SCL_PIN) {
        Serial.printf("[I2C] bus working on SDA=GPIO%d, SCL=GPIO%d\n", p[0], p[1]);
      } else {
        Serial.printf("[I2C] devices found on SDA=GPIO%d, SCL=GPIO%d instead of %d/%d. "
                      "Using that for now.\n", p[0], p[1], SDA_PIN, SCL_PIN);
      }
      Wire.setClock(400000);
      return;
    }
  }
  Wire.end();
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(400000);
  Serial.println("[I2C] nothing answered. Check rail power and the SDA/SCL wires.");
}

void setupOled() {
  uint8_t addr = deviceAnswers(0x3C) ? 0x3C : (deviceAnswers(0x3D) ? 0x3D : 0);
  if (!addr) {
    Serial.println("[OLED] NOT FOUND. Check VCC, GND, SDA, SCL (match by label).");
    return;
  }
  // last argument false: don't let the library restart Wire on the default pins
  if (!oled.begin(SSD1306_SWITCHCAPVCC, addr, true, false)) {
    Serial.println("[OLED] found but failed to start (out of memory?)");
    return;
  }
  oledOk = true;
  Serial.printf("[OLED] ready at 0x%02X\n", addr);
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.println("Starting...");
  oled.display();
}

void setupPulse() {
  if (!deviceAnswers(MAX30102_ADDR) || !pulse.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("[MAX30102] NOT FOUND. Check VIN, GND, SDA, SCL.");
    pulseOk = false;
    return;
  }
  // LED current 0x1F (~6 mA), average 4, mode 2 = red + IR, 400 Hz -> 100 Hz out,
  // 411 us pulses (18-bit), ADC range 4096 nA. Red is needed for SpO2.
  pulse.setup(0x1F, 4, 2, 400, 411, 4096);
  pulse.setPulseAmplitudeRed(0x1F);
  pulse.setPulseAmplitudeIR(0x1F);
  pulseOk = true;
  Serial.println("[MAX30102] ready (red + IR, 100 samples/s)");
}

void setupMpu() {
  uint8_t who = 0;
  if (!i2cRead(MPU6050_ADDR, 0x75, &who, 1)) {
    Serial.println("[MPU6050] NOT FOUND. Check VCC, GND, SDA, SCL.");
    mpuOk = false;
    return;
  }
  i2cWrite(MPU6050_ADDR, 0x6B, 0x00);  // wake up
  delay(100);
  i2cWrite(MPU6050_ADDR, 0x1A, 0x03);  // ~44 Hz low-pass filter
  i2cWrite(MPU6050_ADDR, 0x1C, 0x00);  // +/-2 g
  i2cWrite(MPU6050_ADDR, 0x1B, 0x00);  // +/-250 deg/s
  mpuOk = true;
  Serial.printf("[MPU6050] ready (WHO_AM_I 0x%02X)\n", who);
}

void setupTemp() {
  tempBus.begin();
  if (tempBus.getDeviceCount() == 0 || !tempBus.getAddress(tempAddr, 0)) {
    Serial.printf("[DS18B20] NOT FOUND on GPIO%d. Check DAT, VCC, GND, screw terminals.\n",
                  TEMP_PIN);
    tempOk = false;
    return;
  }
  tempBus.setResolution(tempAddr, 12);
  tempBus.setWaitForConversion(false);
  tempBus.requestTemperaturesByAddress(tempAddr);
  tempRequestedAt = millis();
  tempOk = true;
  Serial.println("[DS18B20] ready");
}

// A loose breadboard wire should not need a reboot: retry once per window.
void retryMissingSensors() {
  if (!pulseOk) setupPulse();
  if (!mpuOk)   setupMpu();
  if (!tempOk)  setupTemp();
}

void showBootSummary() {
  if (!oledOk) return;
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.println("Sensor check");
  oled.println();
  oled.printf("Heart:  %s\n", pulseOk ? "OK" : "MISSING");
  oled.printf("Temp:   %s\n", tempOk  ? "OK" : "MISSING");
  oled.printf("Motion: %s\n", mpuOk   ? "OK" : "MISSING");
  oled.println();
  oled.printf("WiFi: %s\n", WIFI_SSID);
  oled.display();
  delay(2000);
}

// ---------- Pulse / SpO2 ----------

void breakBeatChain() {
  lastBeatIdx = 0;
  ratesFilled = 0;
  rateSpot = 0;
  bpmAvg = 0;
  fingerRun = 0;
  if (win.nIbi > 0 && win.ibi[win.nIbi - 1] != 0 && win.nIbi < MAX_IBIS) {
    win.ibi[win.nIbi++] = 0;  // gap marker: RMSSD must not bridge it
  }
}

void processPpgSample(uint32_t red, uint32_t ir) {
  sampleIdx++;
  lastIR = ir;
  win.ppgSamples++;

  // checkForBeat must see every sample to keep its filter in sync
  bool beat = checkForBeat((int32_t)ir);

  if ((long)ir < FINGER_THRESHOLD) {
    if (fingerRun > 0 || lastBeatIdx) breakBeatChain();
    return;
  }
  win.fingerSamples++;

  // SpO2: ratio of the pulsing (AC) to the steady (DC) part, red vs. IR.
  // DC follows a ~1 s moving average; skip 1.5 s after the finger lands.
  if (fingerRun == 0) { dcRed = red; dcIr = ir; }
  dcRed += 0.01f * ((float)red - dcRed);
  dcIr  += 0.01f * ((float)ir  - dcIr);
  if (fingerRun < 1000) fingerRun++;
  if (fingerRun > 150) {
    float acR = (float)red - dcRed, acI = (float)ir - dcIr;
    win.acRedSq  += acR * acR;
    win.acIrSq   += acI * acI;
    win.dcRedSum += dcRed;
    win.dcIrSum  += dcIr;
    win.spo2N++;
  }

  if (!beat) return;
  if (lastBeatIdx) {
    uint32_t ibiMs = (sampleIdx - lastBeatIdx) * SAMPLE_MS;
    if (ibiMs < 65535 && win.nIbi < MAX_IBIS) {
      win.ibi[win.nIbi++] = (uint16_t)ibiMs;
      win.intervals++;
    }
    float bpm = 60000.0f / ibiMs;
    if (bpm > 30 && bpm < 220) {  // on-screen average only; the window has its own maths
      rates[rateSpot] = (byte)bpm;
      rateSpot = (rateSpot + 1) % RATE_SIZE;
      if (ratesFilled < RATE_SIZE) ratesFilled++;
      int sum = 0;
      for (byte i = 0; i < ratesFilled; i++) sum += rates[i];
      bpmAvg = sum / ratesFilled;
      lastBeatMillis = millis();
      beatLedOffAt = lastBeatMillis + 60;
    }
  }
  lastBeatIdx = sampleIdx;
}

// Reads the MAX30102 FIFO directly. The SparkFun library keeps only the last
// 4 samples it reads, which loses data whenever the loop is a little late;
// the chip itself holds 32 (320 ms).
void drainPpg() {
  uint8_t ptr[3];  // FIFO_WR_PTR (0x04), OVF_COUNTER (0x05), FIFO_RD_PTR (0x06)
  if (!i2cRead(MAX30102_ADDR, 0x04, ptr, 3)) { win.ppgError = true; return; }
  uint8_t wr = ptr[0] & 0x1F, ovf = ptr[1] & 0x1F, rd = ptr[2] & 0x1F;
  int n = (wr - rd) & 0x1F;
  if (ovf) {  // FIFO was full and old samples were overwritten
    n = 32;
    sampleIdx += ovf;
    breakBeatChain();
  }
  while (n > 0) {
    uint8_t chunk = n > 21 ? 21 : n;  // 21 x 6 bytes fits the 128-byte Wire buffer
    uint8_t buf[21 * 6];
    if (!i2cRead(MAX30102_ADDR, 0x07, buf, chunk * 6)) { win.ppgError = true; return; }
    for (uint8_t i = 0; i < chunk; i++) {
      const uint8_t *s = buf + i * 6;
      uint32_t red = (((uint32_t)s[0] << 16) | ((uint32_t)s[1] << 8) | s[2]) & 0x3FFFF;
      uint32_t ir  = (((uint32_t)s[3] << 16) | ((uint32_t)s[4] << 8) | s[5]) & 0x3FFFF;
      processPpgSample(red, ir);
    }
    n -= chunk;
  }
}

// ---------- Temperature and motion ----------

void updateTemp() {
  if (millis() - tempRequestedAt < 1000) return;  // 12-bit conversion ~750 ms; 1 Hz
  float c = tempBus.getTempC(tempAddr);
  // -127 = sensor did not answer, 85 = power-on value (conversion never ran)
  if (c == DEVICE_DISCONNECTED_C || c == 85.0f) {
    skinC = NAN;
    win.tempError = true;
  } else {
    skinC = c;
    win.tempSum += c;
    win.tempN++;
  }
  tempBus.requestTemperaturesByAddress(tempAddr);
  tempRequestedAt = millis();
}

void updateMotion() {
  uint8_t b[14];
  mpuReadOk = i2cRead(MPU6050_ADDR, 0x3B, b, 14);
  if (!mpuReadOk) { win.imuError = true; return; }
  auto word16 = [&](int i) { return (int16_t)((b[i] << 8) | b[i + 1]); };
  ax = word16(0) / 16384.0;  ay = word16(2) / 16384.0;  az = word16(4) / 16384.0;
  gx = word16(8) / 131.0;    gy = word16(10) / 131.0;   gz = word16(12) / 131.0;

  float accelTotal = sqrt(ax * ax + ay * ay + az * az);
  float gyroTotal  = sqrt(gx * gx + gy * gy + gz * gz);
  float dyn = accelTotal - 1.0f;  // gravity removed
  win.motionSq += dyn * dyn;
  win.motionN++;
  if (fabs(dyn) > MOVING_ACCEL_G || gyroTotal > MOVING_GYRO_DPS) lastMovedAt = millis();
}

bool isMoving() { return mpuOk && lastMovedAt != 0 && millis() - lastMovedAt < 1500; }
bool fingerOn() { return pulseOk && lastIR >= FINGER_THRESHOLD; }

// ---------- Closing a window ----------

static void sortU16(uint16_t *a, int n) {
  for (int i = 1; i < n; i++) {
    uint16_t v = a[i];
    int j = i - 1;
    while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; }
    a[j + 1] = v;
  }
}

Reading finishWindow() {
  Reading r;
  memset(&r, 0, sizeof r);
  r.hr = r.rmssd = r.spo2 = r.skinTempC = r.motionRms = NAN;
  r.quality = 0;
  r.endMillis = millis();
  time_t now = time(nullptr);
  r.ts = now > 1700000000 ? (uint32_t)now : 0;

  // Realistic interval: 300..2000 ms (30..200 bpm) and within 25 % of the
  // window's median, which throws out missed and double-counted beats.
  static uint16_t sorted[MAX_IBIS];
  int nCand = 0;
  for (int i = 0; i < win.nIbi; i++) {
    uint16_t v = win.ibi[i];
    if (v >= 300 && v <= 2000) sorted[nCand++] = v;
  }
  float median = 0;
  if (nCand > 0) {
    sortU16(sorted, nCand);
    median = (nCand % 2) ? sorted[nCand / 2] : (sorted[nCand / 2 - 1] + sorted[nCand / 2]) / 2.0f;
  }
  auto valid = [&](uint16_t v) {
    return v >= 300 && v <= 2000 && fabsf(v - median) <= 0.25f * median;
  };

  int nValid = 0;
  float sumValid = 0;
  for (int i = 0; i < win.nIbi; i++) {
    if (valid(win.ibi[i])) { nValid++; sumValid += win.ibi[i]; }
  }

  float fingerFrac = win.ppgSamples ? (float)win.fingerSamples / win.ppgSamples : 0;
  if (nValid >= 5 && win.intervals > 0) {
    r.hr = 60000.0f / (sumValid / nValid);
    // Share of beats with realistic intervals, reduced when the finger was
    // on the sensor for less than 80 % of the window.
    float share = (float)nValid / win.intervals;
    r.quality = share * fminf(1.0f, fingerFrac / 0.8f);

    double sq = 0;
    int nDiff = 0;
    for (int i = 0; i + 1 < win.nIbi; i++) {
      uint16_t a = win.ibi[i], b = win.ibi[i + 1];
      if (valid(a) && valid(b)) {  // gap markers (0) are never valid
        double d = (double)b - a;
        sq += d * d;
        nDiff++;
      }
    }
    if (nDiff >= 4) r.rmssd = sqrt(sq / nDiff);

    // At least 10 s of finger-on signal for SpO2. Uncalibrated (Maxim's
    // generic curve); the dashboard labels it that way.
    if (win.spo2N >= 10 * PPG_HZ && win.dcRedSum > 0 && win.dcIrSum > 0) {
      double acR = sqrt(win.acRedSq / win.spo2N), dcR = win.dcRedSum / win.spo2N;
      double acI = sqrt(win.acIrSq  / win.spo2N), dcI = win.dcIrSum  / win.spo2N;
      if (acI > 0) {
        double R = (acR / dcR) / (acI / dcI);
        if (R > 0.2 && R < 1.8) {
          double s = -45.060 * R * R + 30.354 * R + 94.845;
          r.spo2 = (float)constrain(s, 0.0, 100.0);
        }
      }
    }
  }

  if (win.tempN > 0)   r.skinTempC = win.tempSum / win.tempN;
  if (win.motionN > 0) r.motionRms = sqrt(win.motionSq / win.motionN);

  // One error code per reading, most important first
  const char *err = nullptr;
  if (!pulseOk)                          err = "E_PPG_INIT";
  else if (win.ppgError)                 err = "E_PPG_READ";
  else if (!mpuOk || win.imuError)       err = "E_IMU";
  else if (!tempOk || win.tempError)     err = "E_TEMP";
  if (err) strlcpy(r.error, err, sizeof r.error);

  return r;
}

void printReading(const Reading &r) {
  Serial.print("[WINDOW] ");
  if (isnan(r.hr)) Serial.print("HR -- "); else Serial.printf("HR %.1f ", r.hr);
  if (isnan(r.rmssd)) Serial.print("RMSSD -- "); else Serial.printf("RMSSD %.1f ms ", r.rmssd);
  if (isnan(r.spo2)) Serial.print("SpO2 -- "); else Serial.printf("SpO2 %.1f%% ", r.spo2);
  if (isnan(r.skinTempC)) Serial.print("skin -- "); else Serial.printf("skin %.2f C ", r.skinTempC);
  if (isnan(r.motionRms)) Serial.print("motion -- "); else Serial.printf("motion %.4f g ", r.motionRms);
  Serial.printf("quality %.2f%s%s\n", r.quality, r.error[0] ? " error " : "", r.error);
}

// ---------- LED, screen, serial ----------

void updateLed() {
  uint32_t t = millis() - ledPatternStart;
  bool on = false;
  if (ledPattern == LED_OK) {             // 2 x (100 ms on, 100 ms off)
    if (t >= 400) ledPattern = LED_NONE; else on = (t / 100) % 2 == 0;
  } else if (ledPattern == LED_ERROR) {   // 10 Hz for 5 s
    if (t >= 5000) ledPattern = LED_NONE; else on = (t / 50) % 2 == 0;
  }
  if (ledPattern == LED_NONE) on = beatLedOffAt && millis() < beatLedOffAt;
  digitalWrite(LED_PIN, on ? HIGH : LOW);
}

const char *netLabel() {
  switch (netState) {
    case NET_OK:     return "API ok";
    case NET_PAUSED: return "PAUSED";
    case NET_AUTH:   return "KEY?";
    case NET_ERR:    return "API err";
    case NET_NO_URL: return "SET URL";
    default:         return "WiFi..";
  }
}

void drawScreen() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);

  // Header: network status, buffered readings, heart dot that fills on each beat
  oled.setCursor(0, 0);
  oled.print(netLabel());
  if (bufferedCount > 0) oled.printf(" buf%d", bufferedCount);
  if (bpmAvg > 0 && millis() - lastBeatMillis < 200) oled.fillCircle(122, 4, 4, SSD1306_WHITE);
  else                                                oled.drawCircle(122, 4, 4, SSD1306_WHITE);

  if (monitoringPaused) {
    oled.setTextSize(2);
    oled.setCursor(0, 20);
    oled.println("PAUSED");
    oled.setTextSize(1);
    oled.setCursor(0, 44);
    oled.println("Resume from the");
    oled.println("dashboard");
    oled.display();
    return;
  }

  // Big BPM number
  oled.setCursor(0, 12);
  if (!pulseOk) {
    oled.print("pulse sensor missing");
  } else {
    oled.setTextSize(3);
    if (!fingerOn())      oled.print("--");
    else if (bpmAvg == 0) oled.print("..");
    else                  oled.print(bpmAvg);
    oled.setTextSize(1);
    oled.setCursor(64, 14);
    oled.print("BPM");
  }
  // Seconds until this window is sent
  uint32_t elapsed = (millis() - win.startMs) / 1000;
  oled.setCursor(64, 28);
  oled.printf("send %2lus", (unsigned long)(elapsed < windowSeconds ? windowSeconds - elapsed : 0));

  // Hint line
  oled.setTextSize(1);
  oled.setCursor(0, 40);
  if (pulseOk && !fingerOn())        oled.print("place finger");
  else if (fingerOn() && isMoving()) oled.print("hold still");

  oled.setCursor(0, 48);
  oled.print("Skin   ");
  if (!tempOk)           oled.print("missing");
  else if (isnan(skinC)) oled.print("error");
  else                   oled.printf("%.1f C", skinC);

  oled.setCursor(0, 56);
  oled.print("Motion ");
  if (!mpuOk)          oled.print("missing");
  else if (!mpuReadOk) oled.print("error");
  else                 oled.print(isMoving() ? "moving" : "still");

  oled.display();
}

void printStatus() {
  Serial.printf("[%s] ", netLabel());
  if (monitoringPaused) { Serial.println("monitoring paused from the dashboard"); return; }
  Serial.print("Pulse: ");
  if (!pulseOk)         Serial.print("missing");
  else if (!fingerOn()) Serial.printf("no finger (IR %ld)", lastIR);
  else if (bpmAvg == 0) Serial.printf("waiting (IR %ld)", lastIR);
  else                  Serial.printf("%d BPM (IR %ld)", bpmAvg, lastIR);

  Serial.print("  |  Temp: ");
  if (!tempOk)           Serial.print("missing");
  else if (isnan(skinC)) Serial.print("error");
  else                   Serial.printf("%.2f C", skinC);

  Serial.print("  |  Motion: ");
  if (!mpuOk)          Serial.println("missing");
  else if (!mpuReadOk) Serial.println("error");
  else Serial.printf("%s, accel %+.2f %+.2f %+.2f g\n", isMoving() ? "moving" : "still", ax, ay, az);
}

// ---------- Pause handling ----------

void sleepSensors() {
  if (pulseOk) pulse.shutDown();  // LEDs off
  sensorsAsleep = true;
  breakBeatChain();
  Serial.println("[MONITOR] paused by the dashboard: sensors off, check-ins continue");
}

void wakeSensors() {
  if (pulseOk) {
    pulse.wakeUp();
    pulse.clearFIFO();
  }
  sensorsAsleep = false;
  breakBeatChain();
  resetWindow();
  Serial.println("[MONITOR] resumed: new 60 s window started");
}

void sensorTask(void *) {
  unsigned long lastMotion = 0, lastScreen = 0, lastPrint = 0;
  resetWindow();

  for (;;) {
    unsigned long now = millis();

    if (monitoringPaused && !sensorsAsleep) sleepSensors();
    if (!monitoringPaused && sensorsAsleep) wakeSensors();

    if (!sensorsAsleep) {
      if (pulseOk) drainPpg();
      if (tempOk)  updateTemp();
      if (mpuOk && now - lastMotion >= 40) {  // 25 Hz
        lastMotion = now;
        updateMotion();
      }

      if (now - win.startMs >= (uint32_t)windowSeconds * 1000UL) {
        Reading r = finishWindow();
        printReading(r);
        if (xQueueSend(readingQueue, &r, 0) != pdTRUE) {
          Serial.println("[WINDOW] queue full, reading dropped");
        }
        resetWindow();
        retryMissingSensors();
      }
    }

    updateLed();

    if (oledOk && now - lastScreen >= 250) {
      lastScreen = now;
      if (pulseOk && !sensorsAsleep) drainPpg();  // keep the FIFO short before the ~25 ms redraw
      drawScreen();
    }

    if (now - lastPrint >= 1000) {
      lastPrint = now;
      printStatus();
    }

    vTaskDelay(pdMS_TO_TICKS(10));  // FIFO fills in 320 ms, so 10 ms polling is plenty
  }
}

// =====================================================================
//                              NETWORK SIDE
// =====================================================================

static Reading ring[BUF_SIZE];
static int ringHead = 0, ringCount = 0;
static char pendingError[24] = "";  // network error, reported with the next reading
static bool urlIsPlaceholder = false;
static bool useTls = false;

static void push(const Reading &r) {
  if (ringCount == BUF_SIZE) { ringHead = (ringHead + 1) % BUF_SIZE; ringCount--; }  // drop oldest
  ring[(ringHead + ringCount) % BUF_SIZE] = r;
  ringCount++;
  bufferedCount = ringCount;
}

static void putNum(JsonObject o, const char *key, float v, float scale) {
  if (!isnan(v)) o[key] = roundf(v * scale) / scale;
}

// Returns the HTTP status, or a negative HTTPClient error code.
static int post(const char *path, const String &body, JsonDocument &reply) {
  static WiFiClient plain;
  static WiFiClientSecure tls;
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  String url = String(API_BASE) + path;
  bool started;
  if (useTls) {
    // Encrypted, but the server certificate is not checked yet. For the final
    // build pin the root CA with tls.setCACert(...) (docs/ESP32_CONNECTIVITY.md, sec. 4).
    tls.setInsecure();
    started = http.begin(tls, url);
  } else {
    started = http.begin(plain, url);
  }
  if (!started) return -1;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", DEVICE_KEY);
  int code = http.POST(body);
  if (code == 200) deserializeJson(reply, http.getString());
  else if (code > 0) Serial.printf("[API] %s -> HTTP %d: %s\n", path, code, http.getString().substring(0, 160).c_str());
  else Serial.printf("[API] %s -> %s\n", path, http.errorToString(code).c_str());
  http.end();
  return code;
}

static void applyServerState(JsonDocument &reply) {
  bool paused = reply["monitoringPaused"] | false;
  if (paused != monitoringPaused) {
    Serial.printf("[API] server says: %s\n", paused ? "PAUSE" : "RESUME");
  }
  monitoringPaused = paused;
  int interval = reply["intervalS"] | 60;
  windowSeconds = constrain(interval, 10, 600);

  // Clock fallback when NTP has not answered yet
  long serverTime = reply["serverTime"] | 0L;
  if (time(nullptr) < 1700000000 && serverTime > 1700000000) {
    struct timeval tv = { (time_t)serverTime, 0 };
    settimeofday(&tv, nullptr);
    Serial.println("[TIME] clock set from serverTime");
  }
}

static void handleError(int code) {
  if (code == 401) {
    strlcpy(pendingError, "E_AUTH", sizeof pendingError);
    netState = NET_AUTH;
    Serial.println("[API] 401: DEVICE_KEY in secrets.h does not match the API's Devices config");
    startLed(LED_ERROR);
  } else if (code == 400) {
    strlcpy(pendingError, "E_HTTP_400", sizeof pendingError);
    netState = NET_ERR;
    startLed(LED_ERROR);
  } else {
    strlcpy(pendingError, code < 0 ? "E_NET" : "E_HTTP_5XX", sizeof pendingError);
    netState = NET_ERR;  // keep the buffer, retry next cycle; no blink = nothing sent
  }
}

static void uploadReadings() {
  JsonDocument doc;
  doc["fw"] = FW_VERSION;
  doc["rssi"] = WiFi.RSSI();
  JsonArray arr = doc["readings"].to<JsonArray>();
  uint32_t now = millis();
  int sent = ringCount;
  for (int i = 0; i < sent; i++) {
    Reading &r = ring[(ringHead + i) % BUF_SIZE];
    if (pendingError[0] && !r.error[0]) strlcpy(r.error, pendingError, sizeof r.error);
    JsonObject o = arr.add<JsonObject>();
    if (r.ts) o["ts"] = r.ts;
    else      o["ageS"] = (now - r.endMillis) / 1000;
    putNum(o, "hr", r.hr, 10);
    putNum(o, "rmssd", r.rmssd, 10);
    putNum(o, "spo2", r.spo2, 10);
    putNum(o, "skinTempC", r.skinTempC, 100);
    putNum(o, "motionRms", r.motionRms, 10000);
    o["quality"] = isnan(r.quality) ? 0 : roundf(r.quality * 1000) / 1000;
    if (r.error[0]) o["error"] = r.error;
    else            o["error"] = nullptr;
  }
  String body;
  serializeJson(doc, body);

  JsonDocument reply;
  int code = post("/api/device/readings", body, reply);
  if (code == 200) {
    ringHead = (ringHead + sent) % BUF_SIZE;  // forget what the server now has
    ringCount -= sent;
    bufferedCount = ringCount;
    pendingError[0] = '\0';
    applyServerState(reply);
    netState = monitoringPaused ? NET_PAUSED : NET_OK;
    Serial.printf("[API] sent %d: accepted %d, duplicates %d, rejected %d\n", sent,
                  (int)(reply["accepted"] | 0), (int)(reply["duplicates"] | 0),
                  (int)(reply["rejected"] | 0));
    startLed(LED_OK);
  } else {
    if (code == 400) { ringCount = 0; bufferedCount = 0; }  // malformed: retrying will not help
    handleError(code);
  }
}

static void checkin() {
  JsonDocument doc, reply;
  doc["fw"] = FW_VERSION;
  doc["rssi"] = WiFi.RSSI();
  if (pendingError[0]) doc["error"] = pendingError;
  String body;
  serializeJson(doc, body);
  int code = post("/api/device/checkin", body, reply);
  if (code == 200) {
    pendingError[0] = '\0';
    applyServerState(reply);
    netState = monitoringPaused ? NET_PAUSED : NET_OK;
    Serial.printf("[API] check-in ok, monitoring %s\n", monitoringPaused ? "paused" : "running");
  } else {
    handleError(code);
  }
}

static void beginWifi() {
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  if (LOW_TX_POWER) WiFi.setTxPower(WIFI_POWER_8_5dBm);
}

static void explainWifi() {
  switch (WiFi.status()) {
    case WL_NO_SSID_AVAIL:
      Serial.printf("[WIFI] \"%s\" not found. Is the hotspot on and set to 2.4 GHz "
                    "(Android: Hotspot > Band > 2.4 GHz; iPhone: Maximize Compatibility)?\n", WIFI_SSID);
      break;
    case WL_CONNECT_FAILED:
      Serial.println("[WIFI] connection refused: check WIFI_PASS in secrets.h");
      break;
    default:
      Serial.printf("[WIFI] still connecting to \"%s\" (status %d)\n", WIFI_SSID, WiFi.status());
  }
}

void netTask(void *) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  beginWifi();
  Serial.printf("[WIFI] connecting to \"%s\"...\n", WIFI_SSID);

  bool connected = false, timeStarted = false, needCheckin = true;
  uint32_t lastBegin = millis(), nextAttempt = 0;
  Reading r;

  for (;;) {
    if (xQueueReceive(readingQueue, &r, pdMS_TO_TICKS(1000)) == pdTRUE) {
      push(r);
      nextAttempt = millis();  // send a fresh reading right away
    }

    if (WiFi.status() != WL_CONNECTED) {
      if (connected) {
        Serial.println("[WIFI] connection lost, buffering readings");
        connected = false;
      }
      netState = NET_WIFI;
      if (millis() - lastBegin > 20000) {
        explainWifi();
        beginWifi();
        lastBegin = millis();
      }
      continue;
    }

    if (!connected) {
      connected = true;
      Serial.printf("[WIFI] connected, IP %s, signal %d dBm\n",
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      if (!timeStarted) {
        configTime(0, 0, "pool.ntp.org", "time.google.com");
        timeStarted = true;
      }
      needCheckin = true;
      nextAttempt = millis();
    }

    if (urlIsPlaceholder) { netState = NET_NO_URL; continue; }
    if ((int32_t)(millis() - nextAttempt) < 0) continue;

    if (ringCount > 0)                      uploadReadings();
    else if (monitoringPaused || needCheckin) checkin();
    else continue;  // nothing to send until the next window closes

    needCheckin = false;
    nextAttempt = millis() + (uint32_t)windowSeconds * 1000UL;
  }
}

// =====================================================================

void setup() {
  Serial.begin(115200);
  unsigned long t0 = millis();
  while (!Serial && millis() - t0 < 3000) {}

  pinMode(LED_PIN, OUTPUT);
  for (int i = 0; i < 3; i++) {  // LED self-test
    digitalWrite(LED_PIN, HIGH); delay(150);
    digitalWrite(LED_PIN, LOW);  delay(150);
  }

  Serial.printf("\n=== MonkeysPaw firmware %s ===\n", FW_VERSION);
  useTls = strncmp(API_BASE, "https://", 8) == 0;
  urlIsPlaceholder = strstr(API_BASE, "X.X") != nullptr;
  Serial.printf("[API] %s%s\n", API_BASE, useTls ? " (TLS)" : "");
  if (urlIsPlaceholder) {
    Serial.println("[API] API_BASE in secrets.h is still a placeholder. Set it to your PC's IP "
                   "(e.g. http://192.168.43.120:5014) or your Vercel URL, then upload again.");
  }

  setupI2C();
  setupOled();
  setupPulse();
  setupMpu();
  setupTemp();
  showBootSummary();

  readingQueue = xQueueCreate(4, sizeof(Reading));
  // Sampling outranks networking, so a slow HTTPS request never makes the
  // MAX30102 FIFO overflow.
  xTaskCreate(sensorTask, "sensor", 8192, nullptr, 3, nullptr);
  xTaskCreate(netTask, "net", 12288, nullptr, 2, nullptr);
}

void loop() {
  vTaskDelete(nullptr);  // all work happens in sensorTask and netTask
}
