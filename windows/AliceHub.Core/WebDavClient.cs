using System.Net;
using System.Net.Http.Headers;
using System.Text;
using System.Xml;
using System.Xml.Linq;

namespace AliceHub.Core;

public sealed record WebDavEndpoint(
    string Server,
    string User,
    string Password,
    string RemotePath,
    SyncProtocol Protocol = SyncProtocol.WebDav,
    string SmbDomain = "",
    string SshPrivateKey = "",
    bool TlsInsecure = false)
{
    public const string DefaultRemotePath = "/AliceHub/Saves";
}

internal sealed record WebDavEntry(string Name, bool Directory, long? Size, EntityTagHeaderValue? ETag, string? LastModified = null);

internal sealed record WebDavUploadResult(bool Succeeded, string? ETag = null, string? LastModified = null);

internal sealed class WebDavClient : IRemoteSaveTransport
{
    private static readonly XNamespace Dav = "DAV:";
    private static readonly HttpMethod PropFind = new("PROPFIND");
    private const int MaxListingBytes = 8 * 1024 * 1024;
    internal const int MaxFileBytes = 64 * 1024 * 1024;
    private readonly HttpClient http;
    private readonly Uri endpoint;
    public string Root { get; }
    public string StateScope { get; }
    public bool RequiresStrongEtagForUpdate => true;

    public WebDavClient(WebDavEndpoint config)
    {
        if (!TryParseEndpoint(config, out var normalizedEndpoint, out string root, out string stateScope))
            throw new ArgumentException("Enter an HTTP or HTTPS WebDAV URL without credentials, query, or fragment.");
        if (root.Length != 0)
            ValidatePath(root);
        endpoint = normalizedEndpoint;
        Root = root;
        StateScope = stateScope;
        http = new HttpClient(new HttpClientHandler
        {
            AllowAutoRedirect = false,
            Credentials = config.User.Length == 0 && config.Password.Length == 0
                ? null : new NetworkCredential(config.User.Trim(), config.Password),
        });
    }

    internal static bool TryComputeStateScope(WebDavEndpoint config, out string stateScope) =>
        RemoteSaveTransportFactory.TryComputeStateScope(config, out stateScope);

    private static bool TryParseEndpoint(WebDavEndpoint? config, out Uri normalizedEndpoint, out string root, out string stateScope)
    {
        normalizedEndpoint = null!;
        root = "";
        stateScope = "";
        if (config is null || string.IsNullOrWhiteSpace(config.Server))
            return false;
        if (!Uri.TryCreate(config.Server.Trim(), UriKind.Absolute, out var uri) ||
            uri.Scheme is not ("https" or "http") || uri.UserInfo.Length != 0 ||
            uri.Query.Length != 0 || uri.Fragment.Length != 0)
            return false;
        normalizedEndpoint = new Uri(uri.AbsoluteUri.TrimEnd('/') + "/");
        root = string.Join('/', (string.IsNullOrWhiteSpace(config.RemotePath)
            ? WebDavEndpoint.DefaultRemotePath : config.RemotePath.Trim())
            .Split('/', StringSplitOptions.RemoveEmptyEntries));
        stateScope = $"{normalizedEndpoint.AbsoluteUri}\n{config.User.Trim()}\n{root}";
        return true;
    }

    internal static bool SafeSegment(string name) =>
        name.Length > 0 && !name.EndsWith('.') && !name.EndsWith(' ') &&
        name.All(c => !char.IsControl(c) && "<>:\"/\\|?*".IndexOf(c) < 0) &&
        !IsDeviceName(name.Split('.')[0].TrimEnd());

    private static bool IsDeviceName(string name)
    {
        string upper = name.ToUpperInvariant();
        return upper is "CON" or "PRN" or "AUX" or "NUL" or "CONIN$" or "CONOUT$" ||
            upper.Length == 4 && (upper.StartsWith("COM") || upper.StartsWith("LPT")) &&
            "123456789¹²³".Contains(upper[3]);
    }

    private static void ValidatePath(string path)
    {
        if (!path.Split('/').All(SafeSegment))
            throw new IOException("Invalid WebDAV path.");
    }

