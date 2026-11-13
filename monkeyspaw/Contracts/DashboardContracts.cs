using MonkeysPaw.Models;

namespace MonkeysPaw.Contracts;

public record DeviceDto(
    int Id,
    string PatientLabel,
    string? Firmware,
    DateTime? LastSeen,
    bool Online,
    int? LastRssi,
    bool MonitoringPaused);

public record ClassificationDto(
    string Class,
    double Confidence,
    string Message,
    double? ZHr,
    double? ZRmssd,
    double? ZSkinTemp,
    double? ZMotion);

public record ReadingDto(
    long Id,
    int DeviceId,
    DateTime Timestamp,
    DateTime ReceivedAt,
    double? Hr,
    double? Rmssd,
    double? Spo2,
    double? SkinTempC,
    double? MotionRms,
    double Quality,
    string? LastError,
    ClassificationDto? Classification);

public record AlertDto(
    long Id,
    int DeviceId,
    long? ReadingId,
    string Type,
    string Severity,
    string Message,
    double? Value,
    DateTime CreatedAt,
    DateTime? AcknowledgedAt);

public record BaselineMetricDto(string Metric, double Mean, double StdDev, int SampleCount, DateTime UpdatedAt);

public record BaselineDto(bool Ready, int Required, int Samples, List<BaselineMetricDto> Metrics);

public record SessionDto(
    int Id,
    int DeviceId,
    string ScenarioLabel,
    DateTime StartedAt,
    DateTime? EndedAt,
    string? ExpectedClass,
    int Readings,
    Dictionary<string, int> ClassCounts);

/// <summary>Everything the dashboard needs on one poll.</summary>
public record LiveDto(
    DeviceDto Device,
    List<ReadingDto> Readings,
    List<AlertDto> OpenAlerts,
    BaselineDto Baseline,
    SessionDto? ActiveSession,
    DateTime ServerTime);

public record SetMonitoringRequest(bool Paused);

/// <summary>
/// Start a scenario now, or label a past period (StartedAt/EndedAt, at most 24 h back)
/// when someone forgot to press Start. The test script uses the latter for backfills.
/// </summary>
public record StartSessionRequest(string ScenarioLabel, DateTime? StartedAt = null, DateTime? EndedAt = null);

public static class DtoMapping
{
    public static DeviceDto ToDto(this Device d, DateTime now, int offlineAfterMinutes) => new(
        d.Id, d.PatientLabel, d.Firmware, d.LastSeen,
        d.LastSeen is { } seen && now - seen < TimeSpan.FromMinutes(offlineAfterMinutes),
        d.LastRssi, d.MonitoringPaused);

    public static ClassificationDto ToDto(this Classification c) =>
        new(c.Class, c.Confidence, c.Message, c.ZHr, c.ZRmssd, c.ZSkinTemp, c.ZMotion);

    public static ReadingDto ToDto(this Reading r) => new(
        r.Id, r.DeviceId, r.Timestamp, r.ReceivedAt, r.Hr, r.Rmssd, r.Spo2, r.SkinTempC,
        r.MotionRms, r.Quality, r.LastError, r.Classification?.ToDto());

    public static AlertDto ToDto(this Alert a) => new(
        a.Id, a.DeviceId, a.ReadingId, a.Type, a.Severity, a.Message, a.Value, a.CreatedAt, a.AcknowledgedAt);
}
