namespace AliceHub.Core;

public enum SyncProtocol
{
    WebDav = 0,
    Smb = 1,
    Sftp = 2,
    Ftp = 3,
    Nfs = 4,
}

public static class SyncProtocolInfo
{
    public static IReadOnlyList<SyncProtocol> PickerOrder { get; } =
    [
        SyncProtocol.Smb,
        SyncProtocol.Sftp,
        SyncProtocol.WebDav,
        SyncProtocol.Ftp,
        SyncProtocol.Nfs,
    ];

    public static string ToWireName(SyncProtocol protocol) => protocol switch
    {
        SyncProtocol.Smb => "smb",
        SyncProtocol.Sftp => "sftp",
        SyncProtocol.Ftp => "ftp",
        SyncProtocol.Nfs => "nfs",
        _ => "webdav",
    };

    public static SyncProtocol FromWireName(string? name)
    {
        if (string.IsNullOrWhiteSpace(name))
            return SyncProtocol.WebDav;
        return name.Trim().ToLowerInvariant() switch
        {
            "smb" or "smb2" or "smb3" => SyncProtocol.Smb,
            "sftp" or "ssh" => SyncProtocol.Sftp,
            "ftp" or "ftps" or "ftpes" => SyncProtocol.Ftp,
            "nfs" or "nfs3" or "nfs4" => SyncProtocol.Nfs,
            _ => SyncProtocol.WebDav,
        };
    }

    public static SyncProtocol DetectFromUrl(string? url)
    {
        if (string.IsNullOrWhiteSpace(url))
            return SyncProtocol.WebDav;
        string trimmed = url.Trim();
        if (trimmed.StartsWith("smb://", StringComparison.OrdinalIgnoreCase))
            return SyncProtocol.Smb;
        if (trimmed.StartsWith("sftp://", StringComparison.OrdinalIgnoreCase))
            return SyncProtocol.Sftp;
        if (trimmed.StartsWith("ftp://", StringComparison.OrdinalIgnoreCase) ||
            trimmed.StartsWith("ftps://", StringComparison.OrdinalIgnoreCase) ||
            trimmed.StartsWith("ftpes://", StringComparison.OrdinalIgnoreCase))
            return SyncProtocol.Ftp;
        if (trimmed.StartsWith("nfs://", StringComparison.OrdinalIgnoreCase))
            return SyncProtocol.Nfs;
        return SyncProtocol.WebDav;
    }

    public static string DisplayName(SyncProtocol protocol) => protocol switch
    {
        SyncProtocol.Smb => "SMB",
        SyncProtocol.Sftp => "SFTP",
        SyncProtocol.Ftp => "FTP",
        SyncProtocol.Nfs => "NFS",
        _ => "WebDAV",
    };

    public static string PlaceholderUrl(SyncProtocol protocol) => protocol switch
    {
        SyncProtocol.Smb => "smb://192.168.1.10/Share",
        SyncProtocol.Sftp => "sftp://192.168.1.10",
        SyncProtocol.Ftp => "ftp://192.168.1.10  (ftpes:// / ftps://)",
        SyncProtocol.Nfs => "nfs://192.168.1.10/export/saves",
        _ => "https://dav.example.com/dav",
    };

    public static string Description(string lang, SyncProtocol protocol) => protocol switch
    {
        SyncProtocol.Smb => Strings.T(lang,
            "Windows 共享、Mac 文件共享、Samba 与大多数 NAS。",
            "Windows shares, Mac File Sharing, Samba and most NAS drives.",
            "Windows 共有、Mac ファイル共有、Samba、多くの NAS に対応。"),
        SyncProtocol.Sftp => Strings.T(lang,
            "SSH 文件传输：Linux 服务器、NAS 与开启远程登录的 Mac。",
            "SSH file transfer: Linux servers, NAS, Macs with Remote Login.",
            "SSH ファイル転送：Linux サーバー、NAS、リモートログイン有効の Mac。"),
        SyncProtocol.Ftp => Strings.T(lang,
            "FTP / FTPS 服务器、NAS 设备与虚拟主机。",
            "FTP and FTPS servers, NAS devices and web hosts.",
            "FTP・FTPS サーバー、NAS 機器、Web ホストに対応。"),
        SyncProtocol.Nfs => Strings.T(lang,
            "Linux、NAS 与 Unix 服务器的 NFS 网络文件系统共享。",
            "Network File System exports on Linux, NAS and Unix servers.",
            "Linux・NAS・Unix サーバーの NFS エクスポートに対応。"),
        _ => Strings.T(lang,
            "群晖、威联通、坚果云与其他 WebDAV 服务器。",
            "Synology, QNAP and other WebDAV servers.",
            "Synology、QNAP などの WebDAV サーバーに対応。"),
    };

