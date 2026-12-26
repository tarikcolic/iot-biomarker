namespace MonkeysPaw.Contracts;

// Wire format between the ESP32 and the API. See docs/ESP32_CONNECTIVITY.md.

/// <summary>Body of POST /api/device/readings.</summary>
public class DeviceReadingsRequest
{
    /// <summary>Firmware version, e.g. "0.3.1".</summary>
    public string? Fw { get; set; }
    /// <summary>Wi-Fi signal strength in dBm.</summary>
    public int? Rssi { get; set; }
    /// <summary>One reading normally; up to 30 after a Wi-Fi outage (oldest first).</summary>
    public List<DeviceReading> Readings { get; set; } = [];
}

public class DeviceReading
{
    /// <summary>Unix time (seconds, UTC) at the end of the 60 s window. Preferred, needs NTP.</summary>
    public long? Ts { get; set; }
    /// <summary>Fallback when the clock is not synced: seconds between the end of
    /// the window and the moment this request is sent.</summary>
    public int? AgeS { get; set; }

    public double? Hr { get; set; }
    public double? Rmssd { get; set; }
    public double? Spo2 { get; set; }
    public double? SkinTempC { get; set; }
    public double? MotionRms { get; set; }
    /// <summary>0..1, share of beats with realistic intervals.</summary>
    public double Quality { get; set; }
    /// <summary>Code of the last unhandled error on the device, if any.</summary>
    public string? Error { get; set; }
}

/// <summary>Body of POST /api/device/checkin (sent every 60 s while paused).</summary>
public class DeviceCheckinRequest
{
    public string? Fw { get; set; }
    public int? Rssi { get; set; }
    public string? Error { get; set; }
}

/// <summary>
/// Every device call gets this back. The device obeys MonitoringPaused and blinks SOS
/// once for every new SosId (0 = no recent SOS).
/// </summary>
public record DeviceResponse(
    int Accepted,
    int Duplicates,
    int Rejected,
    bool MonitoringPaused,
    int IntervalS,
    long ServerTime,
    long SosId);