    private Uri Address(string path, bool directory = false)
    {
        if (path.Length == 0)
            return endpoint;
        ValidatePath(path);
        return new Uri(endpoint, string.Join('/', path.Split('/').Select(Uri.EscapeDataString)) +
            (directory ? "/" : ""));
    }

    public async Task<IReadOnlyList<WebDavEntry>?> ListAsync(string path, CancellationToken ct)
    {
        Uri address = Address(path, directory: true);
        using var request = new HttpRequestMessage(PropFind, address);
        request.Headers.Add("Depth", "1");
        request.Content = new StringContent(
            "<propfind xmlns=\"DAV:\"><prop><resourcetype/><getcontentlength/><getetag/><getlastmodified/></prop></propfind>",
            Encoding.UTF8, "application/xml");
        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct);
        if (response.StatusCode == HttpStatusCode.NotFound)
            return null;
        response.EnsureSuccessStatusCode();
        if ((int)response.StatusCode != 207)
            throw new IOException("Expected a WebDAV multistatus response.");
        byte[] bytes = await ReadBoundedAsync(response.Content, MaxListingBytes, null, ct);
        using var reader = XmlReader.Create(new MemoryStream(bytes),
            new XmlReaderSettings { DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null });
        XElement? root = XDocument.Load(reader).Root;
        if (root?.Name != Dav + "multistatus")
            throw new IOException("Invalid WebDAV multistatus response.");

