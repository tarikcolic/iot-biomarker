using Microsoft.AspNetCore.Mvc;
using Microsoft.EntityFrameworkCore;
using MonkeysPaw.Contracts;
using MonkeysPaw.Data;
using MonkeysPaw.Services;

namespace MonkeysPaw.Controllers;

[ApiController]
[Route("api/alerts")]
public class AlertsController(MonitorDbContext db, MonitorService monitor, LiveNotifier live, TimeProvider clock) : ControllerBase
{
    /// <summary>Alerts, newest first. status=open returns only unacknowledged ones.</summary>
    [HttpGet]
    public async Task<List<AlertDto>> List(int? deviceId, string status = "all", int limit = 50)
    {
        await monitor.CheckOfflineDevicesAsync();

        var query = db.Alerts.AsNoTracking();
        if (deviceId is { } id) query = query.Where(a => a.DeviceId == id);
        if (status == "open") query = query.Where(a => a.AcknowledgedAt == null);

        var alerts = await query.OrderByDescending(a => a.CreatedAt).Take(Math.Clamp(limit, 1, 500)).ToListAsync();
        return alerts.Select(a => a.ToDto()).ToList();
    }

    /// <summary>A critical alert stays on screen until someone acknowledges it here.</summary>
    [HttpPost("{id:long}/acknowledge")]
    public async Task<ActionResult<AlertDto>> Acknowledge(long id)
    {
        var alert = await db.Alerts.FindAsync(id);
        if (alert is null) return NotFound();

        alert.AcknowledgedAt ??= clock.GetUtcNow().UtcDateTime;
        await db.SaveChangesAsync();

        var dto = alert.ToDto();
        await live.AlertAcknowledged(dto);
        return dto;
    }
}
