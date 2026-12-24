using Npgsql;

namespace MonkeysPaw.Services;

/// <summary>
/// Hosted Postgres providers (Supabase, Neon, Render, ...) hand out URLs such as
/// postgresql://user:pass@host:5432/postgres?sslmode=require. Npgsql wants
/// "Host=...;Username=...". Accept both.
/// </summary>
public static class PostgresUrl
{
    public static string ToConnectionString(string value)
    {
        if (!value.StartsWith("postgresql://", StringComparison.OrdinalIgnoreCase) &&
            !value.StartsWith("postgres://", StringComparison.OrdinalIgnoreCase))
            return value;

        var uri = new Uri(value);
        var userInfo = uri.UserInfo.Split(':', 2);
        var csb = new NpgsqlConnectionStringBuilder
        {
            Host = uri.Host,
            Port = uri.Port > 0 ? uri.Port : 5432,
            Username = Uri.UnescapeDataString(userInfo[0]),
            Password = userInfo.Length > 1 ? Uri.UnescapeDataString(userInfo[1]) : "",
            Database = uri.AbsolutePath.Trim('/') is { Length: > 0 } db ? db : "postgres",
            // Encrypted, as hosted databases require. Supabase signs its certificate
            // with its own CA, so the certificate itself is not verified (libpq "require").
            SslMode = SslMode.Require,
        };

        var query = System.Web.HttpUtility.ParseQueryString(uri.Query);
        var ssl = query["sslmode"] ?? query["ssl-mode"];
        if (ssl is not null && Enum.TryParse<SslMode>(ssl.Replace("-", ""), true, out var mode))
            csb.SslMode = mode;

        // Supabase's transaction pooler (port 6543) hands each query to whichever
        // server connection is free, so don't send a session reset on close.
        if (uri.Port == 6543) csb.NoResetOnClose = true;

        return csb.ConnectionString;
    }
}
