# MonkeysPaw: wearable biomarker monitor (doctor side)

ASP.NET Core Web API + HTML/CSS/JS dashboard for the "Nosivi monitor biomarkera" project.
The ESP32 uploads one 60 s reading per minute; the API stores it, compares it with the
wearer's baseline, classifies it, checks alert rules, and the dashboard shows the result.

![System architecture: ESP32 device, ASP.NET Core API, dashboard, PostgreSQL, Python](monkeyspaw/assets/system_architecture.png)

```
IOT/
├─ monkeyspaw/                ASP.NET Core 10 Web API (EF Core 10 + Npgsql PostgreSQL)
│  ├─ Controllers/            device API, dashboard API
│  ├─ Services/               Classifier (sec. 9), AlertRules (sec. 10.1), MonitorService
│  ├─ Data/                   DbContext + migrations (tables from sec. 8)
│  └─ Dockerfile              container image (Vercel / any Docker host)
├─ dashboard/                 static doctor dashboard (no build step)
│  ├─ index.html, css/, js/
│  └─ Dockerfile              nginx image for Vercel
├─ ESP32-Firmware/            Arduino sketch for the ESP32-C3 SuperMini (secrets.h = Wi-Fi, API, key)
├─ docs/ESP32_CONNECTIVITY.md how the firmware talks to the API
├─ data_analysis/             Python notebook that analyses the CSV export (sample data is simulated)
├─ vercel.json                one Vercel project, two services (api + dashboard)
└─ docker-compose.yml         local PostgreSQL
```

## The device

The architecture, wiring and state diagrams are labelled in Bosnian, as in the project report.

### Wiring

The pulse sensor, motion sensor and OLED share one I2C bus (SDA = GPIO6, SCL = GPIO7).
The DS18B20 is on GPIO4 with a 4.7 kΩ pull-up, and the status LED is on GPIO3.

![Wiring diagram of the ESP32-C3 SuperMini with MAX30102, MPU6050, OLED, DS18B20 and status LED](monkeyspaw/assets/wiring_diagram.png)

### Placement on the hand

<img src="monkeyspaw/assets/monitor_placement.png" alt="Sensors on the hand, electronics in a box on the wrist" width="600">

### Finite state machine

<img src="monkeyspaw/assets/fsm_diagram.png" alt="Finite state machine of the device with six states" width="700">

| State | Meaning |
|---|---|
| 1 inicijalizacija | start-up: LED test, sensors, OLED |
| 2 povezivanje | connecting to Wi-Fi, retried every 20 s; readings are buffered |
| 3 slanje | uploading buffered readings, or a short check-in if there are none |
| 4 mjerenje | connected, collecting the next 60 s window |
| 5 pauza | paused from the dashboard; pulse sensor off, check-ins continue every 5 s |
| 6 greška | upload refused or no reply; retried within 60 s |

The states follow the connection to the server. Sensors are read by a separate FreeRTOS
task, so unless monitoring is paused, measuring continues in states 2, 3 and 6 too.

## Run locally

Requires .NET 10 SDK and Docker Desktop.

```bash
docker compose up -d
```

```bash
dotnet run --project monkeyspaw --launch-profile http
```

Open http://localhost:5014. The API serves the dashboard in development and
applies migrations on startup. It registers device **Volonter A** with key
`dev-device-key-volonter-a` (see `appsettings.Development.json`).

### Real data from the ESP32

1. Connect the PC to the same Wi-Fi as the ESP32 (the phone hotspot, 2.4 GHz).
2. Run the API so the network can reach it, and allow port 5014 in Windows Firewall:

   ```bash
   dotnet run --project monkeyspaw --launch-profile lan
   ```

3. In `ESP32-Firmware/secrets.h` set `API_BASE` to `http://<PC Wi-Fi IPv4 from ipconfig>:5014`
   (`WIFI_SSID`, `WIFI_PASS` and `DEVICE_KEY` are already there; copy `secrets.example.h`
   on a fresh checkout).
