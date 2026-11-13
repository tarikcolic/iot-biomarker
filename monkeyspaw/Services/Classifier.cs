using System.Globalization;
using MonkeysPaw.Models;

namespace MonkeysPaw.Services;

public record ClassificationResult(
    string Class,
    double Confidence,
    string Message,
    double? ZHr,
    double? ZRmssd,
    double? ZSkinTemp,
    double? ZMotion);

/// <summary>
/// Rules from section 9 of the document. Each 60 s reading is compared with the
/// wearer's baseline through z-scores; rules are checked top to bottom and the
/// first one that holds wins.
/// </summary>
public static class Classifier
{
    public static ClassificationResult Classify(
        Reading r, IReadOnlyDictionary<string, Baseline> baselines, ClassificationOptions o)
    {
        var zHr = Z(r.Hr, baselines, BaselineMetric.Hr, o.MinStdHr);
        var zRmssd = Z(r.Rmssd, baselines, BaselineMetric.Rmssd, o.MinStdRmssd);
        var zTemp = Z(r.SkinTempC, baselines, BaselineMetric.SkinTemp, o.MinStdSkinTemp);
        var zMotion = Z(r.MotionRms, baselines, BaselineMetric.Motion, o.MinStdMotion);
        var t = o.ZThreshold;

        ClassificationResult Result(string cls, double margin) => new(
            cls, Confidence(r.Quality, margin), Explain(zHr, zRmssd, zTemp, zMotion), zHr, zRmssd, zTemp, zMotion);

        // 1. Low quality: the window is ignored.
        if (r.Quality < o.MinQuality)
            return new(ReadingClass.LowQuality, 1.0,
                $"Signal quality {F(r.Quality)} < {F(o.MinQuality)}, window ignored",
                zHr, zRmssd, zTemp, zMotion);

        // 2. Physical exertion: excluded from the stress estimate.
        if (zMotion > o.ExertionMotionZ)
            return Result(ReadingClass.PhysicalExertion, zMotion.Value - o.ExertionMotionZ);

        bool lowMotion = zMotion is { } m && m <= t;

        // 3. Heat stress: pulse and skin temperature up, little movement.
        if (zHr > t && zTemp > t && lowMotion)
            return Result(ReadingClass.HeatStress, Min(zHr!.Value - t, zTemp!.Value - t, t - zMotion!.Value));

        // 4. Stress: pulse up, RMSSD down, little movement, normal skin temperature.
        if (zHr > t && zRmssd < -t && lowMotion && zTemp is { } tz && Math.Abs(tz) <= t)
            return Result(ReadingClass.Stress,
                Min(zHr!.Value - t, -t - zRmssd!.Value, t - zMotion!.Value, t - Math.Abs(tz)));

        // 5. Rest: pulse, RMSSD and skin temperature all within ±1.
        if (zHr is { } h && zRmssd is { } rm && zTemp is { } tp &&
            Math.Abs(h) <= t && Math.Abs(rm) <= t && Math.Abs(tp) <= t)
            return Result(ReadingClass.Rest, Min(t - Math.Abs(h), t - Math.Abs(rm), t - Math.Abs(tp)));

        // 6. Everything else.
        return new(ReadingClass.Unclassified, 0, Explain(zHr, zRmssd, zTemp, zMotion), zHr, zRmssd, zTemp, zMotion);
    }

    public static double? Z(double? value, IReadOnlyDictionary<string, Baseline> baselines, string metric, double minStd)
    {
        if (value is null || !baselines.TryGetValue(metric, out var b) || b.SampleCount == 0) return null;
        return Math.Round((value.Value - b.Mean) / Math.Max(b.StdDev, minStd), 2);
    }

    /// <summary>
    /// Signal quality times how clearly the rule held. Margin is the smallest
    /// distance (in z units) by which any of the rule's conditions was met:
    /// 0 → 0.5, 0.5 → 0.88, 1 → 0.98.
    /// </summary>
    static double Confidence(double quality, double margin) =>
        Math.Round(Math.Clamp(quality, 0, 1) * (0.5 + 0.5 * Math.Tanh(2 * Math.Max(margin, 0))), 2);

    static double Min(params double[] values) => values.Min();

    static string Explain(double? zHr, double? zRmssd, double? zTemp, double? zMotion) =>
        $"HR {S(zHr)}, RMSSD {S(zRmssd)}, skin temp {S(zTemp)}, motion {S(zMotion)}";

    static string S(double? z) => z is { } v ? v.ToString("+0.0;-0.0;0.0", CultureInfo.InvariantCulture) + "σ" : "n/a";
    static string F(double v) => v.ToString("0.00", CultureInfo.InvariantCulture);
}
