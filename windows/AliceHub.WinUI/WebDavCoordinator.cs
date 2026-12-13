using System.Security.Cryptography;
using System.Text;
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

internal sealed record WebDavPreferences(string Server = "", string User = "",
    string RemotePath = WebDavEndpoint.DefaultRemotePath, string ProtectedPassword = "",
    bool Enabled = false, string[]? AutomaticInstances = null)
{
    public bool IsAutomatic(string id) => Enabled &&
        AutomaticInstances?.Contains(id, StringComparer.OrdinalIgnoreCase) == true;
}

internal sealed partial class WebDavCoordinator : IDisposable
{
    private readonly string dataRoot;
    private readonly WebDavSaveSync sync;
    private readonly IWebDavIntegration? integration;
    private WebDavPreferences preferences;

    public WebDavCoordinator(string dataRoot)
    {
        this.dataRoot = dataRoot;
        sync = new WebDavSaveSync(dataRoot);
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
    private string PendingDirectory => Path.Combine(dataRoot, "webdav_pending");
    public WebDavPreferences Preferences => preferences;
    public bool IntegrationAvailable => integration is not null;

    public Task<string> PasswordAsync() => UnprotectAsync(preferences.ProtectedPassword);

    private static async Task<string> UnprotectAsync(string secret)
    {
        if (secret.Length == 0)
            return "";
        var plain = await new DataProtectionProvider().UnprotectAsync(
            CryptographicBuffer.DecodeFromBase64String(secret));
        return CryptographicBuffer.ConvertBinaryToString(BinaryStringEncoding.Utf8, plain);
    }

    public async Task SaveAsync(WebDavEndpoint endpoint, bool enabled)
    {
        using var storage = await AcquireStorageAsync(CancellationToken.None);
        string password = "";
        if (endpoint.Password.Length != 0)
        {
            var protectedBuffer = await new DataProtectionProvider("LOCAL=user").ProtectAsync(
                CryptographicBuffer.ConvertStringToBinary(endpoint.Password, BinaryStringEncoding.Utf8));
            password = CryptographicBuffer.EncodeToBase64String(protectedBuffer);
        }
        Save(preferences with
        {
            Server = endpoint.Server.Trim(), User = endpoint.User.Trim(),
            RemotePath = endpoint.RemotePath.Trim(), ProtectedPassword = password, Enabled = enabled,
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
        Directory.CreateDirectory(PendingDirectory);
        string id = integration.GetInstanceId(game);
        string marker = Path.Combine(PendingDirectory,
            Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(id))) + ".json");
        SaveAtomic(marker, new PendingUpload(id, Scope(config)));
        var endpoint = await GetEndpointAsync(config);
        var result = await sync.SyncAsync(endpoint,
            integration.OpenTarget(game, GameLibrary.ScanGames(dataRoot)), ct: timeout.Token);
        if (result.Conflicts > 0)
            WebDavText.ShowStatus(WebDavSyncStatus.ForResult(Strings.ResolveLanguage(App.Settings.Language), result));
    }

    private void OnGameExited(string id) =>
        App.MainAppWindow?.DispatcherQueue.TryEnqueue(() => _ = RetryPendingAsync(id));

    public async Task RetryPendingAsync(string? onlyInstance = null)
    {
        if (integration is null || !Directory.Exists(PendingDirectory))
            return;
        try
        {
            using var storage = await AcquireStorageAsync(CancellationToken.None);
            var library = GameLibrary.ScanGames(dataRoot);
            foreach (string path in Directory.EnumerateFiles(PendingDirectory, "*.json"))
            {
                var marker = JsonSerializer.Deserialize<PendingUpload>(File.ReadAllText(path));
                var config = preferences;
                if (marker is null || !config.IsAutomatic(marker.InstanceId) || marker.Scope != Scope(config) ||
                    (onlyInstance is not null && !StringComparer.OrdinalIgnoreCase.Equals(onlyInstance, marker.InstanceId)))
                    continue;
                var game = library.FirstOrDefault(g =>
                    StringComparer.OrdinalIgnoreCase.Equals(integration.GetInstanceId(g), marker.InstanceId));
                if (game is null || integration.IsRunning(game))
                    continue;
                var endpoint = await GetEndpointAsync(config);
                using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(2));
                WebDavSyncResult result;
                try
                {
                    result = await sync.SyncAsync(endpoint, integration.OpenTarget(game, library),
                        uploadOnly: true, ct: timeout.Token);
                }
                catch (WebDavAmbiguousCollectionException ex)
                {
                    WebDavText.ShowStatus(new(WebDavText.Failed(ex), WebDavStatusSeverity.Warning));
                    continue;
                }
                if (result.Conflicts == 0)
                    File.Delete(path);
                else
                    WebDavText.ShowStatus(WebDavSyncStatus.ForResult(Strings.ResolveLanguage(App.Settings.Language), result));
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
        return new(config.Server, config.User, await UnprotectAsync(config.ProtectedPassword), config.RemotePath);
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

    private static string Scope(WebDavPreferences config) =>
        JsonSerializer.Serialize(new[] { config.Server, config.User, config.RemotePath });

    private sealed record PendingUpload(string InstanceId, string Scope);
}
