#include "network_task.h"
#include "secrets.h"
#include "settings.h"
#include "shared_state.h"
#include "status_led.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <math.h>
#include <sys/time.h>
#include <time.h>

static const uint32_t WIFI_RETRY_MS          = 20000;
static const int      DEFAULT_WINDOW_SECONDS = 60;
static const int      MIN_WINDOW_SECONDS     = 10;
static const int      MAX_WINDOW_SECONDS     = 600;

static bool apiUsesTls          = false;
static bool apiUrlIsPlaceholder = false;

// Network error to report with the next reading or check-in, empty = none
static char pendingError[24] = "";

void checkApiSettings() {
  apiUsesTls = strncmp(API_BASE, "https://", 8) == 0;
  apiUrlIsPlaceholder = strstr(API_BASE, "X.X") != nullptr;

  Serial.printf("[API] %s%s\n", API_BASE, apiUsesTls ? " (TLS)" : "");
  if (apiUrlIsPlaceholder) {
    Serial.println("[API] API_BASE in secrets.h is still a placeholder. Set it to your PC's IP "
                   "(e.g. http://192.168.43.120:5014) or your Vercel URL, then upload again.");
  }
}

// ---------- Readings waiting to be sent (ring buffer) ----------

static Reading bufferedReadings[MAX_BUFFERED_READINGS];
static int oldestIndex   = 0;
static int bufferedCount = 0;

static Reading &bufferedReading(int age) {  // 0 = oldest
  return bufferedReadings[(oldestIndex + age) % MAX_BUFFERED_READINGS];
}

static void bufferReading(const Reading &reading) {
  if (bufferedCount == MAX_BUFFERED_READINGS) {  // full: drop the oldest
    oldestIndex = (oldestIndex + 1) % MAX_BUFFERED_READINGS;
    bufferedCount--;
  }
  bufferedReading(bufferedCount) = reading;
  bufferedCount++;
  bufferedReadingCount = bufferedCount;
}

static void forgetOldestReadings(int count) {
  oldestIndex = (oldestIndex + count) % MAX_BUFFERED_READINGS;
  bufferedCount -= count;
  bufferedReadingCount = bufferedCount;
}

// ---------- HTTP ----------

// Returns the HTTP status, or a negative HTTPClient error code.
static int postJson(const char *path, const JsonDocument &request, JsonDocument &reply) {
  static WiFiClient plainClient;
  static WiFiClientSecure tlsClient;

  String body;
  serializeJson(request, body);

  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  String url = String(API_BASE) + path;
  bool started;
  if (apiUsesTls) {
    // Encrypted, but the server certificate is not checked yet. For the final build
    // pin the root CA with tlsClient.setCACert(...) (docs/ESP32_CONNECTIVITY.md, sec. 4).
    tlsClient.setInsecure();
    started = http.begin(tlsClient, url);
  } else {
    started = http.begin(plainClient, url);
  }
  if (!started) return HTTPC_ERROR_CONNECTION_REFUSED;

  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", DEVICE_KEY);
  int status = http.POST(body);

  if (status == HTTP_CODE_OK) {
    deserializeJson(reply, http.getString());
  } else if (status > 0) {
    String shortReply = http.getString().substring(0, 160);
    Serial.printf("[API] %s -> HTTP %d: %s\n", path, status, shortReply.c_str());
  } else {
    Serial.printf("[API] %s -> %s\n", path, http.errorToString(status).c_str());
  }
  http.end();
  return status;
}

// ---------- Server replies ----------

// Clock fallback when NTP has not answered yet.
static void setClockIfNeeded(time_t serverTime) {
  if (isClockSynced(time(nullptr)) || !isClockSynced(serverTime)) return;
  struct timeval newTime = { serverTime, 0 };
  settimeofday(&newTime, nullptr);
  Serial.println("[TIME] clock set from serverTime");
}

// The server repeats the same sosId for a few minutes; each one is played once.
static void playNewSos(uint32_t sosId) {
  static uint32_t lastPlayedSosId = 0;
  if (sosId == 0 || sosId == lastPlayedSosId) return;
  lastPlayedSosId = sosId;
  Serial.println("[API] SOS from the dashboard");
  startLedPattern(LED_SOS);
}

