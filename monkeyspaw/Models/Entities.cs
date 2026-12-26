using System.ComponentModel.DataAnnotations;

namespace MonkeysPaw.Models;

// Tables follow section 8 of the project document. A few extra columns
// (ReceivedAt, LastRssi, z-scores, Alert.Value) make the dashboard and the
// offline Python validation easier.

public class Device
{
    public int Id { get; set; }

    [MaxLength(64)]
    public string PatientLabel { get; set; } = "";

    /// <summary>SHA-256 (hex) of the device API key. The plain key is never stored.</summary>
    [MaxLength(64)]
    public string ApiKeyHash { get; set; } = "";

    [MaxLength(32)]
    public string? Firmware { get; set; }

    public DateTime? LastSeen { get; set; }
    public int? LastRssi { get; set; }
    public bool MonitoringPaused { get; set; }

    /// <summary>Last press of "Send SOS" on the dashboard; the device blinks SOS on its LED.</summary>
    public DateTime? SosRequestedAt { get; set; }
}

public class Reading
{
    public long Id { get; set; }
    public int DeviceId { get; set; }
    public Device Device { get; set; } = null!;

    /// <summary>End of the 60 s measurement window (UTC).</summary>
    public DateTime Timestamp { get; set; }
    public DateTime ReceivedAt { get; set; }

    public double? Hr { get; set; }
    public double? Rmssd { get; set; }
    public double? Spo2 { get; set; }
    public double? SkinTempC { get; set; }
    public double? MotionRms { get; set; }
    public double Quality { get; set; }

    [MaxLength(64)]
    public string? LastError { get; set; }

    public Classification? Classification { get; set; }
}

public class Baseline
{
    public int DeviceId { get; set; }

    [MaxLength(16)]
    public string Metric { get; set; } = "";

    public double Mean { get; set; }
    public double StdDev { get; set; }
    public int SampleCount { get; set; }
    public DateTime UpdatedAt { get; set; }
}

public class Classification
{
    public long Id { get; set; }
    public long ReadingId { get; set; }
    public Reading Reading { get; set; } = null!;

    [MaxLength(24)]
    public string Class { get; set; } = "";

    public double Confidence { get; set; }

    [MaxLength(200)]
    public string Message { get; set; } = "";

    public double? ZHr { get; set; }
    public double? ZRmssd { get; set; }
    public double? ZSkinTemp { get; set; }
    public double? ZMotion { get; set; }

    public DateTime CreatedAt { get; set; }
}

public class Alert
{
    public long Id { get; set; }
    public int DeviceId { get; set; }
    public Device Device { get; set; } = null!;

    /// <summary>Reading that completed the rule. Null for "device offline".</summary>
    public long? ReadingId { get; set; }
    public Reading? Reading { get; set; }

    [MaxLength(24)]
    public string Type { get; set; } = "";

    [MaxLength(16)]
    public string Severity { get; set; } = "";

    [MaxLength(200)]
    public string Message { get; set; } = "";

    /// <summary>The value that tripped the rule (bpm, %, quality), for display.</summary>
    public double? Value { get; set; }

    public DateTime CreatedAt { get; set; }
    public DateTime? AcknowledgedAt { get; set; }
}

/// <summary>A labelled test scenario (table "Sessions" in the document).</summary>
public class MonitoringSession
{
    public int Id { get; set; }
    public int DeviceId { get; set; }

    [MaxLength(32)]
    public string ScenarioLabel { get; set; } = "";

    public DateTime StartedAt { get; set; }
    public DateTime? EndedAt { get; set; }
}
