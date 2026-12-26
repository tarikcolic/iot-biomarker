using System.Globalization;
using System.Text;
using Microsoft.AspNetCore.Mvc;
using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Options;
using MonkeysPaw.Contracts;
using MonkeysPaw.Data;
using MonkeysPaw.Models;
using MonkeysPaw.Services;

namespace MonkeysPaw.Controllers;

/// <summary>Dashboard endpoints. No login: this is a demo and every viewer is "the doctor".</summary>
[ApiController]
[Route("api/devices")]
public class DevicesController(
    MonitorDbContext db,
    MonitorService monitor,
    LiveNotifier live,
    IOptions<MonitoringOptions> options,
    TimeProvider clock) : ControllerBase
{
    DateTime Now => clock.GetUtcNow().UtcDateTime;
    int OfflineAfter => options.Value.OfflineAfterMinutes;

    [HttpGet]
    public async Task<List<DeviceDto>> List()
    {
        await monitor.CheckOfflineDevicesAsync();
        var devices = await db.Devices.AsNoTracking().OrderBy(d => d.Id).ToListAsync();
        return devices.Select(d => d.ToDto(Now, OfflineAfter)).ToList();
    }

    /// <summary>
    /// Everything the dashboard shows, in one request. Without afterId it returns
    /// the last <paramref name="hours"/> hours of readings; with afterId only the
    /// readings stored since then (buffered ones can be older than the newest shown).
    /// </summary>
    [HttpGet("{id:int}/live")]
    public async Task<ActionResult<LiveDto>> Live(int id, long? afterId, double hours = 6)
    {
        await monitor.CheckOfflineDevicesAsync();
        var device = await db.Devices.AsNoTracking().FirstOrDefaultAsync(d => d.Id == id);
        if (device is null) return NotFound();

        var query = db.Readings.AsNoTracking().Include(r => r.Classification).Where(r => r.DeviceId == id);
        query = afterId is { } after
            ? query.Where(r => r.Id > after).OrderBy(r => r.Id).Take(500)
            : query.Where(r => r.Timestamp >= Now.AddHours(-Math.Clamp(hours, 0.25, 72)))
                   .OrderBy(r => r.Timestamp).Take(5000);
        var readings = await query.ToListAsync();

        var openAlerts = await db.Alerts.AsNoTracking()
            .Where(a => a.DeviceId == id && a.AcknowledgedAt == null)
            .OrderByDescending(a => a.CreatedAt).Take(50).ToListAsync();

        var active = (await monitor.GetSessionsAsync(id, 1, activeOnly: true)).FirstOrDefault();

        return new LiveDto(
            device.ToDto(Now, OfflineAfter),
            readings.OrderBy(r => r.Timestamp).Select(r => r.ToDto()).ToList(),
            openAlerts.Select(a => a.ToDto()).ToList(),
            await monitor.GetBaselineAsync(id),
            active,
            Now);
    }

    /// <summary>Pause or resume monitoring. The device learns it from the response to its next POST.</summary>
    [HttpPut("{id:int}/monitoring")]
    public async Task<ActionResult<DeviceDto>> SetMonitoring(int id, SetMonitoringRequest request)
    {
        var device = await db.Devices.FindAsync(id);
        if (device is null) return NotFound();
        device.MonitoringPaused = request.Paused;
        await db.SaveChangesAsync();

        var dto = device.ToDto(Now, OfflineAfter);
        await live.DeviceUpdated(dto);
        return dto;
    }

    /// <summary>Blink SOS on the device's LED. The device learns it from the response to its next call.</summary>
    [HttpPost("{id:int}/sos")]
    public async Task<ActionResult<DeviceDto>> SendSos(int id)
    {
        var device = await db.Devices.FindAsync(id);
        if (device is null) return NotFound();
        device.SosRequestedAt = Now;
        await db.SaveChangesAsync();
        return device.ToDto(Now, OfflineAfter);
    }

    [HttpGet("{id:int}/baseline")]
    public Task<BaselineDto> Baseline(int id) => monitor.GetBaselineAsync(id);

    /// <summary>Forget the baseline; it is rebuilt from the next 15 rest readings.</summary>
    [HttpDelete("{id:int}/baseline")]
    public async Task<IActionResult> ResetBaseline(int id)
    {
        await db.Baselines.Where(b => b.DeviceId == id).ExecuteDeleteAsync();
        await live.BaselineChanged(id);
        return NoContent();
    }

    [HttpGet("{id:int}/sessions")]
    public Task<List<SessionDto>> Sessions(int id, int limit = 20) =>
        monitor.GetSessionsAsync(id, Math.Clamp(limit, 1, 100));

    /// <summary>Start a labelled scenario. Any running scenario on this device is ended first.</summary>
    [HttpPost("{id:int}/sessions")]
    public async Task<ActionResult<SessionDto>> StartSession(int id, StartSessionRequest request)
    {
        if (!Scenario.ExpectedClass.ContainsKey(request.ScenarioLabel))
            return Problem(detail: $"Unknown scenario '{request.ScenarioLabel}'", statusCode: 400);
        if (!await db.Devices.AnyAsync(d => d.Id == id)) return NotFound();

        var now = Now;
        var start = request.StartedAt?.ToUniversalTime() ?? now;
        var end = request.EndedAt?.ToUniversalTime();
        if (start > now || start < now.AddHours(-24) || end <= start || end > now)
            return Problem(detail: "startedAt/endedAt must lie within the last 24 hours, start before end", statusCode: 400);

        // Only one running scenario per device: starting a new one ends the old one.
        if (end is null)
            await db.Sessions.Where(s => s.DeviceId == id && s.EndedAt == null)
                .ExecuteUpdateAsync(s => s.SetProperty(x => x.EndedAt, start));

        var session = new MonitoringSession { DeviceId = id, ScenarioLabel = request.ScenarioLabel, StartedAt = start, EndedAt = end };
        db.Sessions.Add(session);
        await db.SaveChangesAsync();
        await live.SessionsChanged(id);

        return (await monitor.GetSessionsAsync(id, 1, sessionId: session.Id)).First();
    }

    /// <summary>All readings with their class and scenario label, for the Python notebook.</summary>
    [HttpGet("{id:int}/export.csv")]
    public async Task<IActionResult> Export(int id, double days = 30)
    {
        var device = await db.Devices.AsNoTracking().FirstOrDefaultAsync(d => d.Id == id);
        if (device is null) return NotFound();

        var from = Now.AddDays(-Math.Clamp(days, 1, 365));
        var readings = await db.Readings.AsNoTracking().Include(r => r.Classification)
            .Where(r => r.DeviceId == id && r.Timestamp >= from).OrderBy(r => r.Timestamp).ToListAsync();
        var sessions = await db.Sessions.AsNoTracking().Where(s => s.DeviceId == id).ToListAsync();

        var inv = CultureInfo.InvariantCulture;
        string N(double? v) => v?.ToString(inv) ?? "";
        var csv = new StringBuilder();
        csv.AppendLine("reading_id,timestamp_utc,hr,rmssd,spo2,skin_temp_c,motion_rms,quality,last_error,class,confidence,z_hr,z_rmssd,z_skin_temp,z_motion,session_id,scenario,expected_class");
        foreach (var r in readings)
        {
            var s = sessions.FirstOrDefault(s => s.StartedAt <= r.Timestamp && (s.EndedAt ?? DateTime.MaxValue) >= r.Timestamp);
            var c = r.Classification;
            csv.AppendLine(string.Join(',',
                r.Id, r.Timestamp.ToString("yyyy-MM-ddTHH:mm:ssZ", inv), N(r.Hr), N(r.Rmssd), N(r.Spo2), N(r.SkinTempC),
                N(r.MotionRms), N(r.Quality), (r.LastError ?? "").Replace(',', ';'), c?.Class ?? "", N(c?.Confidence),
                N(c?.ZHr), N(c?.ZRmssd), N(c?.ZSkinTemp), N(c?.ZMotion), s?.Id.ToString(inv) ?? "", s?.ScenarioLabel ?? "",
                s is null ? "" : Scenario.ExpectedClass.GetValueOrDefault(s.ScenarioLabel) ?? ""));
        }

        var name = $"monkeyspaw-device{id}-{Now:yyyyMMdd-HHmm}.csv";
        return File(Encoding.UTF8.GetBytes(csv.ToString()), "text/csv", name);
    }
}
