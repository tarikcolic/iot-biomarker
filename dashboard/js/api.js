// Thin wrapper around the REST API and the optional SignalR push channel.
(function () {
  const base = (window.MONKEYSPAW_CONFIG?.apiBaseUrl || "").replace(/\/$/, "");

  async function request(method, path, body) {
    const res = await fetch(base + path, {
      method,
      headers: body ? { "Content-Type": "application/json" } : undefined,
      body: body ? JSON.stringify(body) : undefined,
    });
    if (!res.ok) {
      let detail = res.statusText;
      try { detail = (await res.json()).detail || detail; } catch { /* not JSON */ }
      throw new Error(`${res.status} ${detail}`);
    }
    return res.status === 204 ? null : res.json();
  }

  const api = {
    config: () => request("GET", "/api/config"),
    devices: () => request("GET", "/api/devices"),
    live: (id, { afterId, hours } = {}) => {
      const q = new URLSearchParams();
      if (afterId) q.set("afterId", afterId);
      if (hours) q.set("hours", hours);
      return request("GET", `/api/devices/${id}/live?${q}`);
    },
    setMonitoring: (id, paused) => request("PUT", `/api/devices/${id}/monitoring`, { paused }),
    sendSos: (id) => request("POST", `/api/devices/${id}/sos`),
    sessions: (id) => request("GET", `/api/devices/${id}/sessions?limit=12`),
    startSession: (id, scenarioLabel) => request("POST", `/api/devices/${id}/sessions`, { scenarioLabel }),
    endSession: (sessionId) => request("POST", `/api/sessions/${sessionId}/end`),
    alerts: (id) => request("GET", `/api/alerts?deviceId=${id}&status=all&limit=25`),
    acknowledge: (alertId) => request("POST", `/api/alerts/${alertId}/acknowledge`),
    resetBaseline: (id) => request("DELETE", `/api/devices/${id}/baseline`),
    exportUrl: (id) => `${base}/api/devices/${id}/export.csv`,

    /**
     * Opens the SignalR connection. Returns null when SignalR is unavailable;
     * the dashboard then relies on polling alone.
     */
    async connectHub(handlers, onState) {
      if (!window.signalR) return null;
      const conn = new signalR.HubConnectionBuilder()
        .withUrl(base + "/hubs/monitor", { withCredentials: false })
        .withAutomaticReconnect([0, 2000, 5000, 10000, 30000])
        .configureLogging(signalR.LogLevel.Warning)
        .build();
      for (const [event, fn] of Object.entries(handlers)) conn.on(event, fn);
      conn.onreconnecting(() => onState(false));
      conn.onreconnected(() => onState(true));
      conn.onclose(() => onState(false));
      try {
        await conn.start();
        onState(true);
        return conn;
      } catch {
        onState(false);
        return null;
      }
    },
  };

  window.API = api;
})();
