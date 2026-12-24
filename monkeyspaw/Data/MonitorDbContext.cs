using Microsoft.EntityFrameworkCore;
using Microsoft.EntityFrameworkCore.Storage.ValueConversion;
using MonkeysPaw.Models;

namespace MonkeysPaw.Data;

public class MonitorDbContext(DbContextOptions<MonitorDbContext> options) : DbContext(options)
{
    public DbSet<Device> Devices => Set<Device>();
    public DbSet<Reading> Readings => Set<Reading>();
    public DbSet<Baseline> Baselines => Set<Baseline>();
    public DbSet<Classification> Classifications => Set<Classification>();
    public DbSet<Alert> Alerts => Set<Alert>();
    public DbSet<MonitoringSession> Sessions => Set<MonitoringSession>();

    protected override void OnModelCreating(ModelBuilder b)
    {
        b.Entity<Device>().HasIndex(d => d.ApiKeyHash).IsUnique();

        b.Entity<Reading>(e =>
        {
            // One reading per device per second; also de-duplicates device retries.
            e.HasIndex(r => new { r.DeviceId, r.Timestamp }).IsUnique();
            e.HasOne(r => r.Classification).WithOne(c => c.Reading)
                .HasForeignKey<Classification>(c => c.ReadingId)
                .OnDelete(DeleteBehavior.Cascade);
        });

        b.Entity<Baseline>().HasKey(x => new { x.DeviceId, x.Metric });
        b.Entity<Baseline>().HasOne<Device>().WithMany().HasForeignKey(x => x.DeviceId);

        b.Entity<Alert>(e =>
        {
            e.HasIndex(a => new { a.DeviceId, a.CreatedAt });
            e.HasOne(a => a.Reading).WithMany().HasForeignKey(a => a.ReadingId)
                .OnDelete(DeleteBehavior.SetNull);
        });

        b.Entity<MonitoringSession>(e =>
        {
            e.ToTable("Sessions");
            e.HasIndex(s => new { s.DeviceId, s.StartedAt });
            e.HasOne<Device>().WithMany().HasForeignKey(s => s.DeviceId);
        });

        // Columns are Postgres "timestamp with time zone", and Npgsql refuses to
        // write a DateTime that is not Kind=Utc. The server writes UTC already, but a
        // time in a request body may arrive without a "Z" (Unspecified, taken as UTC)
        // or with an offset (Local): normalise both. Reading back marks Kind=Utc so
        // JSON keeps the trailing "Z".
        var utc = new ValueConverter<DateTime, DateTime>(
            v => ToUtc(v), v => DateTime.SpecifyKind(v, DateTimeKind.Utc));
        var utcNullable = new ValueConverter<DateTime?, DateTime?>(
            v => v.HasValue ? ToUtc(v.Value) : v, v => v.HasValue ? DateTime.SpecifyKind(v.Value, DateTimeKind.Utc) : v);

        foreach (var entity in b.Model.GetEntityTypes())
        foreach (var prop in entity.GetProperties())
        {
            if (prop.ClrType == typeof(DateTime)) prop.SetValueConverter(utc);
            else if (prop.ClrType == typeof(DateTime?)) prop.SetValueConverter(utcNullable);
        }
    }

    static DateTime ToUtc(DateTime v) => v.Kind switch
    {
        DateTimeKind.Utc => v,
        DateTimeKind.Local => v.ToUniversalTime(),
        _ => DateTime.SpecifyKind(v, DateTimeKind.Utc),
    };
}
