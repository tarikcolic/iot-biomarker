using MySqlConnector;

namespace MonkeysPaw.Services;

/// <summary>
/// Hosted MySQL providers (Aiven, Railway, ...) hand out URLs such as
/// mysql://user:pass@host:port/db?ssl-mode=REQUIRED. MySqlConnector wants
/// "Server=...;User ID=...". Accept both.
/// </summary>
public static class MySqlUrl
{
    public static string ToConnectionString(string value)
    {
        if (!value.StartsWith("mysql://", StringComparison.OrdinalIgnoreCase)) return value;

        var uri = new Uri(value);
        var userInfo = uri.UserInfo.Split(':', 2);
        var csb = new MySqlConnectionStringBuilder
        {
            Server = uri.Host,
            Port = uri.Port > 0 ? (uint)uri.Port : 3306,
            UserID = Uri.UnescapeDataString(userInfo[0]),
            Password = userInfo.Length > 1 ? Uri.UnescapeDataString(userInfo[1]) : "",
            Database = uri.AbsolutePath.Trim('/'),
            SslMode = MySqlSslMode.Required,
        };

        var query = System.Web.HttpUtility.ParseQueryString(uri.Query);
        var ssl = query["ssl-mode"] ?? query["sslmode"];
        if (ssl is not null && Enum.TryParse<MySqlSslMode>(ssl.Replace("_", "").Replace("-", ""), true, out var mode))
            csb.SslMode = mode;

        return csb.ConnectionString;
    }
}