4. Upload `ESP32-Firmware/ESP32-Firmware.ino` from the Arduino IDE and open the Serial
   Monitor (115200). Every 60 s it prints the window (`[WINDOW] HR … quality …`) and the
   reply (`[API] sent 1: accepted 1 …`); the dashboard shows the reading on its next refresh.
5. Start a *Mirovanje (rest)* scenario on the dashboard and sit still for 15 minutes to
   build the baseline; classification starts after that.

## Data analysis (Python notebook)

[data_analysis/analiza.ipynb](data_analysis/analiza.ipynb) (in Bosnian) analyses the CSV export:
statistics per scenario, differences from rest, classification accuracy and alert episodes.
The included `simulirani_podaci.csv` is simulated, not measured on a person.

The notebook has its own virtual environment. Run these in PowerShell from the repository root.

1. Create the environment (once):

   ```powershell
   python -m venv data_analysis\.venv
   ```

2. Install the packages into it (once):

   ```powershell
   data_analysis\.venv\Scripts\python.exe -m pip install pandas matplotlib scipy jinja2 notebook
   ```

3. Open the notebook:

   ```powershell
   data_analysis\.venv\Scripts\python.exe -m notebook data_analysis\analiza.ipynb
   ```

There is no need to activate the environment. In VS Code, skip step 3: open the notebook and
choose **Select Kernel → Python Environments → `data_analysis\.venv`**. To remove the
environment, delete the `data_analysis\.venv` folder; Git ignores it.

For real measurements, put the exported CSV in `data_analysis/`, change `CSV` in the second
code cell and run all cells.

## What the dashboard shows

- **Pošalji SOS / Send SOS:** button in the top bar; the device's LED blinks SOS in Morse
  code 3 times (~20 s), starting within about 5 s.
- **Critical banner:** red, at the top, stays until someone presses *Potvrdi / Acknowledge*.
- **Current state:** the class of the latest reading (Mirovanje, Stres, Toplotno
  opterećenje, Fizički napor, Nizak kvalitet, Neklasificirano), a sentence saying *why*,
  the z-score of each signal vs. the baseline, and the confidence.
- **Tiles:** pulse, RMSSD, SpO₂ (marked uncalibrated), skin temperature, motion, signal quality.
- **Trends (1 h / 6 h / 24 h):** a per-minute classification strip plus one chart per
  signal. Each chart has the baseline ±1σ band, the alert thresholds, and low-quality
  windows as hollow dots.
- **Monitoring:** pause/resume; the device picks it up within about 5 s.
- **Alerts:** open and recent alerts, acknowledge.
- **Validation scenarios:** start/end a labelled scenario (section 11). Every past
  scenario shows its class distribution and the % classified as expected.
- **Baseline:** progress to 15 rest readings, mean/SD per signal, reset.
- **Latest readings** table and **CSV export** for the Python notebook.
- Bosnian/English, light/dark, works on a phone.

Data refreshes by polling `GET /api/devices/{id}/live` every 15 s. Where SignalR is
enabled (locally, or on an always-on host) updates are pushed instantly and polling
drops to once a minute.

## How classification works (implementation notes)

- **Baseline:** learned from readings that fall inside a scenario labelled *Mirovanje
  (rest)*, quality ≥ 0.8 (Welford running mean/SD). Classification starts after 15 such
  readings; until then readings are stored unclassified. A reading is classified
  *before* it updates the baseline, so it is never judged against itself.
- **z-score:** `(value − mean) / max(SD, floor)`. The floors (2 bpm, 5 ms, 0.2 °C, 0.02 g) keep
  a very still baseline from turning small changes into huge z-scores.
- **Rules:** section 9, top to bottom, first match wins. "Little movement" = z(motion) ≤ 1.
- **Confidence:** signal quality × how clearly the rule held (0.5 at the threshold,
  about 0.98 when every condition is met by 1σ or more).
