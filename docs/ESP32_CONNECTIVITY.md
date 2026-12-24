# ESP32 → backend connectivity plan

How the ESP32-C3 SuperMini gets one 60-second reading to the ASP.NET Core API,
and how it learns that the doctor paused monitoring. The backend side of this
contract is implemented in `monkeyspaw/Controllers/DeviceApiController.cs`, the
device side in `ESP32-Firmware/ESP32-Firmware.ino` (settings in `ESP32-Firmware/secrets.h`).

## 1. The path a reading takes

```
ESP32-C3 ──Wi-Fi (2.4 GHz, WPA2)──► router / phone hotspot ──Internet──►
   HTTPS POST https://<your-app>.vercel.app/api/device/readings
      └─► Vercel ──► "api" service (ASP.NET Core container) ──► PostgreSQL (Supabase)
                                         ▲
Doctor's browser ──► "dashboard" service ┘  (polls /api/devices/{id}/live every 15 s)
```

```mermaid
sequenceDiagram
    participant D as ESP32
    participant A as API (Vercel)
    participant DB as PostgreSQL
    participant UI as Dashboard
    loop every 60 s
        D->>D: close 60 s window → HR, RMSSD, SpO₂, skin temp, motion RMS, quality
        D->>A: POST /api/device/readings (X-Device-Key)
        A->>DB: store, classify vs. baseline, check alert rules
        A-->>D: 200 {accepted, monitoringPaused, serverTime}
        D->>D: LED blinks twice, apply pause flag
    end
    UI->>A: GET /api/devices/1/live?afterId=…
    A-->>UI: new readings, open alerts, baseline, active scenario
    UI->>A: PUT /api/devices/1/monitoring {paused:true}
    Note over D,A: the device sees the pause in the reply to its next POST
```

**Why plain HTTPS POST, not MQTT or WebSockets:** the document asks for one
reading per minute and pause/resume "in the reply to the next POST". A single
request per minute is simple to make reliable, passes through any network
(campus Wi-Fi, phone hotspot), and fits a serverless host. MQTT would need an
always-on broker and subscriber, which Vercel does not run.

## 2. The contract

### `POST /api/device/readings`

Headers:

| Header | Value |
|---|---|
| `Content-Type` | `application/json` |
| `X-Device-Key` | the device's secret key (see §7) |

Body: normally one reading; after a Wi-Fi outage, up to 30 buffered readings, oldest first.

```json
{
  "fw": "0.3.1",
  "rssi": -61,
  "readings": [
    {
      "ts": 1761400860,
      "hr": 72.4,
      "rmssd": 41.8,
      "spo2": 97.1,
      "skinTempC": 33.42,
      "motionRms": 0.0123,
      "quality": 0.93,
      "error": null
    }
  ]
}
```

| Field | Unit / range | Notes |
|---|---|---|
| `fw` | string ≤ 32 | firmware version, shown on the dashboard |
| `rssi` | dBm | `WiFi.RSSI()` |
| `ts` | Unix seconds (UTC) | end of the 60 s window. Needs NTP (§4) |
| `ageS` | seconds | **instead of `ts`** when the clock is not synced: seconds from the end of the window until this request is sent. The server computes `now − ageS` |
| `hr` | bpm, 0–300 or `null` | `null` when no beats were detected |
| `rmssd` | ms, 0–2000 or `null` | |
| `spo2` | %, 0–100 or `null` | uncalibrated, display + alert only |
| `skinTempC` | °C, −20…60 or `null` | `null` if the DS18B20 read fails |
| `motionRms` | g, 0–16 or `null` | RMS of acceleration magnitude minus 1 g |
| `quality` | 0–1, **required** | share of beats with realistic intervals. Send `0` when no pulse was found |
| `error` | string ≤ 64 or `null` | code of the last unhandled error since the previous successful upload (§6) |

Response `200 OK`:

```json
{ "accepted": 1, "duplicates": 0, "rejected": 0, "monitoringPaused": false, "intervalS": 60, "serverTime": 1761400862 }
```

