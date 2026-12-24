using System.Security.Cryptography;
using System.Text.Json;
using AliceHub.Core;
using Windows.Security.Cryptography;
using Windows.Security.Cryptography.DataProtection;

namespace AliceHub.WinUI;

internal interface IWebDavIntegration
{
    string GetInstanceId(GameEntry game);
    IWebDavSaveTarget OpenTarget(GameEntry game, IReadOnlyList<GameEntry> library);
    bool IsRunning(GameEntry game);
    event Action<string> GameExited;
}

internal sealed record WebDavPreferences(
    string Server = "",
    string User = "",
    string RemotePath = WebDavEndpoint.DefaultRemotePath,
    string ProtectedPassword = "",
    bool Enabled = false,
    string[]? AutomaticInstances = null,
    string Protocol = "webdav",
    string SmbDomain = "",
    string ProtectedSshPrivateKey = "",
    bool TlsInsecure = false)
{
    public SyncProtocol ResolvedProtocol => SyncProtocolInfo.FromWireName(Protocol);
    public bool IsAutomatic(string id) => Enabled &&
        AutomaticInstances?.Contains(id, StringComparer.OrdinalIgnoreCase) == true;
}

internal sealed partial class WebDavCoordinator : IDisposable
{
    private readonly string dataRoot;
    private readonly WebDavSaveSync sync;
    private readonly WebDavPendingUploads pending;
    private readonly IWebDavIntegration? integration;
    private WebDavPreferences preferences;

    public WebDavCoordinator(string dataRoot)
    {
        this.dataRoot = dataRoot;
        sync = new WebDavSaveSync(dataRoot);
        pending = new WebDavPendingUploads(dataRoot);
        try
        {
            preferences = File.Exists(SettingsPath)
                ? JsonSerializer.Deserialize<WebDavPreferences>(File.ReadAllText(SettingsPath)) ?? new()
                : new();
        }
        catch (Exception ex) when (ex is IOException or JsonException) { preferences = new(); }
        IWebDavIntegration? bridge = null;
        ConnectSharedServices(dataRoot, ref bridge);
        integration = bridge;
        if (integration is not null)
            integration.GameExited += OnGameExited;
    }

    static partial void ConnectSharedServices(string dataRoot, ref IWebDavIntegration? bridge);

    private string SettingsPath => Path.Combine(dataRoot, "webdav.json");
    public WebDavPreferences Preferences => preferences;
    public bool IntegrationAvailable => integration is not null;

    public Task<string> PasswordAsync() => UnprotectAsync(preferences.ProtectedPassword ?? "");
    public Task<string> SshPrivateKeyAsync() => UnprotectAsync(preferences.ProtectedSshPrivateKey ?? "");

    private static async Task<string> ProtectAsync(string plain)
    {
        if (string.IsNullOrEmpty(plain))
            return "";
        var protectedBuffer = await new DataProtectionProvider("LOCAL=user").ProtectAsync(
            CryptographicBuffer.ConvertStringToBinary(plain, BinaryStringEncoding.Utf8));
        return CryptographicBuffer.EncodeToBase64String(protectedBuffer);
    }

    private static async Task<string> UnprotectAsync(string secret)
    {
        if (string.IsNullOrEmpty(secret))
            return "";
        try
        {
            var plain = await new DataProtectionProvider().UnprotectAsync(
                CryptographicBuffer.DecodeFromBase64String(secret));
            return CryptographicBuffer.ConvertBinaryToString(BinaryStringEncoding.Utf8, plain);
        }
        catch (CryptographicException)
        {
            return "";
        }
        catch (Exception)
        {
            // Roaming/copied portable profile from another Windows user or machine, or corrupt DPAPI payload.
            return "";
        }
    }

    public async Task SaveAsync(WebDavEndpoint endpoint, bool enabled)
    {
        using var storage = await AcquireStorageAsync(CancellationToken.None);
        string password = await ProtectAsync(endpoint.Password);
        string sshPrivateKey = await ProtectAsync(endpoint.SshPrivateKey);
        Save(preferences with
        {
            Protocol = SyncProtocolInfo.ToWireName(endpoint.Protocol),
            Server = endpoint.Server.Trim(),
            User = endpoint.User.Trim(),
            RemotePath = endpoint.RemotePath.Trim(),
            ProtectedPassword = password,
            SmbDomain = endpoint.SmbDomain.Trim(),
            ProtectedSshPrivateKey = sshPrivateKey,
            TlsInsecure = endpoint.TlsInsecure,
            Enabled = enabled,
        });
    }

