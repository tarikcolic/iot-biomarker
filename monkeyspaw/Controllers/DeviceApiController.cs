using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.Mvc.ModelBinding;
using Microsoft.Extensions.Options;
using MonkeysPaw.Contracts;
using MonkeysPaw.Services;

namespace MonkeysPaw.Controllers;

/// <summary>
/// The only endpoints the ESP32 talks to. Authenticated with the X-Device-Key header.
/// </summary>
[ApiController]
[Route("api/device")]
public class DeviceApiController(MonitorService monitor, IOptions<MonitoringOptions> options) : ControllerBase
{
    /// <summary>One 60 s reading, or up to 30 buffered ones after a Wi-Fi outage.</summary>
    [HttpPost("readings")]
    public async Task<ActionResult<DeviceResponse>> PostReadings(
        [FromHeader(Name = DeviceKeys.Header)] string? apiKey, DeviceReadingsRequest request)
    {
        var device = await monitor.AuthenticateAsync(apiKey);
        if (device is null) return Unauthorized();

        if (request.Readings.Count == 0)
            return ValidationProblem("readings must contain at least one reading");
        if (request.Readings.Count > options.Value.MaxBatchSize)
            return ValidationProblem($"at most {options.Value.MaxBatchSize} readings per request");

        return await monitor.IngestAsync(device, request);
    }

    /// <summary>Short "still here" call, sent every 60 s while monitoring is paused.</summary>
    [HttpPost("checkin")]
    public async Task<ActionResult<DeviceResponse>> Checkin(
        [FromHeader(Name = DeviceKeys.Header)] string? apiKey,
        [FromBody(EmptyBodyBehavior = EmptyBodyBehavior.Allow)] DeviceCheckinRequest? request)
    {
        var device = await monitor.AuthenticateAsync(apiKey);
        if (device is null) return Unauthorized();
        return await monitor.CheckinAsync(device, request ?? new DeviceCheckinRequest());
    }

    ActionResult ValidationProblem(string detail) =>
        Problem(detail: detail, statusCode: StatusCodes.Status400BadRequest, title: "Invalid reading batch");
}