### `POST /api/device/checkin`

Sent every 60 s **while monitoring is paused** (no measuring). Same header, optional body
`{ "fw": "0.3.1", "rssi": -61, "error": null }`, same response shape. It keeps the device
"online" on the dashboard, and `monitoringPaused: false` tells it to resume.

### What the firmware does with each outcome

| Result | Meaning | Firmware action |
|---|---|---|
| `200` | stored | remove the sent readings from the buffer, LED 2× quick blink, apply `monitoringPaused`, adopt `intervalS` |
| `400` | batch malformed (0 or > 30 readings) | drop the batch (retrying will not help), fast-blink 5 s, set error `E_HTTP_400` |
| `401` | wrong/missing key | keep buffering, fast-blink 5 s, set error `E_AUTH`, show "KEY?" on the OLED |
| `5xx`, timeout, DNS/TLS failure, no Wi-Fi | server or network problem | keep the readings in the buffer, retry on the next cycle. No blink means nothing was sent (as in the document) |

Re-sending is safe. The server keeps one reading per device per second, so a
batch that was stored but whose reply got lost comes back as `duplicates`, not
double rows. A single implausible value (for example `hr: 999` from a glitch)
is counted in `rejected` and the rest of the batch is still stored.

## 3. Firmware structure

The MAX30102 samples at 400 Hz and its FIFO holds only 32 samples (80 ms). One
HTTPS request (TLS handshake included) takes 1–3 s on an ESP32-C3. If the upload
ran in the sampling loop, every minute would lose a second of PPG. So split the
work into two FreeRTOS tasks:

| Task | Priority | Does |
|---|---|---|
| `sensorTask` | high | drains the MAX30102 FIFO every ~25 ms, MPU6050 at 25 Hz, DS18B20 at 1 Hz; every 60 s computes the features and sends a `Reading` struct to `readingQueue` |
| `netTask` | low | owns Wi-Fi, the 30-slot ring buffer and all HTTP; waits on `readingQueue` with a 60 s timeout; updates the OLED status line |

```
netTask loop:
  wait up to 60 s for a Reading from readingQueue
  if got one: push into ring buffer (when full, the oldest is overwritten)
  if Wi-Fi down: WiFi.reconnect(); continue
  if paused:   POST /checkin
  else if buffer not empty: POST /readings with the whole buffer
  apply response (pause flag, LED, error state)
```

When `monitoringPaused` becomes `true`, `netTask` sets a flag the sensor task
reads: it stops sampling and puts the MAX30102 into shutdown mode (LEDs off). Check-ins
continue every minute; when the reply says `false`, sampling resumes, and the
resume takes effect within 60 s.

## 4. Wi-Fi, time, TLS

**Wi-Fi.** Station mode, credentials in `secrets.h` (never committed).
`WiFi.setAutoReconnect(true)`. Some SuperMini boards have a weak antenna
layout and fail to associate at full power; if that happens, call
`WiFi.setTxPower(WIFI_POWER_8_5dBm)` after `WiFi.begin()`. Campus networks such as
eduroam use WPA2-Enterprise, which needs a lot of extra firmware. For demos, use a
phone hotspot (2.4 GHz).

**Time.** After Wi-Fi connects: `configTime(0, 0, "pool.ntp.org", "time.google.com")`.
Once `time(nullptr)` is past 2024, stamp each window with `ts`. Until then, store
`millis()` at the end of the window and send `ageS` instead. NTP is also needed
for TLS, because certificate validity dates cannot be checked without a clock.
`serverTime` in every reply is a fallback for setting the clock.

