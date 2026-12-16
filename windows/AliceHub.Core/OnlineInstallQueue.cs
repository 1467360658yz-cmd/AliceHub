using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

[assembly: InternalsVisibleTo("AliceHub.Tests")]

namespace AliceHub.Core;

public enum OnlineInstallState
{
    Queued, Downloading, Pausing, Paused, Canceling, Preparing, Installing, Installed, Failed, Canceled, Reconnecting
}

public sealed record OnlineInstallRetry(int Attempt, bool IsLowSpeed, TimeSpan Backoff)
{
    private readonly TimeProvider _clock = TimeProvider.System;
    private readonly long _started = TimeProvider.System.GetTimestamp();

    internal OnlineInstallRetry(int attempt, bool isLowSpeed, TimeSpan backoff, TimeProvider clock)
        : this(attempt, isLowSpeed, backoff)
    {
        _clock = clock;
        _started = clock.GetTimestamp();
    }

    public TimeSpan Remaining => Backoff - _clock.GetElapsedTime(_started);
}

public sealed record OnlineInstallTask(Guid Id, string Slug, string Title, OnlineInstallState State, string? Error)
{
    public long DownloadedBytes { get; init; }
    public long TotalBytes { get; init; }
    [JsonIgnore]
    public OnlineInstallRetry? Retry { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool FailedAtLowSpeed { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? UnreadableExistingItem { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool NeedsLinkedReinstallConfirmation { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? LinkedReinstallConsent { get; init; }
}

public sealed class OnlineInstallQueue
{
    public const int MinConcurrency = 1;
    public const int MaxConcurrency = 16;
    public const int DefaultConcurrency = 8;
    internal const string TaskDirectoryName = "download-tasks";
    private static readonly TimeSpan ProgressUpdateInterval = TimeSpan.FromMilliseconds(80);

    private sealed class Job(OnlineInstallTask task)
    {
        public OnlineInstallTask Task = task;
        public long DownloadedBytes = task.DownloadedBytes;
        public long LastProgressSyncTimestamp;
        public CancellationTokenSource? Stop;
        public int ActiveTransfers;
        public readonly Dictionary<object, OnlineInstallRetry> Retries = [];
    }

    private readonly object _gate = new();
    private readonly Dictionary<Guid, Job> _jobs = [];
    private readonly SemaphoreSlim _publish = new(1);
    private readonly string _dataRoot;
    private readonly string _root;
    private readonly HttpClient _http;
    private readonly TimeProvider _payloadRetryClock;
    private readonly string? _cdnBaseUrl;
    private readonly Func<string, OnlineManifest, IDisposable>? _acquireMutationLock;
    private readonly Action<string, string, OnlineManifest>? _stageOnlineIdentity;
    private TaskCompletionSource _slotChanged = NewSignal();
    private int _limit;
    private int _transfers;
    private bool _started;

    public OnlineInstallQueue(string dataRoot, HttpClient http, int concurrency, string? cdnBaseUrl = null,
        Func<string, OnlineManifest, IDisposable>? acquireMutationLock = null,
        Action<string, string, OnlineManifest>? stageOnlineIdentity = null)
        : this(TimeProvider.System, dataRoot, http, concurrency, cdnBaseUrl, acquireMutationLock, stageOnlineIdentity)
    {
    }

    internal OnlineInstallQueue(TimeProvider payloadRetryClock, string dataRoot, HttpClient http, int concurrency,
        string? cdnBaseUrl, Func<string, OnlineManifest, IDisposable>? acquireMutationLock = null,
        Action<string, string, OnlineManifest>? stageOnlineIdentity = null)
    {
        _dataRoot = dataRoot;
        _root = Path.Combine(PortablePaths.GetStagingDirectory(dataRoot), TaskDirectoryName);
        _http = http;
        _payloadRetryClock = payloadRetryClock;
        _cdnBaseUrl = cdnBaseUrl;
        _acquireMutationLock = acquireMutationLock;
        _stageOnlineIdentity = stageOnlineIdentity;
        _limit = Math.Clamp(concurrency, MinConcurrency, MaxConcurrency);
        Directory.CreateDirectory(_root);
        foreach (string directory in Directory.EnumerateDirectories(_root))
        {
            if (ReadJournal(directory) is not { } task)
                continue;

            var job = new Job(task);
            _jobs.Add(task.Id, job);
            switch (task.State)
            {
                case OnlineInstallState.Downloading:
                case OnlineInstallState.Preparing:
                    SetState(job, OnlineInstallState.Queued);
                    break;
                case OnlineInstallState.Pausing:
                    SetState(job, OnlineInstallState.Paused);
                    break;
                case OnlineInstallState.Installing:
                    SetState(job, OnlineInstallState.Failed,
                        "The app closed while publishing. Check the library before retrying.");
                    break;
                case OnlineInstallState.Canceling:
                    SetState(job, OnlineInstallState.Canceled);
                    break;
            }
            if (job.Task.State is OnlineInstallState.Canceled or OnlineInstallState.Installed)
                ClearPayload(task.Id);
        }
    }

    internal static OnlineInstallTask? ReadJournal(string directory)
    {
        if (!Guid.TryParseExact(Path.GetFileName(directory), "N", out Guid id) || GameLibrary.IsReparsePoint(directory))
            return null;
        string journal = Path.Combine(directory, "task.json");
        if (!File.Exists(journal) || GameLibrary.IsReparsePoint(journal))
            return null;
        try
        {
            OnlineInstallTask? task = JsonSerializer.Deserialize<OnlineInstallTask>(File.ReadAllText(journal));
            return task?.Id == id ? task : null;
        }
        catch (JsonException) { return null; }
    }

    public event Action<GameEntry>? Installed;

    public bool HasActiveWork
    {
        get
        {
            lock (_gate)
                return _jobs.Values.Any(job => job.Stop is not null);
        }
    }

    public void Start()
    {
        lock (_gate)
        {
            if (_started)
                return;
            _started = true;
            foreach (Job job in _jobs.Values.Where(j => j.Task.State == OnlineInstallState.Queued))
                StartJob(job);
        }
    }

    public IReadOnlyList<OnlineInstallTask> Snapshot()
    {
        lock (_gate)
            return _jobs.Values.Select(job =>
            {
                long downloaded = Interlocked.Read(ref job.DownloadedBytes);
                OnlineInstallTask current = job.Task.DownloadedBytes == downloaded
                    ? job.Task
                    : job.Task with { DownloadedBytes = downloaded };
                if (current.State != OnlineInstallState.Downloading)
                    return current;
                if (job.Retries.Values.MinBy(retry => retry.Remaining) is { } retry)
                    return current with { State = OnlineInstallState.Reconnecting, Retry = retry };
                return job.ActiveTransfers == 0 ? current with { State = OnlineInstallState.Queued } : current;
            }).ToArray();
    }

    public void SetConcurrency(int limit)
    {
        lock (_gate)
        {
            _limit = Math.Clamp(limit, MinConcurrency, MaxConcurrency);
            SignalSlots();
        }
    }

    public Task<OnlineManifest> FetchManifestAsync(string slug, CancellationToken ct = default) =>
        BinaryInstaller.FetchManifestAsync(_http, slug, _cdnBaseUrl, ct);

    public Guid Enqueue(OnlineCatalogItem item) => Enqueue(item, null);

    public Guid Enqueue(OnlineCatalogItem item, string? linkedReinstallConsent)
    {
        lock (_gate)
        {
            Job? existing = _jobs.Values.FirstOrDefault(job =>
                job.Task.Slug.Equals(item.Id, StringComparison.OrdinalIgnoreCase) &&
                job.Task.State is not (OnlineInstallState.Installed or OnlineInstallState.Canceled));
            if (existing is not null)
                return existing.Task.Id;

            var job = new Job(new OnlineInstallTask(Guid.NewGuid(), item.Id, item.Title, OnlineInstallState.Queued, null)
            {
                LinkedReinstallConsent = linkedReinstallConsent,
            });
            SetState(job, OnlineInstallState.Queued);
            _jobs.Add(job.Task.Id, job);
            if (_started)
                StartJob(job);
            return job.Task.Id;
        }
    }

    public void Pause(Guid id)
    {
        lock (_gate)
        {
            if (!_jobs.TryGetValue(id, out Job? job))
                return;
            switch (job.Task.State)
            {
                case OnlineInstallState.Queued:
                    SetState(job, OnlineInstallState.Paused);
                    break;
                case OnlineInstallState.Downloading:
                case OnlineInstallState.Preparing:
                    SetState(job, OnlineInstallState.Pausing);
                    job.Stop?.Cancel();
                    break;
            }
        }
    }

    public void Resume(Guid id) => Resume(id, null);

    public void Resume(Guid id, string? linkedReinstallConsent)
    {
        lock (_gate)
        {
            if (!_jobs.TryGetValue(id, out Job? job) ||
                job.Task.State is not (OnlineInstallState.Paused or OnlineInstallState.Failed))
                return;
            SetState(job, OnlineInstallState.Queued, linkedReinstallConsent: linkedReinstallConsent);
            if (_started)
                StartJob(job);
        }
    }

    public void Cancel(Guid id)
    {
        lock (_gate)
        {
            if (!_jobs.TryGetValue(id, out Job? job) ||
                job.Task.State is OnlineInstallState.Installing or OnlineInstallState.Installed or
                    OnlineInstallState.Canceling or OnlineInstallState.Canceled)
                return;
            if (job.Stop is not null)
            {
                SetState(job, OnlineInstallState.Canceling);
                job.Stop.Cancel();
            }
            else
            {
                SetState(job, OnlineInstallState.Canceled);
                ClearPayload(id);
            }
        }
    }

    public void Dismiss(Guid id)
    {
        lock (_gate)
        {
            if (_jobs.TryGetValue(id, out Job? job) &&
                job.Task.State is OnlineInstallState.Installed or OnlineInstallState.Canceled)
            {
                GameLibrary.SafeDeleteTree(JobDirectory(id));
                _jobs.Remove(id);
            }
        }
    }

    private void StartJob(Job job)
    {
        SetState(job, OnlineInstallState.Downloading);
        var stop = new CancellationTokenSource();
        job.Stop = stop;
        _ = Task.Run(() => RunAsync(job, stop));
    }

    private async Task RunAsync(Job job, CancellationTokenSource stop)
    {
        CancellationToken ct = stop.Token;
        OnlineInstallTask task = job.Task;
        GameEntry? installed = null;
        Exception? failure = null;
        try
        {
            OnlineManifest manifest = await InSlotAsync(job, retry =>
                BinaryInstaller.FetchManifestAsync(_http, task.Slug, _cdnBaseUrl, ct, retry), ct);
            // A resumed task can outlive the original link or the manifest that the user confirmed.
            BinaryInstaller.CheckLinkedReinstallConsent(
                Path.Combine(_dataRoot, "games", manifest.BaseName), task.LinkedReinstallConsent);
            string payload = PayloadDirectory(task.Id);
            Directory.CreateDirectory(payload);
            string identity = Convert.ToHexString(SHA256.HashData(JsonSerializer.SerializeToUtf8Bytes(manifest)));
            string identityPath = Path.Combine(payload, "manifest.id");
            if (!File.Exists(identityPath) || await File.ReadAllTextAsync(identityPath, ct) != identity)
            {
                GameLibrary.SafeDeleteTree(payload);
                Directory.CreateDirectory(payload);
                await File.WriteAllTextAsync(identityPath, identity, ct);
            }
            string FilePath(OnlineManifestFile file) => Path.Combine(payload,
                Convert.ToHexString(SHA256.HashData(JsonSerializer.SerializeToUtf8Bytes(file))));

            lock (_gate)
            {
                Interlocked.Exchange(ref job.DownloadedBytes, 0);
                job.LastProgressSyncTimestamp = 0;
                job.Task = job.Task with { TotalBytes = manifest.TotalBytes, DownloadedBytes = 0 };
            }

            await Parallel.ForEachAsync(manifest.Files, new ParallelOptions
            {
                CancellationToken = ct,
                MaxDegreeOfParallelism = MaxConcurrency,
            }, async (file, token) =>
            {
                long previous = 0;
                await InSlotAsync(job, async retry =>
                {
                    await OnlineTransfer.DownloadAsync(_http, file, FilePath(file), bytes =>
                    {
                        long delta = bytes - previous;
                        previous = bytes;
                        if (delta == 0)
                            return;
                        long currentTotal = Interlocked.Add(ref job.DownloadedBytes, delta);
                        long now = Stopwatch.GetTimestamp();
                        long lastTs = Volatile.Read(ref job.LastProgressSyncTimestamp);
                        if (lastTs == 0 || currentTotal >= manifest.TotalBytes ||
                            Stopwatch.GetElapsedTime(lastTs, now) >= ProgressUpdateInterval)
                        {
                            lock (_gate)
                            {
                                Volatile.Write(ref job.LastProgressSyncTimestamp, now);
                                long latest = Interlocked.Read(ref job.DownloadedBytes);
                                if (job.Task.DownloadedBytes != latest)
                                    job.Task = job.Task with { DownloadedBytes = latest };
                            }
                        }
                    }, token, retry, _payloadRetryClock);
                    return true;
                }, token);
            });

            lock (_gate)
            {
                ct.ThrowIfCancellationRequested();
                SetState(job, OnlineInstallState.Preparing);
            }
            await _publish.WaitAsync(ct);
            try
            {
                installed = await BinaryInstaller.InstallFromVerifiedFilesAsync(_dataRoot, manifest, FilePath,
                    ct: ct, beforePublish: () =>
                    {
                        lock (_gate)
                        {
                            ct.ThrowIfCancellationRequested();
                            string target = Path.Combine(PortablePaths.GetGamesDirectory(_dataRoot), manifest.BaseName);
                            IDisposable? guard = _acquireMutationLock?.Invoke(target, manifest);
                            try
                            {
                                SetState(job, OnlineInstallState.Installing);
                                return guard;
                            }
                            catch
                            {
                                guard?.Dispose();
                                throw;
                            }
                        }
                    }, stageMetadata: _stageOnlineIdentity is null ? null :
                        (staging, target) => _stageOnlineIdentity(staging, target, manifest),
                    linkedReinstallConsent: task.LinkedReinstallConsent);
            }
            finally { _publish.Release(); }
        }
        catch (Exception ex) { failure = ex; }

        lock (_gate)
        {
            job.Stop = null;
            stop.Dispose();
            var next = job.Task.State switch
            {
                OnlineInstallState.Pausing => OnlineInstallState.Paused,
                OnlineInstallState.Canceling => OnlineInstallState.Canceled,
                _ => installed is not null ? OnlineInstallState.Installed : OnlineInstallState.Failed,
            };
            try
            {
                if (next == OnlineInstallState.Failed && failure is not null)
                    System.Diagnostics.Trace.TraceError(failure.ToString());
                SetState(job, next, next == OnlineInstallState.Failed ? failure?.Message : null,
                    next == OnlineInstallState.Failed && failure is OnlineTransfer.LowSpeedFailureException,
                    next == OnlineInstallState.Failed ? (failure as BinaryInstaller.ExistingInstallReadException)?.ItemName : null,
                    next == OnlineInstallState.Failed && failure is BinaryInstaller.LinkedReinstallConfirmationException);
                if (next is OnlineInstallState.Canceled or OnlineInstallState.Installed)
                    ClearPayload(task.Id);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                System.Diagnostics.Trace.TraceError(ex.ToString());
                job.Task = job.Task with { State = next, Error = ex.Message };
            }
        }
        if (installed is not null)
            Installed?.Invoke(installed);
    }

    private async Task<T> InSlotAsync<T>(Job job, Func<Action<OnlineInstallRetry?>, Task<T>> operation,
        CancellationToken ct)
    {
        while (true)
        {
            Task changed;
            lock (_gate)
            {
                ct.ThrowIfCancellationRequested();
                if (_transfers < _limit)
                {
                    _transfers++;
                    job.ActiveTransfers++;
                    break;
                }
                changed = _slotChanged.Task;
            }
            await changed.WaitAsync(ct);
        }

        var retryKey = new object();
        try
        {
            return await operation(retry =>
            {
                lock (_gate)
                {
                    if (retry is null)
                        job.Retries.Remove(retryKey);
                    else
                        job.Retries[retryKey] = retry;
                }
            });
        }
        finally
        {
            lock (_gate)
            {
                _transfers--;
                job.ActiveTransfers--;
                job.Retries.Remove(retryKey);
                SignalSlots();
            }
        }
    }

    private static TaskCompletionSource NewSignal() => new(TaskCreationOptions.RunContinuationsAsynchronously);

    private void SignalSlots()
    {
        var old = _slotChanged;
        _slotChanged = NewSignal();
        old.SetResult();
    }

    private string JobDirectory(Guid id) => Path.Combine(_root, id.ToString("N"));
    private string PayloadDirectory(Guid id) => Path.Combine(JobDirectory(id), "payload");

    private void ClearPayload(Guid id) => GameLibrary.SafeDeleteTree(PayloadDirectory(id));

    private void SetState(Job job, OnlineInstallState state, string? error = null, bool failedAtLowSpeed = false,
        string? unreadableExistingItem = null, bool needsLinkedReinstallConfirmation = false,
        string? linkedReinstallConsent = null)
    {
        OnlineInstallTask next = job.Task with
        {
            State = state, Error = error, FailedAtLowSpeed = failedAtLowSpeed,
            DownloadedBytes = Interlocked.Read(ref job.DownloadedBytes),
            UnreadableExistingItem = unreadableExistingItem,
            NeedsLinkedReinstallConfirmation = needsLinkedReinstallConfirmation,
            LinkedReinstallConsent = linkedReinstallConsent ?? job.Task.LinkedReinstallConsent,
        };
        string directory = JobDirectory(next.Id);
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, "task.json");
        File.WriteAllBytes(path + ".tmp", JsonSerializer.SerializeToUtf8Bytes(next));
        File.Move(path + ".tmp", path, overwrite: true);
        job.Task = next;
    }
}
