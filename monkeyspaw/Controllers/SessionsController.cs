using Microsoft.AspNetCore.Mvc;
using MonkeysPaw.Data;
using MonkeysPaw.Services;

namespace MonkeysPaw.Controllers;

[ApiController]
[Route("api/sessions")]
public class SessionsController(MonitorDbContext db, LiveNotifier live, TimeProvider clock) : ControllerBase
{
    [HttpPost("{id:int}/end")]
    public async Task<IActionResult> End(int id)
    {
        var session = await db.Sessions.FindAsync(id);
        if (session is null) return NotFound();

        session.EndedAt ??= clock.GetUtcNow().UtcDateTime;
        await db.SaveChangesAsync();
        await live.SessionsChanged(session.DeviceId);
        return NoContent();
    }
}
