using Microsoft.AspNetCore.SignalR;
using MonkeysPaw.Contracts;
using MonkeysPaw.Hubs;

namespace MonkeysPaw.Services;

/// <summary>
/// Pushes changes to open dashboards over SignalR. Best effort: the dashboard
/// also polls, so a missed push (e.g. on a serverless host) only delays an update.
/// </summary>
public class LiveNotifier(IHubContext<MonitorHub> hub, ILogger<LiveNotifier> log)
{
    public Task ReadingsAdded(int deviceId, IReadOnlyList<ReadingDto> readings) => Send("readingsAdded", deviceId, readings);
    public Task AlertRaised(AlertDto alert) => Send("alertRaised", alert.DeviceId, alert);
    public Task AlertAcknowledged(AlertDto alert) => Send("alertAcknowledged", alert.DeviceId, alert);
    public Task DeviceUpdated(DeviceDto device) => Send("deviceUpdated", device.Id, device);
    public Task SessionsChanged(int deviceId) => Send("sessionsChanged", deviceId, null);
    public Task BaselineChanged(int deviceId) => Send("baselineChanged", deviceId, null);

    async Task Send(string method, int deviceId, object? payload)
    {
        try
        {
            await hub.Clients.All.SendAsync(method, deviceId, payload);
        }
        catch (Exception ex)
        {
            log.LogWarning(ex, "SignalR push {Method} failed", method);
        }
    }
}