static void applyServerState(const JsonDocument &reply) {
  bool shouldPause = reply["monitoringPaused"] | false;
  if (shouldPause != monitoringPaused) {
    Serial.printf("[API] server says: %s\n", shouldPause ? "PAUSE" : "RESUME");
  }
  monitoringPaused = shouldPause;

  int requestedSeconds = reply["intervalS"] | DEFAULT_WINDOW_SECONDS;
  windowSeconds = constrain(requestedSeconds, MIN_WINDOW_SECONDS, MAX_WINDOW_SECONDS);

  setClockIfNeeded(reply["serverTime"] | 0L);
  playNewSos(reply["sosId"] | 0UL);
}

static void handleSuccess(const JsonDocument &reply) {
  pendingError[0] = '\0';
  applyServerState(reply);
  networkState = monitoringPaused ? NETWORK_PAUSED : NETWORK_OK;
}

static void setPendingError(const char *errorCode) {
  strlcpy(pendingError, errorCode, sizeof pendingError);
}

static void handleFailure(int status) {
  if (status == HTTP_CODE_UNAUTHORIZED) {
    setPendingError("E_AUTH");
    networkState = NETWORK_KEY_REJECTED;
    Serial.println("[API] 401: DEVICE_KEY in secrets.h does not match the API's Devices config");
    startLedPattern(LED_UPLOAD_ERROR);
  } else if (status == HTTP_CODE_BAD_REQUEST) {
    setPendingError("E_HTTP_400");
    networkState = NETWORK_API_ERROR;
    startLedPattern(LED_UPLOAD_ERROR);
  } else {
    // Readings stay buffered for the next attempt; no blink = nothing sent
    setPendingError(status < 0 ? "E_NET" : "E_HTTP_5XX");
    networkState = NETWORK_API_ERROR;
  }
}

// ---------- Requests ----------

static void addDeviceInfo(JsonDocument &request) {
  request["fw"] = FIRMWARE_VERSION;
  request["rssi"] = WiFi.RSSI();
}

static float roundToDecimals(float value, float powerOfTen) {  // 10 = 1 decimal, 100 = 2, ...
  return roundf(value * powerOfTen) / powerOfTen;
}

// Leaves the field out when the value is not available.
static void addIfAvailable(JsonObject json, const char *key, float value, float powerOfTen) {
  if (!isnan(value)) json[key] = roundToDecimals(value, powerOfTen);
}

static void addReading(JsonArray readings, Reading &reading, uint32_t now) {
  JsonObject json = readings.add<JsonObject>();

  bool hasTimestamp = reading.unixTime != 0;
  if (hasTimestamp) json["ts"] = reading.unixTime;
  else              json["ageS"] = (now - reading.endMillis) / 1000;

  addIfAvailable(json, "hr",        reading.heartRateBpm, 10);
  addIfAvailable(json, "rmssd",     reading.rmssdMs,      10);
  addIfAvailable(json, "spo2",      reading.spo2Percent,  10);
  addIfAvailable(json, "skinTempC", reading.skinTempC,    100);
  addIfAvailable(json, "motionRms", reading.motionRmsG,   10000);
  json["quality"] = isnan(reading.quality) ? 0 : roundToDecimals(reading.quality, 1000);

  if (reading.error[0] != '\0') json["error"] = reading.error;
  else                          json["error"] = nullptr;
}

static void uploadReadings() {
  JsonDocument request;
  addDeviceInfo(request);
  JsonArray readings = request["readings"].to<JsonArray>();

  uint32_t now = millis();
  int sentCount = bufferedCount;
  for (int i = 0; i < sentCount; i++) {
    Reading &reading = bufferedReading(i);
    bool hasOwnError = reading.error[0] != '\0';
    if (!hasOwnError) strlcpy(reading.error, pendingError, sizeof reading.error);
    addReading(readings, reading, now);
  }

  JsonDocument reply;
  int status = postJson("/api/device/readings", request, reply);

  if (status == HTTP_CODE_OK) {
    forgetOldestReadings(sentCount);
    handleSuccess(reply);
    Serial.printf("[API] sent %d: accepted %d, duplicates %d, rejected %d\n", sentCount,
                  (int)(reply["accepted"] | 0), (int)(reply["duplicates"] | 0),
                  (int)(reply["rejected"] | 0));
    startLedPattern(LED_UPLOAD_OK);
  } else {
    bool readingsAreMalformed = status == HTTP_CODE_BAD_REQUEST;
    if (readingsAreMalformed) forgetOldestReadings(sentCount);  // retrying will not help
    handleFailure(status);
  }
}

