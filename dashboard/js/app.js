// Doctor dashboard. Data flows one way (device → API → here); the only things
// the doctor changes are pause/resume, the SOS signal, scenario labels, alert
// acknowledgements and the baseline reset.
(function () {
  const { t, num, time, dateTime, ago, duration, signedZ } = I18N;
  const $ = (id) => document.getElementById(id);
  const cfg = window.MONKEYSPAW_CONFIG || {};
  const POLL_MS = (cfg.pollSeconds || 15) * 1000;
  const HUB_POLL_MS = 60000; // SignalR delivers pushes; polling is only a safety net then.

  const CLASS_ORDER = ["rest", "stress", "heat_stress", "physical_exertion", "low_quality", "unclassified", "pending"];

  const state = {
    config: null,
    devices: [],
    deviceId: null,
    hours: 6,
    readings: [],
    lastId: 0,
    device: null,
    openAlerts: [],
    alertHistory: [],
    baseline: null,
    activeSession: null,
    sessions: [],
    hub: null,
    hubConnected: false,
    apiOk: true,
    pollTimer: null,
    charts: [],
    busy: false,
  };

  try {
    state.hours = Number(localStorage.getItem("mp.hours")) || 6;
    state.deviceId = Number(localStorage.getItem("mp.device")) || null;
  } catch { /* storage blocked */ }

  // ------------------------------------------------------------------ helpers

  const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  const latest = () => state.readings[state.readings.length - 1] || null;
  const classOf = (r) => r?.classification?.class || "pending";
  const intervalS = () => state.config?.monitoring?.readingIntervalSeconds || 60;
  const minQuality = () => state.config?.classification?.minQuality ?? 0.8;
  const baselineMetric = (m) => state.baseline?.metrics?.find((x) => x.metric === m);

  function setHtml(el, html) { if (el.innerHTML !== html) el.innerHTML = html; }

  function toast(msg) {
    const tip = $("tooltip");
    tip.textContent = msg;
    tip.hidden = false;
    tip.classList.add("toast");
    clearTimeout(toast.timer);
    toast.timer = setTimeout(() => { tip.hidden = true; tip.classList.remove("toast"); }, 4000);
  }

  async function act(fn) {
    if (state.busy) return;
    state.busy = true;
    try { await fn(); } catch (e) { toast(t("actionFailed", { msg: e.message })); }
    finally { setTimeout(() => { state.busy = false; }, 500); } // swallow accidental double-clicks
  }

  // ------------------------------------------------------------------ theme & language

  function effectiveTheme() {
    const forced = document.documentElement.dataset.theme;
    if (forced) return forced;
    return matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light";
  }

  function initTheme() {
    try { const saved = localStorage.getItem("mp.theme"); if (saved) document.documentElement.dataset.theme = saved; } catch { /* ignore */ }
    $("themeToggle").addEventListener("click", () => {
      const next = effectiveTheme() === "dark" ? "light" : "dark";
      document.documentElement.dataset.theme = next;
      try { localStorage.setItem("mp.theme", next); } catch { /* ignore */ }
      rebuildCharts();
    });
    matchMedia("(prefers-color-scheme: dark)").addEventListener("change", rebuildCharts);
  }

  function initLanguage() {
    I18N.setLang(I18N.lang);
    $("langToggle").textContent = I18N.lang === "bs" ? "EN" : "BS";
    $("langToggle").addEventListener("click", () => {
      I18N.setLang(I18N.lang === "bs" ? "en" : "bs");
      $("langToggle").textContent = I18N.lang === "bs" ? "EN" : "BS";
      buildStaticLists();
      rebuildCharts();
      renderAll();
    });
  }

  // ------------------------------------------------------------------ data loading

  async function boot() {
    initTheme();
    initLanguage();
    bindEvents();
    try {
      state.config = await API.config();
      state.devices = await API.devices();
      setApiOk(true);
    } catch {
      setApiOk(false);
      setTimeout(boot, 5000);
      return;
    }
    buildStaticLists();
    buildCharts();

    if (!state.devices.length) {
      showEmpty(t("noDevices"));
      return;
    }
    if (!state.devices.some((d) => d.id === state.deviceId)) state.deviceId = state.devices[0].id;
    renderDevicePicker();
    await loadDevice();

    if (state.config.signalR) connectHub();
    schedulePoll();
    setInterval(renderClockBits, 5000);
  }

  async function loadDevice() {
    const id = state.deviceId;
    try {
      const live = await API.live(id, { hours: state.hours });
      if (id !== state.deviceId) return;
      state.readings = live.readings;
      state.lastId = live.readings.reduce((m, r) => Math.max(m, r.id), 0);
      applyLive(live);
      await Promise.all([loadAlertHistory(), loadSessions()]);
      setApiOk(true);
    } catch {
      setApiOk(false);
    }
    $("exportLink").href = API.exportUrl(id);
    renderAll();
  }

  async function poll() {
    const id = state.deviceId;
    if (!id) return;
    try {
      const live = await API.live(id, { afterId: state.lastId || undefined, hours: state.hours });
      if (id !== state.deviceId) return;
      const hadOpen = state.openAlerts.map((a) => a.id).join();
      mergeReadings(live.readings);
      applyLive(live);
      const tasks = [];
      if (live.readings.length) tasks.push(loadSessions());
      if (hadOpen !== state.openAlerts.map((a) => a.id).join()) tasks.push(loadAlertHistory());
      await Promise.all(tasks);
      setApiOk(true);
    } catch {
      setApiOk(false);
    }
    renderAll();
  }

  function schedulePoll() {
    clearTimeout(state.pollTimer);
    state.pollTimer = setTimeout(async () => {
      await poll();
      schedulePoll();
    }, state.hubConnected ? HUB_POLL_MS : POLL_MS);
  }

  function applyLive(live) {
    state.device = live.device;
    state.openAlerts = live.openAlerts;
    state.baseline = live.baseline;
    state.activeSession = live.activeSession;
    const i = state.devices.findIndex((d) => d.id === live.device.id);
    if (i >= 0) state.devices[i] = live.device;
  }

  function mergeReadings(incoming) {
    if (!incoming.length) return;
    const byId = new Map(state.readings.map((r) => [r.id, r]));
    for (const r of incoming) byId.set(r.id, r);
    const cutoff = Date.now() - state.hours * 3600e3;
    state.readings = [...byId.values()]
      .filter((r) => Date.parse(r.timestamp) >= cutoff)
      .sort((a, b) => Date.parse(a.timestamp) - Date.parse(b.timestamp));
    state.lastId = Math.max(state.lastId, ...incoming.map((r) => r.id));
  }

  async function loadAlertHistory() { state.alertHistory = await API.alerts(state.deviceId); }
  async function loadSessions() { state.sessions = await API.sessions(state.deviceId); }

  async function connectHub() {
    state.hub = await API.connectHub({
      readingsAdded: (deviceId, readings) => {
        if (deviceId !== state.deviceId || !readings?.length) return;
        mergeReadings(readings);
        renderAll();
        poll(); // picks up baseline/session/alert changes made by the same upload
      },
      alertRaised: (deviceId) => { if (deviceId === state.deviceId) poll(); },
      alertAcknowledged: (deviceId) => { if (deviceId === state.deviceId) poll(); },
      deviceUpdated: (deviceId, device) => {
        const i = state.devices.findIndex((d) => d.id === deviceId);
        if (i >= 0) state.devices[i] = device;
        if (deviceId === state.deviceId) { state.device = device; renderHeader(); renderMonitoring(); renderState(); }
      },
      sessionsChanged: (deviceId) => { if (deviceId === state.deviceId) poll().then(loadSessions).then(renderSessions); },
      baselineChanged: (deviceId) => { if (deviceId === state.deviceId) poll(); },
    }, (connected) => {
      state.hubConnected = connected;
      renderConnection();
      schedulePoll();
    });
  }

  // ------------------------------------------------------------------ events

  function bindEvents() {
    $("deviceSelect").addEventListener("change", (e) => {
      state.deviceId = Number(e.target.value);
      try { localStorage.setItem("mp.device", state.deviceId); } catch { /* ignore */ }
      state.readings = []; state.lastId = 0;
      loadDevice();
    });

    $("rangePicker").addEventListener("click", (e) => {
      const btn = e.target.closest("button[data-hours]");
      if (!btn) return;
      state.hours = Number(btn.dataset.hours);
      try { localStorage.setItem("mp.hours", state.hours); } catch { /* ignore */ }
      loadDevice();
    });

    $("monitoringToggle").addEventListener("click", () => act(async () => {
      state.device = await API.setMonitoring(state.deviceId, !state.device.monitoringPaused);
      renderHeader(); renderMonitoring(); renderState();
    }));

    $("sosButton").addEventListener("click", () => act(async () => {
      state.device = await API.sendSos(state.deviceId);
      renderHeader();
      toast(t(state.device.online ? "sos.sent" : "sos.sentOffline"));
    }));

    $("sessionForm").addEventListener("submit", (e) => {
      e.preventDefault();
      act(async () => {
        state.activeSession = await API.startSession(state.deviceId, $("scenarioSelect").value);
        await loadSessions();
        renderSessions(); renderState();
      });
    });

    $("activeSession").addEventListener("click", (e) => {
      if (!e.target.closest("[data-end-session]")) return;
      act(async () => {
        await API.endSession(state.activeSession.id);
        state.activeSession = null;
        await loadSessions();
        renderSessions(); renderState();
      });
    });

    const ackHandler = (e) => {
      const btn = e.target.closest("[data-ack]");
      if (!btn) return;
      act(async () => {
        await API.acknowledge(Number(btn.dataset.ack));
        state.openAlerts = state.openAlerts.filter((a) => a.id !== Number(btn.dataset.ack));
        await loadAlertHistory();
        renderBanner(); renderAlerts();
      });
    };
    $("alertBanner").addEventListener("click", ackHandler);
    $("alertList").addEventListener("click", ackHandler);

    $("baselineReset").addEventListener("click", () => {
      if (!confirm(t("resetConfirm"))) return;
      act(async () => { await API.resetBaseline(state.deviceId); await poll(); });
    });

    const timeline = $("timeline");
    timeline.addEventListener("mousemove", onTimelineHover);
    timeline.addEventListener("mouseleave", () => { $("tooltip").hidden = true; });

    $("sessionList").addEventListener("mousemove", onDistributionHover);
    $("sessionList").addEventListener("mouseleave", () => { $("tooltip").hidden = true; });
    $("activeSession").addEventListener("mousemove", onDistributionHover);
    $("activeSession").addEventListener("mouseleave", () => { $("tooltip").hidden = true; });

    window.addEventListener("resize", () => renderTimeline());
  }

  // ------------------------------------------------------------------ static lists

  const METRICS = [
    { key: "hr", field: "hr", unit: "bpm", digits: 0, baselineMetric: "hr", minStdKey: "minStdHr", floor: 0, minSpan: 20,
      thresholds: (c) => [{ value: c.alerts.lowHrBpm, label: `${c.alerts.lowHrBpm} bpm` }, { value: c.alerts.highHrBpm, label: `${c.alerts.highHrBpm} bpm` }] },
    { key: "rmssd", field: "rmssd", unit: "ms", digits: 0, baselineMetric: "rmssd", minStdKey: "minStdRmssd", floor: 0, minSpan: 20 },
    { key: "spo2", field: "spo2", unit: "%", digits: 0, floor: 70, ceil: 100, minSpan: 6, note: "metric.spo2Note",
      thresholds: (c) => [{ value: c.alerts.lowSpo2Percent, label: `${c.alerts.lowSpo2Percent} %` }] },
    { key: "skinTemp", field: "skinTempC", unit: "°C", digits: 1, tickDigits: 1, baselineMetric: "skin_temp", minStdKey: "minStdSkinTemp", minSpan: 1.5 },
    { key: "motion", field: "motionRms", unit: "g", digits: 3, tickDigits: 2, baselineMetric: "motion", minStdKey: "minStdMotion", floor: 0, minSpan: 0.05 },
  ];

  function buildStaticLists() {
    if (!state.config) return;
    const sel = $("scenarioSelect");
    const current = sel.value;
    sel.innerHTML = state.config.scenarios.map((s) => `<option value="${s.code}">${esc(t("scenario." + s.code))}</option>`).join("");
    if (current) sel.value = current;

    $("classLegend").innerHTML = CLASS_ORDER.map((c) =>
      `<li><span class="key key-swatch" style="background:var(--class-${c})"></span>${esc(t("class." + c))}</li>`).join("");
  }

  function buildCharts() {
    const grid = $("chartsGrid");
    grid.innerHTML = METRICS.map((m) => `
      <figure class="chart-card">
        <figcaption>
          <span class="chart-title">${esc(t("metric." + m.key))}${m.note ? ` <span class="chart-note" data-i18n="${m.note}">${esc(t(m.note))}</span>` : ""}</span>
          <span class="chart-value" id="chartValue-${m.key}">–</span>
        </figcaption>
        <div class="chart-box"><canvas id="chart-${m.key}" role="img" aria-label="${esc(t("metric." + m.key))}"></canvas></div>
      </figure>`).join("");
    state.charts = METRICS.map((m) => new Charts.MetricChart($("chart-" + m.key), {
      ...m,
      minStd: state.config.classification[m.minStdKey] ?? 0,
      thresholds: m.thresholds ? m.thresholds(state.config) : [],
    }));
  }

  function rebuildCharts() {
    if (!state.config) return;
    buildCharts();
    renderCharts();
  }

  // ------------------------------------------------------------------ rendering

  function renderAll() {
    renderHeader();
    renderConnection();
    renderBanner();
    renderState();
    renderTiles();
    renderRange();
    renderCharts();
    renderTimeline();
    renderTable();
    renderMonitoring();
    renderAlerts();
    renderSessions();
    renderBaseline();
  }

  function renderClockBits() {
    renderHeader();
    renderState();
    renderSessions();
  }

  function showEmpty(message) {
    $("emptyState").hidden = false;
    $("emptyState").textContent = message;
    document.querySelector(".summary").hidden = true;
    document.querySelector(".layout").hidden = true;
  }

  function setApiOk(ok) {
    state.apiOk = ok;
    renderConnection();
  }

  function renderConnection() {
    const el = $("connStatus");
    el.dataset.state = !state.apiOk ? "down" : state.hubConnected ? "live" : "polling";
    $("connText").textContent = !state.apiOk ? t("conn.down")
      : state.hubConnected ? t("conn.live") : t("conn.polling", { s: POLL_MS / 1000 });
  }

  function renderDevicePicker() {
    $("deviceSelect").innerHTML = state.devices.map((d) =>
      `<option value="${d.id}" ${d.id === state.deviceId ? "selected" : ""}>${esc(d.patientLabel)}</option>`).join("");
  }

  function renderHeader() {
    const d = state.device;
    $("sosButton").disabled = !d;
    if (!d) return;
    const status = d.monitoringPaused && d.online ? "paused" : d.online ? "online" : "offline";
    $("deviceStatus").dataset.state = status;
    $("deviceStatusText").textContent = status === "paused" ? t("pausedState")
      : status === "online" ? t("online") : d.lastSeen ? t("offline") : t("neverSeen");
    const meta = [];
    if (d.lastSeen) meta.push(t("lastSeen", { ago: ago(new Date(d.lastSeen)) }));
    if (d.firmware) meta.push(t("firmware", { v: d.firmware }));
    if (d.lastRssi !== null && d.lastRssi !== undefined) meta.push(t("rssi", { v: d.lastRssi }));
    $("deviceMeta").textContent = meta.join(" · ");
  }

  function alertTitle(a) { return t("alert." + a.type); }

  function alertDetail(a) {
    const c = state.config?.alerts || {};
    const counts = { low_hr: c.lowHrCount, high_hr_at_rest: c.highHrCount, low_spo2: c.lowSpo2Count };
    const n = a.type === "device_offline" ? state.config?.monitoring?.offlineAfterMinutes : counts[a.type];
    return t("alertDetail." + a.type, { v: num(a.value, 0), n: n ?? "" });
  }

  const ICON_CRITICAL = `<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M10 2 1.5 17h17L10 2z"/><path class="icon-ink" d="M9.1 7.5h1.8l-.3 5H9.4zM9.1 14h1.8v1.8H9.1z"/></svg>`;
  const ICON_WARNING = `<svg viewBox="0 0 20 20" aria-hidden="true"><circle cx="10" cy="10" r="8.5"/><path class="icon-ink" d="M9.1 5h1.8l-.3 6.2H9.4zM9.1 12.8h1.8v1.8H9.1z"/></svg>`;

  function renderBanner() {
    const critical = state.openAlerts.filter((a) => a.severity === "critical");
    const banner = $("alertBanner");
    banner.hidden = critical.length === 0;
    setHtml(banner, critical.map((a) => `
      <div class="banner-row">
        <span class="banner-icon">${ICON_CRITICAL}</span>
        <span class="banner-sev">${esc(t("severity.critical"))}</span>
        <span class="banner-text"><strong>${esc(alertTitle(a))}</strong> · ${esc(alertDetail(a))}</span>
        <span class="banner-time">${esc(dateTime(new Date(a.createdAt)))}</span>
        <button class="btn btn-on-critical btn-sm" data-ack="${a.id}" type="button">${esc(t("acknowledge"))}</button>
      </div>`).join(""));
  }

  // "↑ RMSSD +1.3σ": arrow = direction vs. baseline, bold = outside ±threshold.
  function zChip(label, z, kind) {
    const th = state.config.classification.zThreshold;
    let text = label, arrow, word;
    if (z === null || z === undefined) { arrow = "·"; word = t("chip.na"); }
    else if (kind === "motion") {
      const ex = state.config.classification.exertionMotionZ;
      text = z > ex ? t("chip.motionHigh") : z > th ? t("chip.motionMid") : t("chip.motionLow");
      arrow = z > th ? "↑" : "·";
      word = text;
    } else {
      arrow = z > th ? "↑" : z < -th ? "↓" : "→";
      word = z > th ? t("chip.up") : z < -th ? t("chip.down") : t("chip.normal");
    }
    const flagged = arrow === "↑" || arrow === "↓";
    return `<span class="chip ${flagged ? "chip-flag" : ""}" title="${esc(`${label}: ${word}`)}"><span class="chip-arrow">${arrow}</span>${esc(text)}<span class="chip-z">${esc(signedZ(z))}</span></span>`;
  }

  function renderState() {
    const d = state.device;
    const r = latest();
    const swatch = $("stateSwatch");
    let cls = "pending", title, explain = "", chips = "", conf = null;

    if (d?.monitoringPaused) {
      title = t("pausedState"); explain = t("pausedHint"); cls = "paused";
    } else if (d && !d.online && d.lastSeen) {
      title = t("offline"); explain = t("offlineHint", { time: dateTime(new Date(d.lastSeen)) }); cls = "offline";
    } else if (!r) {
      title = t("noReadings"); explain = t("noReadingsHint");
    } else if (!r.classification) {
      title = t("class.pending");
      explain = t("baselineBuilding", { n: state.baseline?.samples ?? 0, req: state.baseline?.required ?? 15 });
      if (state.activeSession?.scenarioLabel !== "rest") explain += " " + t("startRestHint");
    } else {
      const c = r.classification;
      cls = c.class;
      title = t("class." + c.class);
      explain = t("explain." + c.class);
      if (c.class !== "unclassified") conf = c.confidence;
      if (c.class !== "low_quality") {
        chips = zChip(t("metric.hr"), c.zHr) + zChip("RMSSD", c.zRmssd) +
                zChip(t("metric.skinTemp"), c.zSkinTemp) + zChip(t("metric.motion"), c.zMotion, "motion");
      }
    }

    swatch.style.background = `var(--class-${["paused", "offline"].includes(cls) ? "pending" : cls})`;
    $("stateCard").dataset.cls = cls;
    $("stateClass").textContent = title;
    $("stateExplain").textContent = explain;
    setHtml($("stateChips"), chips);
    $("stateConfidenceWrap").hidden = conf === null;
    if (conf !== null) {
      $("stateConfidenceBar").style.width = `${Math.round(conf * 100)}%`;
      $("stateConfidence").textContent = `${num(conf * 100, 0)} %`;
    }
    $("stateTime").textContent = r ? t("measuredAt", { time: time(new Date(r.timestamp)), ago: ago(new Date(r.timestamp)) }) : "";
  }

  function renderTiles() {
    const r = latest();
    const c = r?.classification;
    const b = (m) => baselineMetric(m);

    // Hero: pulse.
    $("heroHr").textContent = r?.hr != null ? num(r.hr, 0) : "–";
    $("heroHrDelta").textContent = c?.zHr != null ? t("vsBaseline", { z: signedZ(c.zHr) }) : (state.baseline?.ready ? "" : t("noBaseline"));
    const bh = b("hr");
    $("heroHrMeta").textContent = bh && state.baseline?.ready ? t("baselineValue", { v: `${num(bh.mean, 0)} ± ${num(bh.stdDev, 0)} bpm` }) : "";

    const tiles = [
      { key: "rmssd", value: r?.rmssd, digits: 0, unit: "ms", z: c?.zRmssd, base: b("rmssd"), baseDigits: 0 },
      { key: "spo2", value: r?.spo2, digits: 0, unit: "%", note: t("metric.spo2Note") },
      { key: "skinTemp", value: r?.skinTempC, digits: 1, unit: "°C", z: c?.zSkinTemp, base: b("skin_temp"), baseDigits: 1 },
      { key: "motion", value: r?.motionRms, digits: 3, unit: "g", z: c?.zMotion, base: b("motion"), baseDigits: 3 },
      { key: "quality", value: r ? r.quality * 100 : null, digits: 0, unit: "%",
        note: `≥ ${num(minQuality() * 100, 0)} %`, warn: r && r.quality < minQuality() },
    ];
    setHtml($("tiles"), tiles.map((x) => {
      let sub = x.note || "";
      if (x.z !== undefined) {
        sub = x.z != null ? t("vsBaseline", { z: signedZ(x.z) })
          : x.base && state.baseline?.ready ? t("baselineValue", { v: num(x.base.mean, x.baseDigits) }) : "";
      }
      return `<div class="card tile ${x.warn ? "tile-warn" : ""}">
        <div class="card-label">${esc(t("metric." + x.key))}</div>
        <div class="tile-value">${x.value != null ? esc(num(x.value, x.digits)) : "–"}<span class="tile-unit">${esc(x.unit)}</span></div>
        <div class="tile-sub">${esc(sub)}</div>
      </div>`;
    }).join(""));
  }

  function renderRange() {
    document.querySelectorAll("#rangePicker button").forEach((b) =>
      b.setAttribute("aria-pressed", String(Number(b.dataset.hours) === state.hours)));
  }

  function windowRange() {
    const to = Date.now();
    return { from: to - state.hours * 3600e3, to };
  }

  function renderCharts() {
    if (!state.config || !state.charts.length) return;
    const { from, to } = windowRange();
    const r = latest();
    state.charts.forEach((chart) => {
      chart.update({ readings: state.readings, baseline: state.baseline, from, to, intervalS: intervalS(), minQuality: minQuality() });
      const v = r?.[chart.spec.field];
      $("chartValue-" + chart.spec.key).textContent = v != null ? `${num(v, chart.spec.digits)} ${chart.spec.unit}` : "–";
    });
  }

  function timelineRuns() {
    const { from, to } = windowRange();
    const step = intervalS() * 1000;
    const runs = [];
    for (const r of state.readings) {
      const end = Date.parse(r.timestamp);
      const start = end - step;
      if (end < from) continue;
      const cls = classOf(r);
      const last = runs[runs.length - 1];
      if (last && last.cls === cls && start - last.end <= step * 0.5) last.end = end;
      else runs.push({ cls, start: Math.max(start, from), end });
    }
    return { runs, from, to };
  }

  function renderTimeline() {
    const { runs, from, to } = timelineRuns();
    const span = to - from;
    setHtml($("timeline"), runs.map((run) => {
      const left = ((run.start - from) / span) * 100;
      const width = Math.max(((run.end - run.start) / span) * 100, 0.25);
      return `<span class="run" style="left:${left.toFixed(3)}%;width:${width.toFixed(3)}%;background:var(--class-${run.cls})"></span>`;
    }).join(""));
    $("timelineStart").textContent = time(new Date(from));
    $("timelineEnd").textContent = time(new Date(to));
  }

  function onTimelineHover(e) {
    const rect = e.currentTarget.getBoundingClientRect();
    const { from, to } = windowRange();
    const at = from + ((e.clientX - rect.left) / rect.width) * (to - from);
    const step = intervalS() * 1000;
    const r = state.readings.find((x) => { const end = Date.parse(x.timestamp); return at <= end && at > end - step; });
    const tip = $("tooltip");
    if (!r) { tip.hidden = true; return; }
    const c = r.classification;
    tip.innerHTML = `<strong>${esc(time(new Date(r.timestamp)))}</strong><br>
      <span class="key key-swatch" style="background:var(--class-${classOf(r)})"></span>${esc(t("class." + classOf(r)))}
      ${c && c.class !== "low_quality" && c.class !== "unclassified" ? ` · ${num(c.confidence * 100, 0)} %` : ""}<br>
      ${esc(t("metric.hr"))} ${esc(num(r.hr, 0))} bpm · RMSSD ${esc(num(r.rmssd, 0))} ms`;
    positionTip(e);
  }

  function onDistributionHover(e) {
    const seg = e.target.closest("[data-seg]");
    const tip = $("tooltip");
    if (!seg) { tip.hidden = true; return; }
    tip.innerHTML = `<span class="key key-swatch" style="background:var(--class-${seg.dataset.seg})"></span>${esc(t("class." + seg.dataset.seg))}: <strong>${seg.dataset.count}</strong>`;
    positionTip(e);
  }

  function positionTip(e) {
    const tip = $("tooltip");
    tip.classList.remove("toast");
    tip.hidden = false;
    const w = tip.offsetWidth, h = tip.offsetHeight;
    let x = e.clientX + 14, y = e.clientY + 14;
    if (x + w > innerWidth - 8) x = e.clientX - w - 14;
    if (y + h > innerHeight - 8) y = e.clientY - h - 14;
    tip.style.left = `${Math.max(8, x)}px`;
    tip.style.top = `${Math.max(8, y)}px`;
  }

  function renderTable() {
    const rows = state.readings.slice(-15).reverse();
    const mq = minQuality();
    setHtml($("readingsTable").querySelector("tbody"), rows.length ? rows.map((r) => `
      <tr class="${r.quality < mq ? "row-lowq" : ""}">
        <td>${esc(time(new Date(r.timestamp), true))}</td>
        <td class="num">${esc(num(r.hr, 0))}</td>
        <td class="num">${esc(num(r.rmssd, 0))}</td>
        <td class="num">${esc(num(r.spo2, 0))}</td>
        <td class="num">${esc(num(r.skinTempC, 1))}</td>
        <td class="num">${esc(num(r.motionRms, 3))}</td>
        <td class="num">${esc(num(r.quality * 100, 0))} %</td>
        <td><span class="key key-swatch" style="background:var(--class-${classOf(r)})"></span>${esc(t("class." + classOf(r)))}</td>
        <td class="err">${esc(r.lastError || "")}</td>
      </tr>`).join("") : `<tr><td colspan="9" class="muted">${esc(t("noReadings"))}</td></tr>`);
  }

  function renderMonitoring() {
    const d = state.device;
    if (!d) return;
    const pill = $("monitoringPill");
    pill.textContent = d.monitoringPaused ? t("monitoring.paused") : t("monitoring.active");
    pill.dataset.state = d.monitoringPaused ? "paused" : "active";
    const btn = $("monitoringToggle");
    btn.textContent = d.monitoringPaused ? t("monitoring.resume") : t("monitoring.pause");
    btn.classList.toggle("btn-primary", d.monitoringPaused);
  }

  function renderAlerts() {
    const all = new Map();
    for (const a of state.alertHistory) all.set(a.id, a);
    for (const a of state.openAlerts) all.set(a.id, a);
    const list = [...all.values()].sort((a, b) => Date.parse(b.createdAt) - Date.parse(a.createdAt)).slice(0, 12);
    const open = list.filter((a) => !a.acknowledgedAt).length;
    $("alertCount").textContent = open ? String(open) : "";
    $("alertCount").hidden = !open;
    setHtml($("alertList"), list.length ? list.map((a) => `
      <li class="alert-item sev-${a.severity} ${a.acknowledgedAt ? "is-acked" : ""}">
        <span class="alert-icon">${a.severity === "critical" ? ICON_CRITICAL : ICON_WARNING}</span>
        <div class="alert-body">
          <div class="alert-title"><span class="sev-label">${esc(t("severity." + a.severity))}</span> ${esc(alertTitle(a))}</div>
          <div class="alert-detail">${esc(alertDetail(a))}</div>
          <div class="alert-time">${esc(dateTime(new Date(a.createdAt)))}${a.acknowledgedAt ? " · " + esc(t("acknowledgedAt", { time: time(new Date(a.acknowledgedAt)) })) : ""}</div>
        </div>
        ${a.acknowledgedAt ? "" : `<button class="btn btn-sm" data-ack="${a.id}" type="button">${esc(t("acknowledge"))}</button>`}
      </li>`).join("") : `<li class="muted">${esc(t("noAlerts"))}</li>`);
  }

  function distribution(s) {
    const order = CLASS_ORDER.filter((c) => c !== "pending");
    const entries = order.map((c) => [c, s.classCounts[c] || 0]).concat([["pending", s.classCounts.none || 0]]).filter(([, n]) => n > 0);
    const total = entries.reduce((a, [, n]) => a + n, 0);
    if (!total) return "";
    return `<div class="dist" role="img" aria-label="${esc(entries.map(([c, n]) => `${t("class." + c)} ${n}`).join(", "))}">${entries.map(([c, n]) =>
      `<span data-seg="${c}" data-count="${n}" style="flex-grow:${n};background:var(--class-${c})"></span>`).join("")}</div>`;
  }

  function accuracy(s) {
    if (!s.expectedClass) return null;
    const judged = Object.entries(s.classCounts).filter(([c]) => c !== "low_quality" && c !== "none").reduce((a, [, n]) => a + n, 0);
    return judged ? (s.classCounts[s.expectedClass] || 0) / judged : null;
  }

  function sessionMeta(s) {
    const parts = [t("readingsCount", { n: s.readings })];
    if (s.expectedClass) parts.push(t("expected", { cls: t("class." + s.expectedClass) }));
    const acc = accuracy(s);
    if (acc !== null) parts.push(t("matched", { p: `${num(acc * 100, 0)} %` }));
    return parts.join(" · ");
  }

  function renderSessions() {
    const a = state.activeSession;
    setHtml($("activeSession"), a ? `
      <div class="active-row">
        <span class="live-dot"></span>
        <div class="active-text">
          <div><strong>${esc(t("scenario." + a.scenarioLabel))}</strong> · ${esc(t("running"))} ${esc(duration(Date.now() - Date.parse(a.startedAt)))}</div>
          <div class="muted small">${esc(sessionMeta(a))}</div>
        </div>
        <button class="btn btn-sm" type="button" data-end-session>${esc(t("end"))}</button>
      </div>${distribution(a)}` : `<p class="muted small">${esc(t("noActiveSession"))}</p>`);

    const past = state.sessions.filter((s) => s.endedAt);
    setHtml($("sessionList"), past.length ? past.map((s) => `
      <li>
        <div class="session-head"><strong>${esc(t("scenario." + s.scenarioLabel))}</strong>
          <span class="muted small">${esc(dateTime(new Date(s.startedAt)))}–${esc(time(new Date(s.endedAt)))}</span></div>
        ${distribution(s)}
        <div class="muted small">${esc(sessionMeta(s))}</div>
      </li>`).join("") : `<li class="muted small">${esc(t("noSessions"))}</li>`);
  }

  function renderBaseline() {
    const b = state.baseline;
    if (!b) return;
    $("baselineBar").style.width = `${Math.min(100, (b.samples / b.required) * 100)}%`;
    $("baselineBar").dataset.ready = String(b.ready);
    $("baselineText").textContent = b.ready ? t("baseline.ready", { n: b.samples }) : t("baseline.building", { n: b.samples, req: b.required });
    const label = { hr: [t("metric.hr"), "bpm", 0], rmssd: ["RMSSD", "ms", 0], skin_temp: [t("metric.skinTemp"), "°C", 1], motion: [t("metric.motion"), "g", 3] };
    setHtml($("baselineTable").querySelector("tbody"), b.metrics.map((m) => {
      const [name, unit, d] = label[m.metric] || [m.metric, "", 2];
      return `<tr><td>${esc(name)} <span class="muted">${esc(unit)}</span></td><td class="num">${esc(num(m.mean, d))}</td><td class="num">${esc(num(m.stdDev, d))}</td><td class="num">${m.sampleCount}</td></tr>`;
    }).join(""));
  }

  boot();
})();
