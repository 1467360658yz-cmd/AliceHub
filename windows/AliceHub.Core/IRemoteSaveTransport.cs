using System.Net.Http.Headers;

namespace AliceHub.Core;

internal interface IRemoteSaveTransport : IDisposable
{
    string Root { get; }
    string StateScope { get; }
    bool RequiresStrongEtagForUpdate { get; }

    Task<IReadOnlyList<WebDavEntry>?> ListAsync(string path, CancellationToken ct);
    Task EnsureAsync(string path, CancellationToken ct);
    Task<byte[]> DownloadAsync(string path, WebDavEntry entry, CancellationToken ct);
    Task<WebDavUploadResult> UploadAsync(string path, byte[] bytes, EntityTagHeaderValue? etag,
        CancellationToken ct, bool forceOverwrite = false);
}

internal static class RemoteSaveTransportFactory
{
    internal static IRemoteSaveTransport Create(WebDavEndpoint endpoint) =>
        endpoint.Protocol == SyncProtocol.WebDav
            ? new WebDavClient(endpoint)
            : new NativeSyncTransport(endpoint);

    internal static bool TryComputeStateScope(WebDavEndpoint endpoint, out string stateScope) =>
        SyncProtocolInfo.TryNormalizeEndpoint(endpoint, out _, out _, out stateScope);
}
