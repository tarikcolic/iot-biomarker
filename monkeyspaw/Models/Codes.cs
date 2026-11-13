namespace MonkeysPaw.Models;

// String codes are stored in the database and sent over JSON as-is, so the
// dashboard, the CSV export and the Python notebook all speak the same words.

public static class ReadingClass
{
    public const string LowQuality = "low_quality";            // Nizak kvalitet
    public const string PhysicalExertion = "physical_exertion"; // Fizički napor
    public const string HeatStress = "heat_stress";            // Toplotno opterećenje
    public const string Stress = "stress";                     // Stres
    public const string Rest = "rest";                         // Mirovanje
    public const string Unclassified = "unclassified";         // Neklasificirano

    public static readonly string[] All = [LowQuality, PhysicalExertion, HeatStress, Stress, Rest, Unclassified];
}

public static class AlertType
{
    public const string LowHr = "low_hr";
    public const string HighHrAtRest = "high_hr_at_rest";
    public const string LowSpo2 = "low_spo2";
    public const string SignalLost = "signal_lost";
    public const string DeviceOffline = "device_offline";
}

public static class AlertSeverity
{
    public const string Critical = "critical";
    public const string Warning = "warning";
}

public static class Scenario
{
    /// <summary>Readings in a "rest" session build the wearer's baseline.</summary>
    public const string Rest = "rest";
    public const string PacedBreathing = "paced_breathing";
    public const string MentalArithmetic = "mental_arithmetic";
    public const string Walking = "walking";
    public const string WarmRoom = "warm_room";
    public const string Other = "other";

    /// <summary>Scenario → class it should produce (section 11 of the document).</summary>
    public static readonly IReadOnlyDictionary<string, string?> ExpectedClass = new Dictionary<string, string?>
    {
        [Rest] = ReadingClass.Rest,
        [PacedBreathing] = ReadingClass.Rest,
        [MentalArithmetic] = ReadingClass.Stress,
        [Walking] = ReadingClass.PhysicalExertion,
        [WarmRoom] = ReadingClass.HeatStress,
        [Other] = null,
    };
}

public static class BaselineMetric
{
    public const string Hr = "hr";
    public const string Rmssd = "rmssd";
    public const string SkinTemp = "skin_temp";
    public const string Motion = "motion";

    public static readonly string[] All = [Hr, Rmssd, SkinTemp, Motion];
}
