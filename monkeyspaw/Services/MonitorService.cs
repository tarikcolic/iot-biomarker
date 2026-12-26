using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Options;
using MonkeysPaw.Contracts;
using MonkeysPaw.Data;
using MonkeysPaw.Models;

namespace MonkeysPaw.Services;

/// <summary>
/// Storing, classifying and alerting. Everything happens inside the device's
/// request: serverless hosts such as Vercel do not run background services
/// between requests, so there is no queue that could be lost.
/// </summary>
public class MonitorService(
    MonitorDbContext db,
    LiveNotifier live,
    IOptions<MonitoringOptions> monitoring,
    IOptions<ClassificationOptions> classification,
    IOptions<AlertOptions> alerts,
    TimeProvider clock,
    ILogger<MonitorService> log)
{
    readonly MonitoringOptions _mon = monitoring.Value;
    readonly ClassificationOptions _cls = classification.Value;
    readonly AlertOptions _alert = alerts.Value;

    /// <summary>An SOS the device did not fetch in this time is dropped, so it does not start blinking much later.</summary>
    static readonly TimeSpan SosLifetime = TimeSpan.FromMinutes(5);

    static long _lastOfflineCheckTicks;

    DateTime Now => clock.GetUtcNow().UtcDateTime;

    // ---------------------------------------------------------------- device side

    public async Task<Device?> AuthenticateAsync(string? apiKey)
    {
        if (string.IsNullOrWhiteSpace(apiKey)) return null;
        var hash = DeviceKeys.Hash(apiKey);
        return await db.Devices.FirstOrDefaultAsync(d => d.ApiKeyHash == hash);
    }

    public async Task<DeviceResponse> IngestAsync(Device device, DeviceReadingsRequest req)
    {
        var now = Now;
        var incoming = new List<Reading>();
        var rejected = 0;

        foreach (var r in req.Readings)
        {
            var ts = ResolveTimestamp(r, now);
            if (ts is null || !IsPlausible(r)) { rejected++; continue; }

            incoming.Add(new Reading
            {
                DeviceId = device.Id,
                Timestamp = ts.Value,
                ReceivedAt = now,
                Hr = Round(r.Hr, 1),
                Rmssd = Round(r.Rmssd, 1),
                Spo2 = Round(r.Spo2, 1),
                SkinTempC = Round(r.SkinTempC, 2),
                MotionRms = Round(r.MotionRms, 4),
                Quality = Math.Round(r.Quality, 3),
                LastError = Truncate(r.Error, 64),
            });
        }

        // A device that resends a batch whose response it never received must not
        // create duplicates; (DeviceId, Timestamp) is unique.
        var duplicates = 0;
        if (incoming.Count > 0)
        {
            var min = incoming.Min(x => x.Timestamp);
            var max = incoming.Max(x => x.Timestamp);
            var existing = (await db.Readings
                    .Where(x => x.DeviceId == device.Id && x.Timestamp >= min && x.Timestamp <= max)
                    .Select(x => x.Timestamp).ToListAsync())
                .ToHashSet();

            var unique = new List<Reading>();
            foreach (var r in incoming.OrderBy(x => x.Timestamp))
            {
                if (existing.Add(r.Timestamp)) unique.Add(r);
                else duplicates++;
            }
            incoming = unique;
        }

        device.LastSeen = now;
        device.Firmware = Truncate(req.Fw, 32) ?? device.Firmware;
        device.LastRssi = req.Rssi ?? device.LastRssi;
        db.Readings.AddRange(incoming);
        await db.SaveChangesAsync();

        var newAlerts = new List<Alert>();
        foreach (var reading in incoming)
            newAlerts.AddRange(await ProcessAsync(reading));

        await live.ReadingsAdded(device.Id, incoming.Select(r => r.ToDto()).ToList());
        foreach (var a in newAlerts) await live.AlertRaised(a.ToDto());
        await live.DeviceUpdated(device.ToDto(now, _mon.OfflineAfterMinutes));

        if (rejected > 0) log.LogWarning("Device {Id}: rejected {Count} implausible readings", device.Id, rejected);
        return Response(device, incoming.Count, duplicates, rejected);
    }

    public async Task<DeviceResponse> CheckinAsync(Device device, DeviceCheckinRequest req)
    {
        device.LastSeen = Now;
        device.Firmware = Truncate(req.Fw, 32) ?? device.Firmware;
        device.LastRssi = req.Rssi ?? device.LastRssi;
        await db.SaveChangesAsync();
        if (!string.IsNullOrEmpty(req.Error))
            log.LogWarning("Device {Id} reported error {Error} during check-in", device.Id, req.Error);
        await live.DeviceUpdated(device.ToDto(Now, _mon.OfflineAfterMinutes));
        return Response(device, 0, 0, 0);
    }

    DeviceResponse Response(Device device, int accepted, int duplicates, int rejected) => new(
        accepted, duplicates, rejected, device.MonitoringPaused, _mon.ReadingIntervalSeconds,
        new DateTimeOffset(Now).ToUnixTimeSeconds(), SosId(device));

    // The request time doubles as its id. It is repeated in every reply until it expires,
    // so a lost reply does not lose the SOS; the device ignores an id it has already played.
    long SosId(Device device) =>
        device.SosRequestedAt is { } at && Now - at < SosLifetime ? new DateTimeOffset(at).ToUnixTimeSeconds() : 0;

    DateTime? ResolveTimestamp(DeviceReading r, DateTime now)
    {
        DateTime ts;
        if (r.Ts is > 1_600_000_000 and < 4_000_000_000)
            ts = DateTimeOffset.FromUnixTimeSeconds(r.Ts.Value).UtcDateTime;
        else if (r.AgeS is >= 0)
            ts = now.AddSeconds(-r.AgeS.Value);
        else
            ts = now;

        if (ts > now.AddMinutes(_mon.MaxClockSkewMinutes)) return null;
        if (ts < now.AddHours(-_mon.MaxReadingAgeHours)) return null;
        return new DateTime(ts.Ticks - ts.Ticks % TimeSpan.TicksPerSecond, DateTimeKind.Utc);
    }

    /// <summary>Rejects only physically impossible values. Extreme but possible
    /// values (pulse 35) must get through, because they are what alerts are for.</summary>
    static bool IsPlausible(DeviceReading r) =>
        In(r.Quality, 0, 1) &&
        (r.Hr is null || In(r.Hr.Value, 0, 300)) &&
        (r.Rmssd is null || In(r.Rmssd.Value, 0, 2000)) &&
        (r.Spo2 is null || In(r.Spo2.Value, 0, 100)) &&
        (r.SkinTempC is null || In(r.SkinTempC.Value, -20, 60)) &&
        (r.MotionRms is null || In(r.MotionRms.Value, 0, 16));

    static bool In(double v, double min, double max) => double.IsFinite(v) && v >= min && v <= max;

    // ---------------------------------------------------------------- processing

    /// <summary>Classify one stored reading, learn the baseline from it, check alert rules.</summary>
    async Task<List<Alert>> ProcessAsync(Reading reading)
    {
        var baselines = await db.Baselines.Where(b => b.DeviceId == reading.DeviceId)
            .ToDictionaryAsync(b => b.Metric);

        // Until the baseline exists, readings are stored but not classified.
        if (IsBaselineReady(baselines))
        {
            var c = Classifier.Classify(reading, baselines, _cls);
            reading.Classification = new Classification
            {
                Class = c.Class,
                Confidence = c.Confidence,
                Message = c.Message,
                ZHr = c.ZHr,
                ZRmssd = c.ZRmssd,
                ZSkinTemp = c.ZSkinTemp,
                ZMotion = c.ZMotion,
                CreatedAt = Now,
            };
        }

        // Classify first, then learn: a reading is never judged against itself.
        if (reading.Quality >= _cls.MinQuality && await IsInRestSessionAsync(reading))
        {
            Learn(baselines, reading.DeviceId, BaselineMetric.Hr, reading.Hr);
            Learn(baselines, reading.DeviceId, BaselineMetric.Rmssd, reading.Rmssd);
            Learn(baselines, reading.DeviceId, BaselineMetric.SkinTemp, reading.SkinTempC);
            Learn(baselines, reading.DeviceId, BaselineMetric.Motion, reading.MotionRms);
        }

        var raised = await EvaluateAlertsAsync(reading, baselines);
        await db.SaveChangesAsync();
        return raised;
    }

    Task<bool> IsInRestSessionAsync(Reading r) => db.Sessions.AnyAsync(s =>
        s.DeviceId == r.DeviceId && s.ScenarioLabel == Scenario.Rest &&
        s.StartedAt <= r.Timestamp && (s.EndedAt == null || s.EndedAt >= r.Timestamp));

    void Learn(Dictionary<string, Baseline> baselines, int deviceId, string metric, double? value)
    {
        if (value is null) return;
        if (!baselines.TryGetValue(metric, out var b))
        {
            b = new Baseline { DeviceId = deviceId, Metric = metric };
            baselines[metric] = b;
            db.Baselines.Add(b);
        }

        // Welford's online mean/variance, keeping only Mean, StdDev and count.
        var n = b.SampleCount;
        var m2 = n > 1 ? b.StdDev * b.StdDev * (n - 1) : 0;
        var delta = value.Value - b.Mean;
        b.SampleCount = n + 1;
        b.Mean += delta / b.SampleCount;
        m2 += delta * (value.Value - b.Mean);
        b.StdDev = b.SampleCount > 1 ? Math.Sqrt(m2 / (b.SampleCount - 1)) : 0;
        b.UpdatedAt = Now;
    }

    bool IsBaselineReady(IReadOnlyDictionary<string, Baseline> b) => BaselineSamples(b) >= _mon.BaselineSampleCount;

    static int BaselineSamples(IReadOnlyDictionary<string, Baseline> b) => Math.Min(
        b.GetValueOrDefault(BaselineMetric.Hr)?.SampleCount ?? 0,
        b.GetValueOrDefault(BaselineMetric.Rmssd)?.SampleCount ?? 0);

    async Task<List<Alert>> EvaluateAlertsAsync(Reading reading, IReadOnlyDictionary<string, Baseline> baselines)
    {
        // Newest first, up to and including this reading (buffered batches can be older than "now").
        var recent = await db.Readings
            .Where(r => r.DeviceId == reading.DeviceId && r.Timestamp <= reading.Timestamp)
            .OrderByDescending(r => r.Timestamp).Take(30)
            .ToListAsync();

        var motionBaselineReady = (baselines.GetValueOrDefault(BaselineMetric.Motion)?.SampleCount ?? 0) >= _mon.BaselineSampleCount;
        bool LowMotion(Reading r) => motionBaselineReady
            ? Classifier.Z(r.MotionRms, baselines, BaselineMetric.Motion, _cls.MinStdMotion) <= _cls.ZThreshold
            : r.MotionRms < _alert.LowMotionRmsG;

        var raised = new List<Alert>();
        foreach (var rule in AlertRules.Build(_alert, LowMotion))
        {
            var streak = AlertRules.Streak(recent, rule.Matches);
            if (streak < rule.Count) continue;

            // One alert per episode: skip if this streak already produced one.
            // (After 30 straight matching readings the window slides past the
            // first alert, so a condition that lasts 30 minutes alerts again.)
            var streakStart = recent[streak - 1].Timestamp;
            var alreadyRaised = await db.Alerts.AnyAsync(a =>
                a.DeviceId == reading.DeviceId && a.Type == rule.Type &&
                a.Reading != null && a.Reading.Timestamp >= streakStart);
            if (alreadyRaised || raised.Any(a => a.Type == rule.Type)) continue;

            var alert = new Alert
            {
                DeviceId = reading.DeviceId,
                ReadingId = reading.Id,
                Type = rule.Type,
                Severity = rule.Severity,
                Message = rule.Message(reading),
                Value = rule.Value(reading),
                CreatedAt = Now,
            };
            db.Alerts.Add(alert);
            raised.Add(alert);
            log.LogWarning("Alert {Type} for device {Device}: {Message}", alert.Type, alert.DeviceId, alert.Message);
        }
        return raised;
    }

    /// <summary>
    /// "Device unreachable": no contact for N minutes. There is no timer on a
    /// serverless host, so the dashboard's own requests trigger this check
    /// (at most every 15 s per server instance). The alert therefore appears as
    /// soon as anyone is looking, which is when it matters.
    /// </summary>
    public async Task CheckOfflineDevicesAsync()
    {
        var nowTicks = Now.Ticks;
        var last = Interlocked.Read(ref _lastOfflineCheckTicks);
        if (nowTicks - last < TimeSpan.FromSeconds(15).Ticks) return;
        if (Interlocked.CompareExchange(ref _lastOfflineCheckTicks, nowTicks, last) != last) return;

        var cutoff = Now.AddMinutes(-_mon.OfflineAfterMinutes);
        var stale = await db.Devices.Where(d => d.LastSeen != null && d.LastSeen < cutoff).ToListAsync();
        foreach (var d in stale)
        {
            var lastSeen = d.LastSeen!.Value;
            var alreadyRaised = await db.Alerts.AnyAsync(a =>
                a.DeviceId == d.Id && a.Type == AlertType.DeviceOffline && a.CreatedAt >= lastSeen);
            if (alreadyRaised) continue;

            var alert = new Alert
            {
                DeviceId = d.Id,
                Type = AlertType.DeviceOffline,
                Severity = AlertSeverity.Warning,
                Message = $"Device unreachable: no data for {_mon.OfflineAfterMinutes} minutes (last contact {lastSeen:yyyy-MM-dd HH:mm:ss} UTC)",
                Value = Math.Round((Now - lastSeen).TotalMinutes, 1),
                CreatedAt = Now,
            };
            db.Alerts.Add(alert);
            await db.SaveChangesAsync();
            await live.AlertRaised(alert.ToDto());
        }
    }

    // ---------------------------------------------------------------- dashboard side

    public async Task<BaselineDto> GetBaselineAsync(int deviceId)
    {
        var list = await db.Baselines.Where(b => b.DeviceId == deviceId).AsNoTracking().ToListAsync();
        var dict = list.ToDictionary(b => b.Metric);
        var samples = BaselineSamples(dict);
        return new BaselineDto(
            samples >= _mon.BaselineSampleCount, _mon.BaselineSampleCount, samples,
            list.OrderBy(b => Array.IndexOf(BaselineMetric.All, b.Metric))
                .Select(b => new BaselineMetricDto(b.Metric, Math.Round(b.Mean, 3), Math.Round(b.StdDev, 3), b.SampleCount, b.UpdatedAt))
                .ToList());
    }

    public async Task<List<SessionDto>> GetSessionsAsync(int deviceId, int limit, bool activeOnly = false, int? sessionId = null)
    {
        var query = db.Sessions.Where(s => s.DeviceId == deviceId);
        if (activeOnly) query = query.Where(s => s.EndedAt == null);
        if (sessionId is { } sid) query = query.Where(s => s.Id == sid);
        var sessions = await query.OrderByDescending(s => s.StartedAt).Take(limit).AsNoTracking().ToListAsync();

        var result = new List<SessionDto>();
        foreach (var s in sessions)
        {
            var end = s.EndedAt ?? Now;
            var counts = await db.Readings
                .Where(r => r.DeviceId == deviceId && r.Timestamp >= s.StartedAt && r.Timestamp <= end)
                .GroupBy(r => r.Classification == null ? null : r.Classification.Class)
                .Select(g => new { Class = g.Key, Count = g.Count() })
                .ToListAsync();

            result.Add(new SessionDto(
                s.Id, s.DeviceId, s.ScenarioLabel, s.StartedAt, s.EndedAt,
                Scenario.ExpectedClass.GetValueOrDefault(s.ScenarioLabel),
                counts.Sum(c => c.Count),
                counts.ToDictionary(c => c.Class ?? "none", c => c.Count)));
        }
        return result;
    }

    static double? Round(double? v, int digits) => v is { } x ? Math.Round(x, digits) : null;

    static string? Truncate(string? s, int max) =>
        string.IsNullOrWhiteSpace(s) ? null : s.Length <= max ? s.Trim() : s[..max].Trim();
}