    public Task TestAsync(WebDavEndpoint endpoint, CancellationToken ct) => sync.TestConnectionAsync(endpoint, ct);

    public bool IsAutomatic(GameEntry game) =>
        integration is not null && preferences.AutomaticInstances?.Contains(
            integration.GetInstanceId(game), StringComparer.OrdinalIgnoreCase) == true;

    public void SetAutomatic(GameEntry game, bool value)
    {
        string id = RequireIntegration().GetInstanceId(game);
        var instances = new HashSet<string>(preferences.AutomaticInstances ?? [], StringComparer.OrdinalIgnoreCase);
        if (value)
            instances.Add(id);
        else
            instances.Remove(id);
        Save(preferences with { AutomaticInstances = instances.ToArray() });
    }

    public async Task<WebDavSyncResult> SyncAsync(GameEntry game, CancellationToken ct = default)
    {
        var bridge = RequireIntegration();
        using var storage = await AcquireStorageAsync(ct);
        var endpoint = await GetEndpointAsync(preferences);
        return await sync.SyncAsync(endpoint, bridge.OpenTarget(game, GameLibrary.ScanGames(dataRoot)), ct: ct);
    }

    public IReadOnlyList<WebDavConflict> ListConflicts(GameEntry game)
    {
        if (integration is null)
            return [];
        var config = preferences;
        if (!config.Enabled || string.IsNullOrWhiteSpace(config.Server))
            return [];
        var endpoint = new WebDavEndpoint(
            config.Server,
            config.User,
            "",
            config.RemotePath,
            config.ResolvedProtocol,
            config.SmbDomain ?? "",
            "",
            config.TlsInsecure);
        return sync.ListConflicts(endpoint, integration.OpenTarget(game, GameLibrary.ScanGames(dataRoot)));
    }

    public async Task ResolveConflictKeepLocalAsync(GameEntry game, string relativePath, CancellationToken ct = default)
    {
        var bridge = RequireIntegration();
        using var storage = await AcquireStorageAsync(ct);
        var endpoint = await GetEndpointAsync(preferences);
        await sync.ResolveConflictKeepLocalAsync(endpoint, bridge.OpenTarget(game, GameLibrary.ScanGames(dataRoot)), relativePath, ct);
    }

    public async Task ResolveConflictKeepCloudAsync(GameEntry game, string relativePath, CancellationToken ct = default)
    {
        var bridge = RequireIntegration();
        using var storage = await AcquireStorageAsync(ct);
        var endpoint = await GetEndpointAsync(preferences);
        await sync.ResolveConflictKeepCloudAsync(endpoint, bridge.OpenTarget(game, GameLibrary.ScanGames(dataRoot)), relativePath, ct);
    }

    public async Task<WebDavBatchResult> SyncAllAsync(
        IReadOnlyCollection<string>? selectedInstanceIds, CancellationToken ct = default)
    {
        var bridge = RequireIntegration();
        using var storage = await AcquireStorageAsync(ct);
        var endpoint = await GetEndpointAsync(preferences);
        var library = GameLibrary.ScanGames(dataRoot);
        return await sync.SyncAllAsync(endpoint, library, selectedInstanceIds, game => bridge.OpenTarget(game, library), ct);
    }

    public async Task<(WebDavSyncResult Summary, string Directory)> RetrieveAsync(
        WebDavRemoteCollection collection, CancellationToken ct)
    {
        using var storage = await AcquireStorageAsync(ct);
        var endpoint = await GetEndpointAsync(preferences);
        return await sync.RetrieveAsync(endpoint, collection, RunningGameTracker.Shared, ct);
    }

    public async Task BeforeLaunchAsync(GameEntry game)
    {
        var config = preferences;
        if (integration is null || !config.IsAutomatic(integration.GetInstanceId(game)) || integration.IsRunning(game))
            return;
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
        using var storage = await AcquireStorageAsync(timeout.Token);
        var target = integration.OpenTarget(game, GameLibrary.ScanGames(dataRoot));
        pending.Record(Scope(config), target);
        var endpoint = await GetEndpointAsync(config);
        var result = await sync.SyncAsync(endpoint, target, ct: timeout.Token);
        if (result.Conflicts > 0)
            WebDavText.ShowStatus(WebDavSyncStatus.ForResult(Strings.ResolveLanguage(App.Settings.Language), result));
    }

