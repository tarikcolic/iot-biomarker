using System.Globalization;
using MonkeysPaw.Models;

namespace MonkeysPaw.Services;

public record AlertRule(
    string Type,
    string Severity,
    int Count,
    Func<Reading, bool> Matches,
    Func<Reading, double?> Value,
    Func<Reading, string> Message);

/// <summary>
/// Reading-based alert rules from section 10.1. Each rule needs N consecutive
/// matching readings; the pulse and oxygen rules also need quality ≥ 0.8, so a
/// single bad window can never raise an alarm. "Device offline" is time-based
/// and lives in <see cref="MonitorService.CheckOfflineDevicesAsync"/>.
/// </summary>
public static class AlertRules
{
    public static List<AlertRule> Build(AlertOptions o, Func<Reading, bool> lowMotion)
    {
        static string N(double? v) => v?.ToString("0", CultureInfo.InvariantCulture) ?? "?";
        bool Good(Reading r) => r.Quality >= o.MinQuality;

        return
        [
            new(AlertType.LowHr, AlertSeverity.Critical, o.LowHrCount,
                r => Good(r) && r.Hr < o.LowHrBpm,
                r => r.Hr,
                r => $"Very low pulse: {N(r.Hr)} bpm in {o.LowHrCount} consecutive readings"),

            new(AlertType.HighHrAtRest, AlertSeverity.Critical, o.HighHrCount,
                r => Good(r) && r.Hr > o.HighHrBpm && lowMotion(r),
                r => r.Hr,
                r => $"Very high pulse at rest: {N(r.Hr)} bpm with little movement in {o.HighHrCount} consecutive readings"),

            new(AlertType.LowSpo2, AlertSeverity.Critical, o.LowSpo2Count,
                r => Good(r) && r.Spo2 < o.LowSpo2Percent,
                r => r.Spo2,
                r => $"Possible low oxygen: SpO2 {N(r.Spo2)} % in {o.LowSpo2Count} consecutive readings; check with a finger oximeter"),

            new(AlertType.SignalLost, AlertSeverity.Warning, o.SignalLostCount,
                r => r.Quality < o.SignalLostQuality,
                r => r.Quality,
                r => $"Pulse signal lost: quality below {o.SignalLostQuality.ToString(CultureInfo.InvariantCulture)} in {o.SignalLostCount} readings; sensor may have slipped off the finger"),
        ];
    }

    /// <summary>How many readings, newest first, match in a row.</summary>
    public static int Streak(IReadOnlyList<Reading> newestFirst, Func<Reading, bool> matches)
    {
        var n = 0;
        while (n < newestFirst.Count && matches(newestFirst[n])) n++;
        return n;
    }
}
