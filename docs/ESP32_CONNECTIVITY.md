# ESP32 ↔ API contract

How the ESP32-C3 SuperMini gets one 60-second reading to the ASP.NET Core API,
and how it learns that the doctor paused monitoring or sent an SOS. The backend side is in
`monkeyspaw/Controllers/DeviceApiController.cs`, the device side in
`ESP32-Firmware/ESP32-Firmware.ino` (settings in `ESP32-Firmware/secrets.h`). How to run both is in the [README](../README.md).

## 1. The path a reading takes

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
    UI->>A: POST /api/devices/1/sos
    loop every 5 s
        D->>A: POST /api/device/checkin
        A-->>D: 200 {monitoringPaused, sosId}
    end
    Note over D,A: the device sees the pause or SOS in the reply to its next POST
```

**Why plain HTTPS POST, not MQTT or WebSockets:** the document asks for one
reading per minute and pause/resume "in the reply to the next POST". Short
requests are simple to make reliable, passes through any network
(campus Wi-Fi, phone hotspot), and fits a serverless host. MQTT would need an
always-on broker and subscriber, which Vercel does not run.

## 2. The contract

### `POST /api/device/readings`

Headers:

| Header | Value |
|---|---|
| `Content-Type` | `application/json` |
| `X-Device-Key` | the device's secret key (see §5) |

Body: normally one reading; after a Wi-Fi outage, up to 30 buffered readings, oldest first.

```json
{
  "fw": "1.0.0",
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
| `quality` | 0–1, **required** | share of beats with realistic intervals, reduced when the finger was on the sensor for less than 80 % of the window. `0` when no pulse was found |
| `error` | string ≤ 64 or `null` | sensor error in this window, otherwise the last network error (§3) |

Response `200 OK`:

```json
{ "accepted": 1, "duplicates": 0, "rejected": 0, "monitoringPaused": false, "intervalS": 60, "serverTime": 1761400862, "sosId": 0 }
```

`sosId` is the time (Unix seconds) of the last press of *Pošalji SOS*, or `0` if there was none in
the last 5 minutes. The server repeats it in every reply, so a lost reply does not lose the SOS;
the device blinks SOS once per new `sosId`.

### `POST /api/device/checkin`

Sent right after Wi-Fi connects and then 5 s after the previous request
(`CHECK_IN_INTERVAL_MS`), also while monitoring is paused; after a `401`, only once per
interval. Same header, optional body
`{ "fw": "1.0.0", "rssi": -61, "error": null }`, same response shape. It keeps the device
"online" on the dashboard, and `monitoringPaused: false` tells it to resume. If readings
are still buffered when the pause starts, they are uploaded first.

### What the firmware does with each outcome

| Result | Meaning | Firmware action |
|---|---|---|
| `200` | stored | remove the sent readings from the buffer, LED 2× quick blink, apply `monitoringPaused` and `sosId`, adopt `intervalS` (limited to 10–600 s) |
| `400` | batch malformed (invalid JSON, 0 or > 30 readings) | drop the batch (retrying will not help), fast-blink 5 s, set error `E_HTTP_400` |
| `401` | wrong/missing key | keep buffering, fast-blink 5 s, set error `E_AUTH`, show "KEY?" on the OLED |
| any other status, timeout, DNS/TLS failure | server or network problem | keep the readings in the buffer, retry with the next reading, at most one interval later. No blink |
| no Wi-Fi | nothing is sent | keep buffering (30 readings, then the oldest is overwritten), restart the connection every 20 s |

Re-sending is safe. The server keeps one reading per device per second, so a
batch that was stored but whose reply got lost comes back as `duplicates`, not
double rows. A reading with an impossible value (for example `hr: 999` from a glitch)
is counted in `rejected`, and the rest of the batch is still stored. Readings older than
24 h, or more than 5 min in the future, are rejected too (`Monitoring` in `appsettings.json`).

## 3. Error codes and LED

| Code | Raised when |
|---|---|
| `E_PPG_INIT` / `E_PPG_READ` | MAX30102 not found at 0x57 / I²C read failed |
| `E_IMU` | MPU6050 not found at 0x68 or read failed |
| `E_TEMP` | DS18B20 not found, or returned −127 °C / 85 °C (disconnected / not converted) |
| `E_NET` | Wi-Fi is up but the request failed: no connection to the server, timeout, DNS or TLS failure |
| `E_HTTP_400`, `E_AUTH` | the server replied `400` / `401`, see §2 |
| `E_HTTP_5XX` | any other reply that is not `200` |

A sensor error goes into the `error` field of its own reading; if there are several, the
first in this table is sent. The last network error goes into every buffered reading that
has no error of its own. Both show up in the dashboard's "Latest readings" table. If a
check-in succeeds first, the network error is only written to the API log.

LED on GPIO3: only `E_AUTH` (`401`) and `E_HTTP_400` (`400`) trigger the 5 s fast blink;
the other errors do not blink. 2 × (100 ms on, 100 ms off) follows every `200` from
`/api/device/readings`; a successful check-in does not blink. A single short flash is a heartbeat.
A new `sosId` plays SOS in Morse code 3 times (~20 s); the other patterns do not interrupt it.

## 4. Wi-Fi, time, TLS

**Wi-Fi.** Station mode, 2.4 GHz only, credentials in `secrets.h` (never committed). Many
SuperMini boards have a weak antenna layout and fail to associate at full power, so the
firmware lowers it to 8.5 dBm (`LOW_TX_POWER`). Campus networks such as eduroam use
WPA2-Enterprise, which the firmware does not support; use a phone hotspot.

**Time.** After Wi-Fi connects, the clock is set over NTP (`pool.ntp.org`,
`time.google.com`). Until then `ts` cannot be sent, so the firmware keeps `millis()` from
the end of the window and sends `ageS` instead. `serverTime` in every reply sets the clock
if NTP does not answer.

**TLS.** The firmware picks plain HTTP or TLS from the `API_BASE` prefix (`http://` or
`https://`).

> **Not done yet:** the firmware calls `setInsecure()`, so the connection is encrypted but the
> server certificate is not checked. Someone on the same network could pose as the server
> and read the device key. Fix this before the final build.

To fix it, replace `tlsClient.setInsecure()` in `postJson()` (`network_task.cpp`) with `tlsClient.setCACert(ROOT_CA)`.
`*.vercel.app` certificates chain to **GTS Root R1** (Google Trust Services), cross-signed by
**GlobalSign Root CA** (checked in December 2026); put both root PEMs in one string. For a
custom domain, check the chain with
`openssl s_client -connect your-domain:443 -showcerts`. The clock does not have to be set
first: ESP32 core 3.3.12 is built without certificate date checks
(`CONFIG_MBEDTLS_HAVE_TIME_DATE` is off).

**Cold starts.** The first request after a deploy or a long outage can take a few seconds,
so the HTTP timeout is 15 s.

## 5. Device keys

1. Generate a random key (≥ 16 characters, longer is better), e.g. in PowerShell:
   `$b = New-Object byte[] 24; [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b); ($b | ForEach-Object { $_.ToString('x2') }) -join ''`
2. Put it in `secrets.h` as `DEVICE_KEY`.
3. Give the API the same key through configuration: locally in
   `appsettings.Development.json` → `Devices`; on Vercel as environment variables
   `Devices__0__PatientLabel` and `Devices__0__ApiKey`. On startup the API stores only
   its SHA-256 hash.
4. To rotate: change the env var, redeploy, reflash.