- **Alerts:** section 10.1. One alert per episode: a rule fires when its streak of
  consecutive readings reaches N, and not again until the streak breaks (or after 30
  straight readings, as a reminder). "Device unreachable" has no timer on a serverless
  host. The dashboard's own requests check it, at most every 15 s, so it appears
  whenever someone is looking.
- All thresholds live in `appsettings.json` (`Classification`, `Alerts`) and can be tuned
  during validation without code changes.

**Validation finding:** with rule 5 exactly as written ("RMSSD within ±1"),
*paced breathing* (high RMSSD) ends up *Neklasificirano*, not *Mirovanje* as the
document expects. The scenario panel shows this immediately. If you want paced breathing
to count as rest, rule 5 should only require RMSSD not to be low (z ≥ −1).

## API

Device (header `X-Device-Key`), contract in [docs/ESP32_CONNECTIVITY.md](docs/ESP32_CONNECTIVITY.md):

| Method | Path | |
|---|---|---|
| POST | `/api/device/readings` | 1–30 readings; reply carries `monitoringPaused` and `sosId` |
| POST | `/api/device/checkin` | heartbeat every 5 s, same reply |

Dashboard (no login, per section 8 of the document):

| Method | Path | |
|---|---|---|
| GET | `/api/devices` | devices + online status |
| GET | `/api/devices/{id}/live?hours=6` / `?afterId=…` | readings, open alerts, baseline, active scenario |
| PUT | `/api/devices/{id}/monitoring` | `{ "paused": true }` |
| POST | `/api/devices/{id}/sos` | blink SOS on the device's LED |
| GET/DELETE | `/api/devices/{id}/baseline` | read / reset |
| GET/POST | `/api/devices/{id}/sessions` | list / start `{ "scenarioLabel": "rest" }` |
| POST | `/api/sessions/{id}/end` | end scenario |
| GET | `/api/alerts?deviceId=1&status=open` | alerts |
| POST | `/api/alerts/{id}/acknowledge` | acknowledge |
| GET | `/api/devices/{id}/export.csv` | readings + class + scenario label, for Python |
| GET | `/api/config`, `/api/health` | thresholds; DB check |

Sample requests: [monkeyspaw/monkeyspaw.http](monkeyspaw/monkeyspaw.http).

## Configuration (environment variables in production)

| Variable | Example | |
|---|---|---|
| `DATABASE_URL` | `postgresql://postgres.abcd:…@aws-0-us-east-1.pooler.supabase.com:5432/postgres` | or `ConnectionStrings__MonitorDb` in Npgsql form; SSL is on unless the URL says `sslmode=disable` |
| `Devices__0__PatientLabel` | `Volonter A` | pseudonymous label only |
| `Devices__0__ApiKey` | 48 random hex chars | same value as `DEVICE_KEY` in the firmware; stored hashed |
| `Realtime__SignalR` | `false` | set `false` on Vercel (see below) |
| `Cors__AllowedOrigins__0` | `https://x.vercel.app` | only if the dashboard is on another domain |

A second device is `Devices__1__PatientLabel` / `Devices__1__ApiKey`, and so on.

## Deploy to Vercel

`vercel.json` makes **one Vercel project with two services** on one domain:
`/api/*` and `/hubs/*` go to the ASP.NET Core container, and everything else goes to
the nginx dashboard container. The dashboard calls the API on the same origin, so
no CORS setup is needed. Vercel has no native .NET runtime; it runs .NET through its
**Container runtime** and **Services**. Both were in Beta in October 2026, on all plans
including the free Hobby plan.

