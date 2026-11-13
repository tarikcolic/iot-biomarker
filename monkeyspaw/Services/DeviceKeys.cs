using System.Security.Cryptography;
using System.Text;
using Microsoft.EntityFrameworkCore;
using MonkeysPaw.Data;
using MonkeysPaw.Models;

namespace MonkeysPaw.Services;

public static class DeviceKeys
{
    public const string Header = "X-Device-Key";

    /// <summary>
    /// SHA-256 is enough here because keys are long random strings, not
    /// passwords; a slow hash would only add latency to every device POST.
    /// </summary>
    public static string Hash(string apiKey) =>
        Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(apiKey.Trim())));

    /// <summary>
    /// Makes sure every device listed under "Devices" in configuration exists.
    /// Devices are matched by patient label; changing the key in config rotates it.
    /// </summary>
    public static async Task SeedAsync(MonitorDbContext db, IEnumerable<SeedDeviceOptions> seeds, ILogger log)
    {
        foreach (var seed in seeds)
        {
            if (string.IsNullOrWhiteSpace(seed.PatientLabel) || string.IsNullOrWhiteSpace(seed.ApiKey)) continue;
            if (seed.ApiKey.Trim().Length < 16)
            {
                log.LogWarning("Device key for {Label} is shorter than 16 characters; skipped", seed.PatientLabel);
                continue;
            }

            var hash = Hash(seed.ApiKey);
            var device = await db.Devices.FirstOrDefaultAsync(d => d.PatientLabel == seed.PatientLabel);
            if (device is null)
            {
                db.Devices.Add(new Device { PatientLabel = seed.PatientLabel, ApiKeyHash = hash });
                log.LogInformation("Registered device {Label}", seed.PatientLabel);
            }
            else if (device.ApiKeyHash != hash)
            {
                device.ApiKeyHash = hash;
                log.LogInformation("Rotated API key for device {Label}", seed.PatientLabel);
            }
        }
        await db.SaveChangesAsync();
    }
}
