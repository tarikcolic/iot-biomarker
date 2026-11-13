namespace MonkeysPaw;

// Bound from appsettings.json. Every threshold here is a demo value from the
// project document (sections 9 and 10.1), not a clinically validated one.

public class MonitoringOptions
{
    public int ReadingIntervalSeconds { get; set; } = 60;
    public int OfflineAfterMinutes { get; set; } = 3;
    public int BaselineSampleCount { get; set; } = 15;
    public int MaxBatchSize { get; set; } = 30;
    /// <summary>Reject device timestamps further in the future than this.</summary>
    public int MaxClockSkewMinutes { get; set; } = 5;
    /// <summary>Buffered readings older than this are dropped.</summary>
    public int MaxReadingAgeHours { get; set; } = 24;
}

public class ClassificationOptions
{
    public double MinQuality { get; set; } = 0.8;
    /// <summary>|z| above this counts as "raised"/"lowered"; within it counts as normal.</summary>
    public double ZThreshold { get; set; } = 1.0;
    /// <summary>z(motion) above this means physical exertion.</summary>
    public double ExertionMotionZ { get; set; } = 2.0;
    /// <summary>Floors for the baseline standard deviation, so a very still
    /// baseline does not blow z-scores up.</summary>
    public double MinStdHr { get; set; } = 2.0;
    public double MinStdRmssd { get; set; } = 5.0;
    public double MinStdSkinTemp { get; set; } = 0.2;
    public double MinStdMotion { get; set; } = 0.02;
}

public class AlertOptions
{
    public double MinQuality { get; set; } = 0.8;
    public double LowHrBpm { get; set; } = 40;
    public int LowHrCount { get; set; } = 2;
    public double HighHrBpm { get; set; } = 140;
    public int HighHrCount { get; set; } = 2;
    public double LowSpo2Percent { get; set; } = 90;
    public int LowSpo2Count { get; set; } = 3;
    public double SignalLostQuality { get; set; } = 0.3;
    public int SignalLostCount { get; set; } = 2;
    /// <summary>"Little movement" before a baseline exists (g, gravity removed).</summary>
    public double LowMotionRmsG { get; set; } = 0.05;
}

public class SeedDeviceOptions
{
    public string PatientLabel { get; set; } = "";
    public string ApiKey { get; set; } = "";
}