**TLS.** Always verify the server certificate in the final build.
`*.vercel.app` certificates currently chain to **GTS Root R1** (Google Trust
Services), cross-signed by **GlobalSign Root CA**. Put both root PEMs in one string
and pass it to `WiFiClientSecure::setCACert()`. With a custom domain, check the
chain with
`openssl s_client -connect your-domain:443 -showcerts` and add that root (often
ISRG Root X1 for Let's Encrypt). A more future-proof alternative is the ESP-IDF
certificate bundle (`setCACertBundle`); see the Arduino-ESP32 `NetworkClientSecure`
docs for your core version. `setInsecure()` is acceptable only for the very
first bring-up.

**Cold starts.** Vercel stops the API after 5 idle minutes. The device posting
every 60 s keeps it warm, but the first request after a deploy or a long
outage can take a few seconds, so use an HTTP timeout of 15 s.

## 5. Reference code (network task, Arduino-ESP32 + ArduinoJson 7)

Not compiled yet. It is here to fix the interface; adapt names to your sketch.

```cpp
// secrets.h — keep out of git
#define WIFI_SSID   "your-hotspot"
#define WIFI_PASS   "..."
#define API_BASE    "https://your-app.vercel.app"   // local test: "http://192.168.1.50:5014"
#define DEVICE_KEY  "paste-the-random-key-here"
```

```cpp
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "secrets.h"

#define FW_VERSION "0.1.0"
#define BUF_SIZE 30

struct Reading {
  uint32_t ts;          // 0 = clock not synced, use endMillis
  uint32_t endMillis;
  float hr, rmssd, spo2, skinTempC, motionRms, quality;  // NAN = not available
  char error[24];
};

extern QueueHandle_t readingQueue;      // filled by sensorTask
extern const char ROOT_CA[];            // GTS Root R1 + GlobalSign Root CA, PEM
volatile bool monitoringPaused = false; // read by sensorTask
char pendingError[24] = "";             // last unhandled error, sent with next reading

static Reading buf[BUF_SIZE];
static size_t head = 0, count = 0;

static void push(const Reading& r) {
  if (count == BUF_SIZE) { head = (head + 1) % BUF_SIZE; count--; }  // drop oldest
  buf[(head + count) % BUF_SIZE] = r;
  count++;
}

static void putNum(JsonObject o, const char* key, float v) { if (!isnan(v)) o[key] = v; }

// Returns the HTTP status, or a negative HTTPClient error code.
static int post(const char* path, const String& body, JsonDocument& reply) {
  WiFiClientSecure tls;
  tls.setCACert(ROOT_CA);
  HTTPClient http;
  http.setTimeout(15000);
  if (!http.begin(tls, String(API_BASE) + path)) return -1;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Key", DEVICE_KEY);
  int code = http.POST(body);
  if (code == 200) deserializeJson(reply, http.getString());
  http.end();
  return code;
}

static void handleReply(int code, JsonDocument& reply, size_t sent) {
  if (code == 200) {
    head = (head + sent) % BUF_SIZE;  // forget what the server has now
    count -= sent;
    monitoringPaused = reply["monitoringPaused"] | false;
    pendingError[0] = '\0';
    blinkOk();                        // 2 × 100 ms
  } else if (code == 400) {
    count = 0;                        // malformed batch: retrying will not help
    strlcpy(pendingError, "E_HTTP_400", sizeof pendingError);
    blinkError();                     // 10 Hz for 5 s
  } else if (code == 401) {
    strlcpy(pendingError, "E_AUTH", sizeof pendingError);
    blinkError();
  } else {
    strlcpy(pendingError, code < 0 ? "E_NET" : "E_HTTP_5XX", sizeof pendingError);
    // keep the buffer, try again next cycle; no blink = nothing sent
  }
}

static void uploadReadings() {
  JsonDocument doc;
  doc["fw"] = FW_VERSION;
  doc["rssi"] = WiFi.RSSI();
  JsonArray arr = doc["readings"].to<JsonArray>();
  uint32_t now = millis();
  size_t sent = count;
  for (size_t i = 0; i < sent; i++) {
    const Reading& r = buf[(head + i) % BUF_SIZE];
    JsonObject o = arr.add<JsonObject>();
    if (r.ts) o["ts"] = r.ts; else o["ageS"] = (now - r.endMillis) / 1000;
    putNum(o, "hr", r.hr);
    putNum(o, "rmssd", r.rmssd);
    putNum(o, "spo2", r.spo2);
    putNum(o, "skinTempC", r.skinTempC);
    putNum(o, "motionRms", r.motionRms);
    o["quality"] = isnan(r.quality) ? 0 : r.quality;
    if (r.error[0]) o["error"] = r.error;
  }
  String body;
  serializeJson(doc, body);
  JsonDocument reply;
  handleReply(post("/api/device/readings", body, reply), reply, sent);
}

static void checkin() {
  JsonDocument doc, reply;
  doc["fw"] = FW_VERSION;
  doc["rssi"] = WiFi.RSSI();
  if (pendingError[0]) doc["error"] = pendingError;
  String body;
  serializeJson(doc, body);
  int code = post("/api/device/checkin", body, reply);
  if (code == 200) monitoringPaused = reply["monitoringPaused"] | true;
}

void netTask(void*) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  Reading r;
  for (;;) {
    if (xQueueReceive(readingQueue, &r, pdMS_TO_TICKS(60000)) == pdTRUE) {
      if (pendingError[0] && !r.error[0]) strlcpy(r.error, pendingError, sizeof r.error);
      push(r);
    }
    if (WiFi.status() != WL_CONNECTED) { oledStatus("Wi-Fi..."); continue; }
    if (monitoringPaused) checkin();
    else if (count > 0) uploadReadings();
    oledStatus(monitoringPaused ? "PAUZA" : "API ok");
  }
}
```

The sensor task fills `Reading.ts` with `time(nullptr)` if the clock is synced
(`time(nullptr) > 1700000000`), and otherwise leaves `ts = 0` and stores
`endMillis = millis()`.

## 6. Error codes and LED

| Code | Raised when |
|---|---|
| `E_PPG_INIT` / `E_PPG_READ` | MAX30102 not found at 0x57 / I²C read failed |
| `E_IMU` | MPU6050 not found at 0x68 or read failed |
| `E_TEMP` | DS18B20 returned −127 °C / 85 °C (disconnected / not converted) |
| `E_NET` | no connection, DNS or TLS failure |
| `E_HTTP_400`, `E_HTTP_5XX`, `E_AUTH` | server replies, see §2 |

Each error is written into the `error` field of the next reading that is uploaded
successfully, so it appears in the dashboard's "Latest readings" table.

LED on GPIO3: only `E_AUTH` (`401`) and `E_HTTP_400` (`400`) trigger the 5 s fast blink;
the other errors do not blink. 2 × (100 ms on, 100 ms off) follows every `200` from
`/api/device/readings`; a successful check-in does not blink.

## 7. Device keys

1. Generate a random key (≥ 16 characters, longer is better), e.g. in PowerShell:
   `$b = New-Object byte[] 24; [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b); ($b | ForEach-Object { $_.ToString('x2') }) -join ''`
2. Put it in `secrets.h` as `DEVICE_KEY`.
3. Give the API the same key through configuration: locally in
   `appsettings.Development.json` → `Devices`; on Vercel as environment variables
   `Devices__0__PatientLabel` and `Devices__0__ApiKey`. On startup the API stores only
   its SHA-256 hash.
4. To rotate: change the env var, redeploy, reflash.

## 8. Bring-up order

1. **Local, no TLS.** Run the API on your PC so the LAN can reach it:
   `dotnet run --launch-profile lan` (listens on `0.0.0.0:5014`; allow the port in Windows
   Firewall). Set `API_BASE` to `http://<your-PC-IP>:5014` and use `WiFiClient`
   instead of `WiFiClientSecure`. Watch readings arrive on `http://localhost:5014`.
2. **Production.** Switch to `https://<your-app>.vercel.app`, `WiFiClientSecure` with
   `ROOT_CA`, and the production key.
3. **Failure tests** (section 11 of the document): unplug the router for 5 minutes and
   check that the buffered readings arrive with their original times; slide the
   finger off the sensor and look for the "signal lost" warning; power off the device and look for
   "device unreachable" after 3 minutes; pause on the dashboard and check that the
   device stops measuring within 60 s.

Traffic: about 0.5 KB per request, under 1 MB per day.