1. **Database (PostgreSQL).** Vercel does not host databases. Create a free *Supabase*
   project (no credit card): https://supabase.com → New project.
   - **Region:** *East US (North Virginia)*, next to Vercel's default `iad1`, or
     *Central EU (Frankfurt)*, next to `fra1` (see step 7).
   - **Database password:** use letters and digits only, or URL-encode any symbol in
     the URL below (`@` → `%40`, `#` → `%23`, ...). Save it; Supabase shows it once.
   - When the project is ready: **Connect** (top of the dashboard) → **Session pooler**
     → copy the URI and put your password in place of `[YOUR-PASSWORD]`:
     `postgresql://postgres.<project-ref>:<password>@aws-0-<region>.pooler.supabase.com:5432/postgres`.
     Use the *Session pooler*, not *Direct connection*: the direct address is IPv6-only
     on the free plan, and Vercel's containers may not reach it.
   - Free-plan limits that matter here: 500 MB of data (one device, one reading a
     minute, is roughly 150 MB a year) and the project is paused after a week
     without database activity. The ESP32 keeps it active; if it is ever paused,
     press *Restore* in the Supabase dashboard.
   (Aiven's free MySQL, used here before, was retired in November 2026, and TiDB
   Cloud refused new sign-ups, so the project moved to PostgreSQL in December 2026.)
2. **Git.** Put this `IOT` folder in a GitHub repository (the `.gitignore` excludes build output).
3. **Vercel project.** vercel.com → Add New → Project → import the repository. Keep the
   root directory at the repository root (where `vercel.json` is).
4. **Environment variables** (Project → Settings → Environment Variables, Production):
   `DATABASE_URL`, `Devices__0__PatientLabel`, `Devices__0__ApiKey`, `Realtime__SignalR=false`.
   Generate the key in PowerShell:
   `$b = New-Object byte[] 24; [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b); ($b | ForEach-Object { $_.ToString('x2') }) -join ''`
5. **Deploy.** The first request creates the tables in Supabase automatically (EF migrations).
6. **Check:**
   - `https://<project>.vercel.app/api/health` → `{"status":"ok"}`
   - `https://<project>.vercel.app` → the dashboard
   - set `API_BASE` to `https://<project>.vercel.app` and `DEVICE_KEY` to your key in
     `ESP32-Firmware/secrets.h`, upload, and watch the readings arrive
7. **Region (optional).** Functions run in Washington D.C. (`iad1`) by default. Pick the
   Supabase region closest to it, or set both to Europe (Settings → Functions → Region → `fra1`).
8. **Deployment Protection.** Make sure the *production* URL is not protected by Vercel
   Authentication (Settings → Deployment Protection), or the ESP32 will get Vercel's
   login page instead of the API.

CLI alternative, run from this folder (`vercel dev -L` additionally needs Docker running):

```bash
npm i -g vercel
```

```bash
vercel login
```

```bash
vercel env add DATABASE_URL production
```

```bash
vercel deploy --prod
```

Why `Realtime__SignalR=false` on Vercel: functions are cut after 5 minutes (Hobby),
scale to several instances without a SignalR backplane, and an open WebSocket is
billed as provisioned memory for as long as the tab is open. Polling one small
endpoint every 15 s costs nothing noticeable. On an always-on host (Azure App
Service, Render, Railway) leave it `true` for instant push.

Free Hobby budget for one device and one dashboard tab open all day: up to 17,280 device calls
(one every 5 s) + 5,760 polls/day ≈ 690k invocations/month (limit 1M). Keep an eye on the
4 h active CPU / 360 GB-h memory limits if the device runs around the clock; a larger
`CHECK_IN_INTERVAL_MS` in `ESP32-Firmware/settings.h` lowers all three, but SOS arrives later.

**If the Beta services give you trouble:** the same `monkeyspaw/Dockerfile` runs as-is
on Render, Railway or Azure Container Apps. Keep the dashboard on Vercel as a plain
static project (root directory `dashboard`), set `apiBaseUrl` in `dashboard/js/config.js` to the
API URL, and add the dashboard URL to `Cors__AllowedOrigins__0`.

## Not a medical device

Educational demo only. Thresholds are the document's demo values, SpO₂ is uncalibrated,
and the dashboard has no login (anyone with the URL sees the data), so use pseudonymous
labels only.
