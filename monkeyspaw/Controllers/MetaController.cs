using Microsoft.AspNetCore.Mvc;
using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Options;
using MonkeysPaw.Data;
using MonkeysPaw.Models;

namespace MonkeysPaw.Controllers;

[ApiController]
[Route("api")]
public class MetaController(
    IOptions<MonitoringOptions> monitoring,
    IOptions<ClassificationOptions> classification,
    IOptions<AlertOptions> alerts,
    IConfiguration config) : ControllerBase
{
    /// <summary>Thresholds and lists the dashboard draws (alert lines, scenario picker, ...).</summary>
    [HttpGet("config")]
    public object Config() => new
    {
        monitoring = monitoring.Value,
        classification = classification.Value,
        alerts = alerts.Value,
        classes = ReadingClass.All,
        scenarios = Scenario.ExpectedClass.Select(kv => new { code = kv.Key, expectedClass = kv.Value }),
        signalR = config.GetValue("Realtime:SignalR", true),
    };

    [HttpGet("health")]
    public async Task<IActionResult> Health([FromServices] MonitorDbContext db)
    {
        var dbOk = await db.Database.CanConnectAsync();
        return dbOk ? Ok(new { status = "ok" }) : StatusCode(503, new { status = "database unreachable" });
    }
}