// Tells the server the device is alive and asks about pause and SOS.
static void checkIn() {
  bool wasOk = networkState == NETWORK_OK || networkState == NETWORK_PAUSED;

  JsonDocument request;
  addDeviceInfo(request);
  if (pendingError[0] != '\0') request["error"] = pendingError;

  JsonDocument reply;
  int status = postJson("/api/device/checkin", request, reply);

  if (status == HTTP_CODE_OK) {
    handleSuccess(reply);
    if (!wasOk) {  // not every 5 s, that would flood the log
      Serial.printf("[API] check-in ok, monitoring %s\n", monitoringPaused ? "paused" : "running");
    }
  } else {
    handleFailure(status);
  }
}

// ---------- Wi-Fi ----------

static void beginWifi() {
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  if (LOW_TX_POWER) WiFi.setTxPower(WIFI_POWER_8_5dBm);
}

static void explainWifiProblem() {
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

static void printWifiConnected() {
  Serial.printf("[WIFI] connected, IP %s, signal %d dBm\n",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());
}

// ---------- Task ----------

// Correct even when millis() wraps around after 49 days.
static bool hasTimeCome(uint32_t dueMillis) {
  return (int32_t)(millis() - dueMillis) >= 0;
}

void networkTask(void *) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  beginWifi();
  Serial.printf("[WIFI] connecting to \"%s\"...\n", WIFI_SSID);

  bool wifiConnected = false;
  bool ntpStarted    = false;
  uint32_t lastWifiAttemptAt = millis();
  uint32_t nextUploadAt      = 0;
  uint32_t nextCheckInAt     = 0;

  for (;;) {
    // 1. Collect a finished reading (this wait also paces the loop)
    Reading reading;
    if (xQueueReceive(readingQueue, &reading, pdMS_TO_TICKS(1000)) == pdTRUE) {
      bufferReading(reading);
      nextUploadAt = millis();  // send a fresh reading right away
    }

    // 2. Without Wi-Fi, keep buffering and retry the connection
    if (WiFi.status() != WL_CONNECTED) {
      if (wifiConnected) {
        Serial.println("[WIFI] connection lost, buffering readings");
        wifiConnected = false;
      }
      networkState = NETWORK_WIFI_CONNECTING;
      if (millis() - lastWifiAttemptAt > WIFI_RETRY_MS) {
        explainWifiProblem();
        beginWifi();
        lastWifiAttemptAt = millis();
      }
      continue;
    }

    // 3. Wi-Fi has just come up
    if (!wifiConnected) {
      wifiConnected = true;
      printWifiConnected();
      if (!ntpStarted) {
        configTime(0, 0, "pool.ntp.org", "time.google.com");
        ntpStarted = true;
      }
      nextUploadAt  = millis();
      nextCheckInAt = millis();
    }

    // 4. Talk to the server when it is time
    if (apiUrlIsPlaceholder) {
      networkState = NETWORK_URL_NOT_SET;
      continue;
    }
    uint32_t windowMs = (uint32_t)windowSeconds * 1000UL;
    if (bufferedCount > 0 && hasTimeCome(nextUploadAt)) {
      uploadReadings();
      nextUploadAt = millis() + windowMs;
    } else if (hasTimeCome(nextCheckInAt)) {
      checkIn();
    } else {
      continue;
    }

    // Every reply carries pause and SOS, so an upload also counts as a check-in.
    // A rejected key will not fix itself in 5 s.
    nextCheckInAt = millis() + (networkState == NETWORK_KEY_REJECTED ? windowMs : CHECK_IN_INTERVAL_MS);
  }
}