        var list = new List<WebDavEntry>();
        string prefix = Uri.UnescapeDataString(address.AbsolutePath);
        bool listedCollection = false;
        foreach (var item in root.Elements(Dav + "response"))
        {
            string? href = (string?)item.Element(Dav + "href");
            if (href is null || !Uri.TryCreate(address, href, out var child) ||
                child.Scheme != address.Scheme || child.Authority != address.Authority)
                continue;
            string decoded = Uri.UnescapeDataString(child.AbsolutePath);
            var props = item.Elements(Dav + "propstat")
                .Where(p => ((string?)p.Element(Dav + "status"))?.Split(' ').ElementAtOrDefault(1) == "200")
                .SelectMany(p => p.Elements(Dav + "prop").Elements()).ToList();
            bool directory = props.Any(p => p.Name == Dav + "resourcetype" && p.Element(Dav + "collection") != null);
            if (decoded.TrimEnd('/') == prefix.TrimEnd('/'))
            {
                listedCollection |= directory;
                continue;
            }
            if (!decoded.StartsWith(prefix, StringComparison.Ordinal))
                continue;
            string name = decoded[prefix.Length..].TrimEnd('/');
            if (!SafeSegment(name) || WebDavSaveSync.Ignore(name))
                continue;
            if (props.Count == 0)
                throw new IOException("WebDAV could not read the properties of a save file.");
            long? size = long.TryParse((string?)props.FirstOrDefault(p => p.Name == Dav + "getcontentlength"),
                out long n) && n >= 0 ? n : null;
            EntityTagHeaderValue.TryParse((string?)props.FirstOrDefault(p => p.Name == Dav + "getetag"), out var etag);
            string? lastModified = ((string?)props.FirstOrDefault(p => p.Name == Dav + "getlastmodified"))?.Trim();
            if (string.IsNullOrEmpty(lastModified))
                lastModified = null;
            list.Add(new WebDavEntry(name, directory, size, etag?.Tag == "*" ? null : etag, lastModified));
        }
        if (!listedCollection)
            throw new IOException("WebDAV did not list the requested collection.");
        return list;
    }

    public async Task EnsureAsync(string path, CancellationToken ct)
    {
        string current = "";
        foreach (string segment in path.Split('/', StringSplitOptions.RemoveEmptyEntries))
        {
            current = current.Length == 0 ? segment : current + "/" + segment;
            using var request = new HttpRequestMessage(new HttpMethod("MKCOL"), Address(current, true));
            using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct);
            if (response.StatusCode is HttpStatusCode.MethodNotAllowed or HttpStatusCode.Conflict or HttpStatusCode.BadRequest &&
                await ListAsync(current, ct) is not null)
                continue;
            response.EnsureSuccessStatusCode();
        }
    }

    public async Task<byte[]> DownloadAsync(string path, WebDavEntry entry, CancellationToken ct)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, Address(path));
        if (entry.ETag is { IsWeak: false } tag)
            request.Headers.IfMatch.Add(tag);
        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct);
        response.EnsureSuccessStatusCode();
        if (response.StatusCode != HttpStatusCode.OK || response.Content.Headers.ContentRange is not null ||
            response.Content.Headers.ContentEncoding.Count != 0 ||
            (entry.ETag is not null && response.Headers.ETag is not null && !entry.ETag.Equals(response.Headers.ETag)))
            throw new IOException("Remote save changed during download.");
        return await ReadBoundedAsync(response.Content, MaxFileBytes, entry.Size, ct);
    }

    public async Task<WebDavUploadResult> UploadAsync(string path, byte[] bytes, EntityTagHeaderValue? etag,
        CancellationToken ct, bool forceOverwrite = false)
    {
        if (bytes.Length > MaxFileBytes)
            throw new IOException("The save exceeds the WebDAV size limit.");
        int slash = path.LastIndexOf('/');
        string parent = slash < 0 ? "" : path[..slash];
        await EnsureAsync(parent, ct);
        Uri target = Address(path);
        Uri stage = Address((parent.Length == 0 ? "" : parent + "/") + $".alicehub-{Guid.NewGuid():N}.part");
        try
        {
            using var put = new HttpRequestMessage(HttpMethod.Put, stage) { Content = new ByteArrayContent(bytes) };
            put.Headers.IfNoneMatch.Add(EntityTagHeaderValue.Any);
            using (var response = await http.SendAsync(put, HttpCompletionOption.ResponseHeadersRead, ct))
                response.EnsureSuccessStatusCode();

            using var move = new HttpRequestMessage(new HttpMethod("MOVE"), stage);
            move.Headers.Add("Destination", target.AbsoluteUri);
            move.Headers.Add("Overwrite", forceOverwrite || etag is not null ? "T" : "F");
            if (!forceOverwrite && etag is not null)
                move.Headers.TryAddWithoutValidation("If", $"<{target.AbsoluteUri}> ([{etag}])");
            using var moved = await http.SendAsync(move, HttpCompletionOption.ResponseHeadersRead, ct);
            if (!forceOverwrite && moved.StatusCode is HttpStatusCode.PreconditionFailed or HttpStatusCode.Conflict)
                return new(false);
            moved.EnsureSuccessStatusCode();
            string? resultEtag = moved.Headers.ETag is { IsWeak: false } tag && tag.Tag != "*"
                ? tag.ToString() : null;
            string? resultLastModified = null;
            if (moved.Content.Headers.TryGetValues("Last-Modified", out var contentLm))
                resultLastModified = contentLm.FirstOrDefault()?.Trim();
            else if (moved.Headers.TryGetValues("Last-Modified", out var headerLm))
                resultLastModified = headerLm.FirstOrDefault()?.Trim();
            if (string.IsNullOrEmpty(resultLastModified))
                resultLastModified = null;
            return new(true, resultEtag, resultLastModified);
        }
        finally
        {
            try
            {
                using var cleanup = new CancellationTokenSource(TimeSpan.FromSeconds(3));
                using var request = new HttpRequestMessage(HttpMethod.Delete, stage);
                using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cleanup.Token);
            }
            catch (Exception ex) when (ex is HttpRequestException or OperationCanceledException) { }
        }
    }

    private static async Task<byte[]> ReadBoundedAsync(HttpContent content, int limit, long? expected, CancellationToken ct)
    {
        long? contentLength = content.Headers.ContentLength;
        if (contentLength > limit || expected > limit ||
            (expected is not null && contentLength is not null && expected != contentLength))
            throw new IOException("Invalid WebDAV response length.");
        await using var stream = await content.ReadAsStreamAsync(ct);
        using var data = new MemoryStream();
        byte[] buffer = new byte[65536];
        int count;
        while ((count = await stream.ReadAsync(buffer, ct)) != 0)
        {
            if (data.Length + count > limit)
                throw new IOException("WebDAV response exceeded the size limit.");
            data.Write(buffer, 0, count);
        }
        if ((expected ?? contentLength) is long length && length != data.Length)
            throw new IOException("Incomplete WebDAV response.");
        return data.ToArray();
    }

    public void Dispose() => http.Dispose();
}
