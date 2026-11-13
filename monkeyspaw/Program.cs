using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.FileProviders;
using MonkeysPaw;
using MonkeysPaw.Data;
using MonkeysPaw.Hubs;
using MonkeysPaw.Services;

var builder = WebApplication.CreateBuilder(args);

// Container hosts (Vercel, Render, Railway) say which port to listen on via PORT.
// Binding 0.0.0.0 matters: localhost inside a container is unreachable from outside.
if (Environment.GetEnvironmentVariable("PORT") is { Length: > 0 } port)
    builder.WebHost.UseUrls($"http://0.0.0.0:{port}");

builder.Services.Configure<MonitoringOptions>(builder.Configuration.GetSection("Monitoring"));
builder.Services.Configure<ClassificationOptions>(builder.Configuration.GetSection("Classification"));
builder.Services.Configure<AlertOptions>(builder.Configuration.GetSection("Alerts"));

var connectionString = builder.Configuration.GetConnectionString("MonitorDb");
if (string.IsNullOrWhiteSpace(connectionString)) connectionString = builder.Configuration["DATABASE_URL"];
if (string.IsNullOrWhiteSpace(connectionString))
    throw new InvalidOperationException("Set ConnectionStrings__MonitorDb (or DATABASE_URL) to a MySQL connection string.");

// A fixed server version avoids a round trip to the database on every cold start
// (and lets `dotnet ef migrations add` run without a database).
builder.Services.AddDbContext<MonitorDbContext>(o => o.UseMySql(
    MySqlUrl.ToConnectionString(connectionString),
    new MySqlServerVersion(new Version(8, 0, 36)),
    mysql => mysql.EnableRetryOnFailure(3)));

builder.Services.AddSingleton(TimeProvider.System);
builder.Services.AddSingleton<LiveNotifier>();
builder.Services.AddScoped<MonitorService>();
builder.Services.AddControllers();
builder.Services.AddSignalR();
builder.Services.AddOpenApi();

// Only needed when the dashboard is served from a different origin than the API.
var allowedOrigins = builder.Configuration.GetSection("Cors:AllowedOrigins").Get<string[]>() ?? [];
if (allowedOrigins.Length > 0)
    builder.Services.AddCors(o => o.AddDefaultPolicy(p => p
        .WithOrigins(allowedOrigins).SetIsOriginAllowedToAllowWildcardSubdomains()
        .AllowAnyHeader().AllowAnyMethod()));

var app = builder.Build();

await InitializeDatabaseAsync(app);

if (app.Environment.IsDevelopment())
    app.MapOpenApi();

// Locally the API also serves the dashboard (../dashboard), so `dotnet run` is
// all you need. In production the dashboard is its own Vercel service.
if (app.Configuration["Dashboard:StaticPath"] is { Length: > 0 } dashboardPath)
{
    var fullPath = Path.GetFullPath(Path.Combine(app.Environment.ContentRootPath, dashboardPath));
    if (Directory.Exists(fullPath))
    {
        var files = new PhysicalFileProvider(fullPath);
        app.UseDefaultFiles(new DefaultFilesOptions { FileProvider = files });
        app.UseStaticFiles(new StaticFileOptions { FileProvider = files });
    }
}

if (allowedOrigins.Length > 0) app.UseCors();

app.MapControllers();
if (app.Configuration.GetValue("Realtime:SignalR", true))
    app.MapHub<MonitorHub>("/hubs/monitor");

app.Run();

static async Task InitializeDatabaseAsync(WebApplication app)
{
    using var scope = app.Services.CreateScope();
    var db = scope.ServiceProvider.GetRequiredService<MonitorDbContext>();
    var log = scope.ServiceProvider.GetRequiredService<ILogger<Program>>();
    try
    {
        if (app.Configuration.GetValue("Database:MigrateOnStartup", true))
            await db.Database.MigrateAsync();

        var seeds = app.Configuration.GetSection("Devices").Get<List<SeedDeviceOptions>>() ?? [];
        await DeviceKeys.SeedAsync(db, seeds, log);
    }
    catch (Exception ex)
    {
        // Keep serving: /api/health reports the problem instead of a crash loop.
        log.LogError(ex, "Database initialization failed");
    }
}