    public static bool TryNormalizeEndpoint(WebDavEndpoint? config, out string normalizedServer,
        out string root, out string stateScope)
    {
        normalizedServer = "";
        root = "";
        stateScope = "";
        if (config is null || string.IsNullOrWhiteSpace(config.Server))
            return false;

        string rawRemote = string.IsNullOrWhiteSpace(config.RemotePath)
            ? WebDavEndpoint.DefaultRemotePath
            : config.RemotePath.Trim().Replace('\\', '/');
        string[] rootParts = rawRemote.Split('/', StringSplitOptions.RemoveEmptyEntries);
        if (!rootParts.All(WebDavClient.SafeSegment))
            return false;
        root = string.Join('/', rootParts);

        string trimmedServer = config.Server.Trim();
        if (config.Protocol == SyncProtocol.WebDav)
        {
            if (!Uri.TryCreate(trimmedServer, UriKind.Absolute, out var uri) ||
                uri.Scheme is not ("https" or "http") || uri.UserInfo.Length != 0 ||
                uri.Query.Length != 0 || uri.Fragment.Length != 0)
                return false;
            normalizedServer = uri.AbsoluteUri.TrimEnd('/') + "/";
            stateScope = $"{normalizedServer}\n{config.User.Trim()}\n{root}";
            return true;
        }

        if (!TryNormalizeNativeUrl(config.Protocol, trimmedServer, out normalizedServer))
            return false;

        stateScope = $"{ToWireName(config.Protocol)}\n{normalizedServer}\n{config.User.Trim()}\n{root}";
        return true;
    }

    public static bool TryNormalizeNativeUrl(SyncProtocol protocol, string? raw, out string normalized)
    {
        normalized = "";
        if (protocol == SyncProtocol.WebDav || string.IsNullOrWhiteSpace(raw))
            return false;

        string trimmed = raw.Trim();
        if (trimmed.Any(c => c < 0x20 || c is '?' or '#'))
            return false;

        string scheme;
        string rest;
        int sepIdx = trimmed.IndexOf("://", StringComparison.Ordinal);
        if (sepIdx >= 0)
        {
            if (sepIdx == 0)
                return false;
            scheme = trimmed[..sepIdx].ToLowerInvariant();
            if (!SchemeMatchesProtocol(protocol, scheme))
                return false;
            rest = trimmed[(sepIdx + 3)..];
        }
        else
        {
            scheme = DefaultScheme(protocol);
            rest = trimmed;
        }

        int slashIdx = rest.IndexOf('/');
        string authority = slashIdx >= 0 ? rest[..slashIdx] : rest;
        string rawPath = slashIdx >= 0 ? rest[slashIdx..] : "";
        if (authority.Length == 0 || authority.Contains('@'))
            return false;

        string host;
        int? explicitPort = null;
        if (authority[0] == '[')
        {
            int rb = authority.IndexOf(']');
            if (rb <= 1)
                return false;
            host = authority[1..rb];
            string after = authority[(rb + 1)..];
            if (after.Length > 0)
            {
                if (after[0] != ':' || after.Length == 1 || !TryParsePort(after[1..], out int port))
                    return false;
                explicitPort = port;
            }
        }
        else
        {
            int colon = authority.IndexOf(':');
            if (colon >= 0)
            {
                if (authority.IndexOf(':', colon + 1) >= 0)
                    return false;
                host = authority[..colon];
                if (!TryParsePort(authority[(colon + 1)..], out int port))
                    return false;
                explicitPort = port;
            }
            else
            {
                host = authority;
            }
        }

        if (host.Length == 0 || host.Any(c => c <= 0x20 || c is '/' or '\\'))
            return false;

        string[] pathSegs = rawPath.Replace('\\', '/').Split('/', StringSplitOptions.RemoveEmptyEntries);
        foreach (string seg in pathSegs)
        {
            if (seg is "." or ".." || seg.Any(c => c < 0x20 || c is '/' or '\\'))
                return false;
        }

        string normalizedPath;
        if (protocol == SyncProtocol.Smb)
        {
            if (pathSegs.Length == 0)
                return false;
            normalizedPath = "/" + pathSegs[0];
        }
        else if (protocol == SyncProtocol.Nfs)
        {
            if (pathSegs.Length == 0)
                return false;
            normalizedPath = "/" + string.Join('/', pathSegs);
        }
        else
        {
            normalizedPath = pathSegs.Length == 0 ? "" : "/" + string.Join('/', pathSegs);
        }

        bool isIpv6 = host.Contains(':');
        string hostFormatted = explicitPort is int p
            ? (isIpv6 ? $"[{host}]:{p}" : $"{host}:{p}")
            : (isIpv6 ? $"[{host}]" : host);
        normalized = $"{scheme}://{hostFormatted}{normalizedPath}";
        return true;
    }

    private static bool TryParsePort(string text, out int port)
    {
        port = 0;
        return text.Length > 0 && text.All(char.IsAsciiDigit) &&
            int.TryParse(text, out port) && port is >= 1 and <= 65535;
    }

    private static string DefaultScheme(SyncProtocol protocol) => protocol switch
    {
        SyncProtocol.Smb => "smb",
        SyncProtocol.Sftp => "sftp",
        SyncProtocol.Ftp => "ftp",
        SyncProtocol.Nfs => "nfs",
        _ => "https",
    };

    private static bool SchemeMatchesProtocol(SyncProtocol protocol, string scheme) => protocol switch
    {
        SyncProtocol.Smb => scheme == "smb",
        SyncProtocol.Sftp => scheme == "sftp",
        SyncProtocol.Ftp => scheme is "ftp" or "ftpes" or "ftps",
        SyncProtocol.Nfs => scheme == "nfs",
        SyncProtocol.WebDav => scheme is "http" or "https",
        _ => false,
    };
}
