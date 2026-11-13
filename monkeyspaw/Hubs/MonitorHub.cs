using Microsoft.AspNetCore.SignalR;

namespace MonkeysPaw.Hubs;

/// <summary>
/// Server → dashboard push only. Events (all carry deviceId first):
/// readingsAdded, alertRaised, alertAcknowledged, deviceUpdated, sessionsChanged, baselineChanged.
/// </summary>
public class MonitorHub : Hub;
