// Bosnian (default, matches the project document) and English.
(function () {
  const dict = {
    bs: {
      subtitle: "Nosivi monitor biomarkera",
      patient: "Pacijent",
      online: "Na mreži",
      offline: "Uređaj nije dostupan",
      neverSeen: "Uređaj se još nije javio",
      lastSeen: "zadnji kontakt {ago}",
      firmware: "firmware {v}",
      rssi: "Wi-Fi {v} dBm",
      "sos.send": "Pošalji SOS",
      "sos.sent": "SOS je poslan. LED dioda počinje bljeskati za nekoliko sekundi.",
      "sos.sentOffline": "SOS je poslan, ali uređaj trenutno nije dostupan. LED dioda će bljeskati samo ako se uređaj javi u narednih 5 min.",
      "conn.live": "Uživo",
      "conn.polling": "Osvježava se svakih {s} s",
      "conn.down": "Server nedostupan",
      disclaimer: "Edukativna demonstracija, nije medicinski uređaj i ne služi za dijagnozu. Pragovi upozorenja nisu klinički validirani, a SpO₂ je nekalibrisan. Prikazuju se samo pseudonimne oznake volontera.",
      currentState: "Trenutno stanje",
      confidence: "Pouzdanost",
      measuredAt: "Mjerenje u {time}, {ago}",
      noReadings: "Još nema mjerenja",
      noReadingsHint: "Uređaj šalje jedno mjerenje svakih 60 sekundi.",
      pending: "Bez bazne linije",
      baselineBuilding: "Bazna linija se gradi ({n}/{req} mjerenja u mirovanju). Mjerenja se čuvaju, a klasifikacija počinje kad bazna linija bude spremna.",
      startRestHint: "Pokrenite scenarij „Mirovanje” i neka nosilac mirno sjedi 15 minuta.",
      pausedState: "Praćenje je pauzirano",
      pausedHint: "Uređaj ne mjeri, samo se redovno javlja serveru.",
      offlineHint: "Nema kontakta s uređajem od {time}.",
      "class.rest": "Mirovanje",
      "class.stress": "Stres",
      "class.heat_stress": "Toplotno opterećenje",
      "class.physical_exertion": "Fizički napor",
      "class.low_quality": "Nizak kvalitet",
      "class.unclassified": "Neklasificirano",
      "class.pending": "Bez bazne linije",
      "explain.rest": "Puls, RMSSD i temperatura kože su u uobičajenom rasponu ovog nosioca.",
      "explain.stress": "Puls je povišen, a varijabilnost srčanog ritma (RMSSD) snižena, uz malo pokreta i normalnu temperaturu kože. To odgovara obrascu stresa.",
      "explain.heat_stress": "Puls i temperatura kože su povišeni uz malo pokreta. Promjenu pulsa vjerovatnije objašnjava toplota nego stres.",
      "explain.physical_exertion": "Pojačan pokret objašnjava promjenu pulsa. Ovaj prozor je fizički napor i ne ulazi u procjenu stresa.",
      "explain.low_quality": "Kvalitet signala je ispod 0,8 pa se ovaj prozor ignoriše. Senzor je možda pomjeren.",
      "explain.unclassified": "Obrazac ne odgovara nijednom pravilu klasifikacije.",
      "chip.up": "povišen",
      "chip.down": "snižen",
      "chip.normal": "normalan",
      "chip.na": "nema podatka",
      "chip.motionLow": "malo pokreta",
      "chip.motionHigh": "pojačan pokret",
      "chip.motionMid": "umjeren pokret",
      "metric.hr": "Puls",
      "metric.rmssd": "RMSSD",
      "metric.spo2": "SpO₂",
      "metric.skinTemp": "Temperatura kože",
      "metric.motion": "Pokret (RMS)",
      "metric.quality": "Kvalitet signala",
      "metric.spo2Note": "nekalibrisano",
      vsBaseline: "{z} u odnosu na baznu liniju",
      baselineValue: "bazna {v}",
      noBaseline: "bazna linija još nije spremna",
      trends: "Trendovi",
      timeline: "Klasifikacija po minuti",
      "legend.value": "Mjerenje",
      "legend.band": "Bazna linija ±1σ",
      "legend.threshold": "Prag upozorenja",
      "legend.lowq": "Nizak kvalitet (ignorisano)",
      monitoring: "Praćenje",
      "monitoring.active": "Aktivno",
      "monitoring.paused": "Pauzirano",
      "monitoring.pause": "Pauziraj praćenje",
      "monitoring.resume": "Nastavi praćenje",
      monitoringHint: "Uređaj preuzima promjenu u odgovoru na svoje sljedeće slanje, najkasnije za 60 s.",
      alerts: "Upozorenja",
      noAlerts: "Nema upozorenja",
      acknowledge: "Potvrdi",
      acknowledgedAt: "potvrđeno {time}",
      "severity.critical": "Kritično",
      "severity.warning": "Opomena",
      "alert.low_hr": "Vrlo nizak puls",
      "alert.high_hr_at_rest": "Vrlo visok puls u mirovanju",
      "alert.low_spo2": "Mogući nizak nivo kiseonika",
      "alert.signal_lost": "Izgubljen signal pulsa",
      "alert.device_offline": "Uređaj nije dostupan",
      "alertDetail.low_hr": "{v} bpm u {n} uzastopna mjerenja",
      "alertDetail.high_hr_at_rest": "{v} bpm uz malo pokreta u {n} uzastopna mjerenja",
      "alertDetail.low_spo2": "SpO₂ {v} % u {n} uzastopna mjerenja. Provjerite oksimetrom za prst.",
      "alertDetail.signal_lost": "Senzor je možda skliznuo s prsta ili puls nije detektovan.",
      "alertDetail.device_offline": "Nema podataka duže od {n} min.",
      scenarios: "Scenariji za validaciju",
      "scenario.rest": "Mirovanje (bazna linija)",
      "scenario.paced_breathing": "Disanje u ritmu",
      "scenario.mental_arithmetic": "Mentalna aritmetika",
      "scenario.walking": "Hodanje",
      "scenario.warm_room": "Topla prostorija",
      "scenario.other": "Ostalo",
      start: "Započni",
      end: "Završi",
      running: "U toku",
      noActiveSession: "Nijedan scenarij nije u toku.",
      expected: "očekivano: {cls}",
      matched: "{p} tačno",
      readingsCount: "{n} mjerenja",
      noSessions: "Još nema scenarija.",
      baseline: "Bazna linija",
      "baseline.ready": "Spremna · {n} mjerenja u mirovanju",
      "baseline.building": "{n} od {req} mjerenja u mirovanju",
      reset: "Resetuj",
      resetConfirm: "Obrisati baznu liniju? Ponovo će se graditi iz sljedećih 15 mjerenja u mirovanju.",
      recent: "Zadnja mjerenja",
      export: "Izvoz CSV",
      "col.time": "Vrijeme",
      "col.hr": "Puls",
      "col.temp": "Temp.",
      "col.motion": "Pokret",
      "col.quality": "Kvalitet",
      "col.class": "Klasa",
      "col.error": "Greška",
      "col.metric": "Mjera",
      "col.mean": "Prosjek",
      noDevices: "Nema registrovanih uređaja. Dodajte uređaj u konfiguraciju servera (sekcija Devices) i ponovo pokrenite API.",
      apiDown: "API nije dostupan. Provjerite da li backend radi.",
      "ago.now": "upravo sada",
      "ago.s": "prije {n} s",
      "ago.m": "prije {n} min",
      "ago.h": "prije {n} h",
      "ago.d": "prije {n} d",
      "dur.m": "{n} min",
      "dur.h": "{h} h {m} min",
      actionFailed: "Akcija nije uspjela: {msg}",
    },
    en: {
      subtitle: "Wearable biomarker monitor",
      patient: "Patient",
      online: "Online",
      offline: "Device unreachable",
      neverSeen: "Device has not connected yet",
      lastSeen: "last contact {ago}",
      firmware: "firmware {v}",
      rssi: "Wi-Fi {v} dBm",
      "sos.send": "Send SOS",
      "sos.sent": "SOS sent. The LED starts blinking within a few seconds.",
      "sos.sentOffline": "SOS sent, but the device is unreachable right now. The LED will blink only if the device reconnects within 5 min.",
      "conn.live": "Live",
      "conn.polling": "Refreshing every {s} s",
      "conn.down": "Server unreachable",
      disclaimer: "Educational demo, not a medical device and not for diagnosis. Alert thresholds are not clinically validated and SpO₂ is uncalibrated. Only pseudonymous volunteer labels are shown.",
      currentState: "Current state",
      confidence: "Confidence",
      measuredAt: "Reading at {time}, {ago}",
      noReadings: "No readings yet",
      noReadingsHint: "The device sends one reading every 60 seconds.",
      pending: "No baseline yet",
      baselineBuilding: "Baseline is being built ({n}/{req} rest readings). Readings are stored; classification starts once the baseline is ready.",
      startRestHint: "Start the “Rest” scenario and have the wearer sit still for 15 minutes.",
      pausedState: "Monitoring is paused",
      pausedHint: "The device is not measuring, it only checks in with the server.",
      offlineHint: "No contact with the device since {time}.",
      "class.rest": "Rest",
      "class.stress": "Stress",
      "class.heat_stress": "Heat stress",
      "class.physical_exertion": "Physical exertion",
      "class.low_quality": "Low quality",
      "class.unclassified": "Unclassified",
      "class.pending": "No baseline yet",
      "explain.rest": "Pulse, RMSSD and skin temperature are within this wearer's usual range.",
      "explain.stress": "Pulse is up and heart-rate variability (RMSSD) is down, with little movement and normal skin temperature. That matches the stress pattern.",
      "explain.heat_stress": "Pulse and skin temperature are both up with little movement. Heat explains the pulse change better than stress.",
      "explain.physical_exertion": "Increased movement explains the pulse change. This window counts as physical exertion and is excluded from the stress estimate.",
      "explain.low_quality": "Signal quality is below 0.8, so this window is ignored. The sensor may have moved.",
      "explain.unclassified": "The pattern does not match any classification rule.",
      "chip.up": "raised",
      "chip.down": "lowered",
      "chip.normal": "normal",
      "chip.na": "no data",
      "chip.motionLow": "little movement",
      "chip.motionHigh": "strong movement",
      "chip.motionMid": "moderate movement",
      "metric.hr": "Pulse",
      "metric.rmssd": "RMSSD",
      "metric.spo2": "SpO₂",
      "metric.skinTemp": "Skin temperature",
      "metric.motion": "Movement (RMS)",
      "metric.quality": "Signal quality",
      "metric.spo2Note": "uncalibrated",
      vsBaseline: "{z} vs. baseline",
      baselineValue: "baseline {v}",
      noBaseline: "baseline not ready yet",
      trends: "Trends",
      timeline: "Classification per minute",
      "legend.value": "Reading",
      "legend.band": "Baseline ±1σ",
      "legend.threshold": "Alert threshold",
      "legend.lowq": "Low quality (ignored)",
      monitoring: "Monitoring",
      "monitoring.active": "Active",
      "monitoring.paused": "Paused",
      "monitoring.pause": "Pause monitoring",
      "monitoring.resume": "Resume monitoring",
      monitoringHint: "The device picks the change up from the reply to its next upload, within 60 s.",
      alerts: "Alerts",
      noAlerts: "No alerts",
      acknowledge: "Acknowledge",
      acknowledgedAt: "acknowledged {time}",
      "severity.critical": "Critical",
      "severity.warning": "Warning",
      "alert.low_hr": "Very low pulse",
      "alert.high_hr_at_rest": "Very high pulse at rest",
      "alert.low_spo2": "Possible low oxygen",
      "alert.signal_lost": "Pulse signal lost",
      "alert.device_offline": "Device unreachable",
      "alertDetail.low_hr": "{v} bpm in {n} consecutive readings",
      "alertDetail.high_hr_at_rest": "{v} bpm with little movement in {n} consecutive readings",
      "alertDetail.low_spo2": "SpO₂ {v} % in {n} consecutive readings. Check with a finger oximeter.",
      "alertDetail.signal_lost": "The sensor may have slipped off the finger, or no pulse was detected.",
      "alertDetail.device_offline": "No data for more than {n} min.",
      scenarios: "Validation scenarios",
      "scenario.rest": "Rest (baseline)",
      "scenario.paced_breathing": "Paced breathing",
      "scenario.mental_arithmetic": "Mental arithmetic",
      "scenario.walking": "Walking",
      "scenario.warm_room": "Warm room",
      "scenario.other": "Other",
      start: "Start",
      end: "End",
      running: "Running",
      noActiveSession: "No scenario is running.",
      expected: "expected: {cls}",
      matched: "{p} correct",
      readingsCount: "{n} readings",
      noSessions: "No scenarios yet.",
      baseline: "Baseline",
      "baseline.ready": "Ready · {n} rest readings",
      "baseline.building": "{n} of {req} rest readings",
      reset: "Reset",
      resetConfirm: "Delete the baseline? It will be rebuilt from the next 15 rest readings.",
      recent: "Latest readings",
      export: "Export CSV",
      "col.time": "Time",
      "col.hr": "Pulse",
      "col.temp": "Temp.",
      "col.motion": "Movement",
      "col.quality": "Quality",
      "col.class": "Class",
      "col.error": "Error",
      "col.metric": "Metric",
      "col.mean": "Mean",
      noDevices: "No devices registered. Add one to the server configuration (Devices section) and restart the API.",
      apiDown: "The API is unreachable. Check that the backend is running.",
      "ago.now": "just now",
      "ago.s": "{n} s ago",
      "ago.m": "{n} min ago",
      "ago.h": "{n} h ago",
      "ago.d": "{n} d ago",
      "dur.m": "{n} min",
      "dur.h": "{h} h {m} min",
      actionFailed: "Action failed: {msg}",
    },
  };

  let lang = "bs";
  try { lang = localStorage.getItem("mp.lang") || "bs"; } catch { /* storage blocked */ }
  if (!dict[lang]) lang = "bs";

  function t(key, params) {
    let s = dict[lang][key] ?? dict.bs[key] ?? key;
    if (params) for (const [k, v] of Object.entries(params)) s = s.replaceAll(`{${k}}`, v);
    return s;
  }

  function setLang(next) {
    lang = dict[next] ? next : "bs";
    try { localStorage.setItem("mp.lang", lang); } catch { /* ignore */ }
    document.documentElement.lang = lang;
    applyStatic();
  }

  function applyStatic() {
    document.querySelectorAll("[data-i18n]").forEach((el) => { el.textContent = t(el.dataset.i18n); });
  }

  const locale = () => (lang === "bs" ? "bs-BA" : "en-GB");

  function num(v, digits = 0) {
    if (v === null || v === undefined || Number.isNaN(v)) return "–";
    return new Intl.NumberFormat(locale(), { minimumFractionDigits: digits, maximumFractionDigits: digits }).format(v);
  }

  function time(d, withSeconds = false) {
    return new Intl.DateTimeFormat(locale(), {
      hour: "2-digit", minute: "2-digit", ...(withSeconds ? { second: "2-digit" } : {}), hour12: false,
    }).format(d);
  }

  // "25.10. 15:51" (bs) / "25 Oct 15:51" (en)
  function dateTime(d) {
    const day = d.getDate();
    const date = lang === "bs"
      ? `${day}.${d.getMonth() + 1}.`
      : `${day} ${new Intl.DateTimeFormat("en-GB", { month: "short" }).format(d)}`;
    return `${date} ${time(d)}`;
  }

  function ago(d, now = new Date()) {
    const s = Math.max(0, Math.round((now - d) / 1000));
    if (s < 5) return t("ago.now");
    if (s < 60) return t("ago.s", { n: s });
    if (s < 3600) return t("ago.m", { n: Math.floor(s / 60) });
    if (s < 86400) return t("ago.h", { n: Math.floor(s / 3600) });
    return t("ago.d", { n: Math.floor(s / 86400) });
  }

  function duration(ms) {
    const m = Math.max(0, Math.floor(ms / 60000));
    return m < 60 ? t("dur.m", { n: m }) : t("dur.h", { h: Math.floor(m / 60), m: m % 60 });
  }

  function signedZ(z) {
    if (z === null || z === undefined) return "–";
    const v = num(Math.abs(z), 1);
    return (z > 0.04 ? "+" : z < -0.04 ? "−" : "±") + v + "σ";
  }

  window.I18N = { t, setLang, applyStatic, num, time, dateTime, ago, duration, signedZ, get lang() { return lang; } };
})();