    private void OnGameExited(string id) =>
        App.MainAppWindow?.DispatcherQueue.TryEnqueue(() => _ = RetryPendingAsync(id));

    public async Task RetryPendingAsync(string? onlyInstance = null)
    {
        if (integration is null || !pending.Exists)
            return;
        try
        {
            using var storage = await AcquireStorageAsync(CancellationToken.None);
            var library = GameLibrary.ScanGames(dataRoot);
            var config = preferences;
            await pending.RetryAsync(Scope(config), OpenSelected, UploadAsync, ex =>
                WebDavText.ShowStatus(new(WebDavText.Failed(ex), ex is WebDavAmbiguousCollectionException
                    ? WebDavStatusSeverity.Warning : WebDavStatusSeverity.Error)));

            IWebDavSaveTarget? OpenSelected(string id)
            {
                if (!preferences.IsAutomatic(id) ||
                    (onlyInstance is not null && !StringComparer.OrdinalIgnoreCase.Equals(onlyInstance, id)))
                    return null;
                var matches = library.Where(g =>
                    StringComparer.OrdinalIgnoreCase.Equals(integration.GetInstanceId(g), id)).Take(2).ToArray();
                return matches.Length == 1 && !integration.IsRunning(matches[0])
                    ? integration.OpenTarget(matches[0], library) : null;
            }

            async Task<WebDavSyncResult> UploadAsync(IWebDavSaveTarget target)
            {
                var endpoint = await GetEndpointAsync(config);
                using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(2));
                var result = await sync.SyncAsync(endpoint, target, uploadOnly: true, ct: timeout.Token);
                if (result.Conflicts > 0)
                    WebDavText.ShowStatus(WebDavSyncStatus.ForResult(Strings.ResolveLanguage(App.Settings.Language), result));
                return result;
            }
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(WebDavText.Failed(ex), isError: true);
        }
    }

    private async Task<IDisposable> AcquireStorageAsync(CancellationToken ct)
    {
        await App.StorageOperations.WaitAsync(ct);
        if (ReferenceEquals(App.WebDav, this))
            return new StorageGuard();
        App.StorageOperations.Release();
        throw new IOException("The data directory changed; retry WebDAV sync.");
    }

    public void Dispose()
    {
        if (integration is not null)
            integration.GameExited -= OnGameExited;
        (integration as IDisposable)?.Dispose();
    }

    private sealed class StorageGuard : IDisposable
    {
        public void Dispose() => App.StorageOperations.Release();
    }

    private IWebDavIntegration RequireIntegration() =>
        integration ?? throw new InvalidOperationException(WebDavText.Unavailable);

    private async Task<WebDavEndpoint> GetEndpointAsync(WebDavPreferences config)
    {
        if (!config.Enabled || string.IsNullOrWhiteSpace(config.Server))
            throw new InvalidOperationException(WebDavText.Configure);
        return new(
            config.Server,
            config.User,
            await UnprotectAsync(config.ProtectedPassword ?? ""),
            config.RemotePath,
            config.ResolvedProtocol,
            config.SmbDomain ?? "",
            await UnprotectAsync(config.ProtectedSshPrivateKey ?? ""),
            config.TlsInsecure);
    }

    private void Save(WebDavPreferences config)
    {
        SaveAtomic(SettingsPath, config);
        preferences = config;
    }

    private static void SaveAtomic<T>(string path, T value)
    {
        string temp = path + ".tmp";
        File.WriteAllText(temp, JsonSerializer.Serialize(value));
        File.Move(temp, path, overwrite: true);
    }

    private static string Scope(WebDavPreferences config)
    {
        SyncProtocol proto = config.ResolvedProtocol;
        return proto == SyncProtocol.WebDav
            ? JsonSerializer.Serialize(new[] { config.Server, config.User, config.RemotePath })
            : JsonSerializer.Serialize(new[] { SyncProtocolInfo.ToWireName(proto), config.Server, config.User, config.RemotePath });
    }
}
