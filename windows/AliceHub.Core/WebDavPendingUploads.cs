using System.Text.Json;

namespace AliceHub.Core;

/// <summary>Durable exit uploads scoped to the server, instance and selected save profile.</summary>
public sealed class WebDavPendingUploads(string dataRoot)
{
    private sealed record Marker(string InstanceId, string Scope, string? SaveIdentityKey = null);
    private readonly string directory = Path.Combine(dataRoot, "webdav_pending");

    public bool Exists => Directory.Exists(directory);

    public void Record(string scope, IWebDavSaveTarget target)
    {
        Directory.CreateDirectory(directory);
        var marker = new Marker(target.InstanceId, scope, target.SaveIdentityKey);
        byte[] json = JsonSerializer.SerializeToUtf8Bytes(marker);
        string path = Path.Combine(directory, WebDavSaveSync.Hash(json) + ".json");
        string temp = path + ".tmp";
        File.WriteAllBytes(temp, json);
        File.Move(temp, path, overwrite: true);
    }

    public async Task RetryAsync(string scope, Func<string, IWebDavSaveTarget?> openSelected,
        Func<IWebDavSaveTarget, Task<WebDavSyncResult>> upload, Action<Exception> onFailure)
    {
        if (!Exists)
            return;
        foreach (string path in Directory.GetFiles(directory, "*.json"))
        {
            try
            {
                var marker = JsonSerializer.Deserialize<Marker>(File.ReadAllBytes(path));
                if (marker is null || marker.Scope != scope || string.IsNullOrEmpty(marker.InstanceId))
                    continue;
                var target = openSelected(marker.InstanceId);
                if (target is null || !StringComparer.OrdinalIgnoreCase.Equals(marker.InstanceId, target.InstanceId))
                    continue;
                // Old markers lacked a profile. Only retry them when there is exactly one possible target.
                if (marker.SaveIdentityKey is null ? target.InactiveTargets().Any() :
                    marker.SaveIdentityKey != target.SaveIdentityKey)
                    continue;
                if ((await upload(target)).Conflicts == 0)
                    File.Delete(path);
            }
            catch (Exception ex)
            {
                // Keep this marker for a later retry without blocking unrelated games.
                onFailure(ex);
            }
        }
    }
}
