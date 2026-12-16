using System.Buffers;
using System.Diagnostics;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace AliceHub.Core;

internal static class OnlineTransfer
{
    private const string UserAgent =
        "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Mobile Safari/537.36";
    private const int MaxRetries = 8;
    private const int TransferBufferSize = 128 * 1024;
    internal const long SegmentedMinSizeBytes = 16L * 1024 * 1024;
    internal const int DefaultSegmentCount = 4;
    private static readonly TimeSpan ReadTimeout = TimeSpan.FromSeconds(15);
    private static readonly TimeSpan ProgressThrottleInterval = TimeSpan.FromMilliseconds(80);
    private static readonly TimeSpan MetaPersistInterval = TimeSpan.FromMilliseconds(500);

    internal readonly record struct DownloadStats(bool UsedInlineSha256, bool UsedSegmented, int SegmentCount);

    private sealed class SegmentedMeta
    {
        public long TotalSize { get; set; }
        public string? ETag { get; set; }
        public SegmentState[] Segments { get; set; } = [];
    }

    private sealed class SegmentState
    {
        public long Start { get; set; }
        public long End { get; set; }
        public long Completed;
        public long CompletedBytes
        {
            get => Volatile.Read(ref Completed);
            set => Volatile.Write(ref Completed, value);
        }
    }

    private static HttpRequestMessage Request(string url, HttpMethod? method = null)
    {
        var request = new HttpRequestMessage(method ?? HttpMethod.Get, url);
        request.Headers.UserAgent.ParseAdd(UserAgent);
        request.Headers.AcceptEncoding.ParseAdd("identity");
        return request;
    }

    public static Task<string> GetManifestAsync(HttpClient http, string url, CancellationToken ct,
        Action<OnlineInstallRetry?>? reportRetry = null) =>
        RetryAsync(async timeout =>
        {
            var token = timeout.Token;
            using var request = Request(url);
            using var response = await http.SendAsync(request, token);
            CheckStatus(response);
            return await response.Content.ReadAsStringAsync(token);
        }, ct, reportRetry);

    public static Task DownloadAsync(HttpClient http, OnlineManifestFile file, string path,
        Action<long> reportBytes, CancellationToken ct, Action<OnlineInstallRetry?> reportRetry, TimeProvider retryClock) =>
        DownloadCoreAsync(http, file, path, reportBytes, ct, reportRetry, retryClock,
            SegmentedMinSizeBytes, DefaultSegmentCount);

    internal static async Task<DownloadStats> DownloadCoreAsync(
        HttpClient http,
        OnlineManifestFile file,
        string path,
        Action<long> reportBytes,
        CancellationToken ct,
        Action<OnlineInstallRetry?> reportRetry,
        TimeProvider retryClock,
        long segmentedMinSizeBytes = SegmentedMinSizeBytes,
        int segmentCount = DefaultSegmentCount)
    {
        if (File.Exists(path) && file.ExpectedSha256.Length != 0 &&
            new FileInfo(path).Length == file.SizeBytes &&
            await BinaryInstaller.ComputeSha256Async(path, ct) == file.ExpectedSha256)
        {
            reportBytes(file.SizeBytes);
            return new DownloadStats(UsedInlineSha256: false, UsedSegmented: false, SegmentCount: 0);
        }

        File.Delete(path);
        string partial = path + ".part";
        string validator = path + ".etag";
        string metaPath = path + ".meta";
        string metaTmp = path + ".meta.tmp";

        using var throttler = new ProgressThrottler(reportBytes, file.SizeBytes);

        // Try HTTP Range segmented download when eligible and either resuming a segmented .meta or starting fresh.
        if (file.SizeBytes >= segmentedMinSizeBytes && segmentCount > 1)
        {
            SegmentedMeta? meta = null;
            bool hasExistingSinglePart = false;

            if (File.Exists(metaPath))
            {
                meta = TryLoadValidMeta(metaPath, partial, file.SizeBytes);
                if (meta is null)
                {
                    TryDeleteFile(metaPath);
                    TryDeleteFile(metaTmp);
                    TryDeleteFile(partial);
                    TryDeleteFile(validator);
                }
            }
            else if (File.Exists(partial))
            {
                // Preserve an existing single-stream .part file rather than discarding its progress.
                hasExistingSinglePart = true;
            }

            if (!hasExistingSinglePart)
            {
                if (meta is null)
                    meta = await TryInitializeSegmentedAsync(http, file, partial, metaPath, metaTmp, segmentCount, ct);

                if (meta is not null)
                {
                    bool fallbackToSingleStream = false;
                    try
                    {
                        await DownloadSegmentedAsync(http, file, partial, metaPath, metaTmp, meta,
                            throttler, ct, reportRetry, retryClock);
                    }
                    catch (FallbackToSingleStreamException)
                    {
                        fallbackToSingleStream = true;
                    }

                    if (!fallbackToSingleStream)
                    {
                        throttler.Flush();
                        if (file.ExpectedSha256.Length != 0 &&
                            await BinaryInstaller.ComputeSha256Async(partial, ct) != file.ExpectedSha256)
                        {
                            TryDeleteFile(partial);
                            TryDeleteFile(metaPath);
                            TryDeleteFile(metaTmp);
                            TryDeleteFile(validator);
                            throw new InvalidDataException($"SHA-256 mismatch for {file.RelativePath}.");
                        }

                        File.Move(partial, path);
                        TryDeleteFile(metaPath);
                        TryDeleteFile(metaTmp);
                        TryDeleteFile(validator);
                        return new DownloadStats(UsedInlineSha256: false, UsedSegmented: true, SegmentCount: meta.Segments.Length);
                    }

                    // Server refused or broke Range semantics; clean segmented artifacts and fall back safely.
                    TryDeleteFile(partial);
                    TryDeleteFile(metaPath);
                    TryDeleteFile(metaTmp);
                    TryDeleteFile(validator);
                    throttler.ForceReport(0);
                }
            }
        }
        else if (File.Exists(metaPath))
        {
            TryDeleteFile(metaPath);
            TryDeleteFile(metaTmp);
        }

        bool usedInlineSha = await DownloadSingleStreamAsync(
            http, file, partial, validator, throttler, ct, reportRetry, retryClock);
        throttler.Flush();
        File.Move(partial, path);
        TryDeleteFile(validator);
        TryDeleteFile(metaPath);
        TryDeleteFile(metaTmp);
        return new DownloadStats(UsedInlineSha256: usedInlineSha, UsedSegmented: false, SegmentCount: 1);
    }

    private static async Task<bool> DownloadSingleStreamAsync(
        HttpClient http,
        OnlineManifestFile file,
        string partial,
        string validator,
        ProgressThrottler throttler,
        CancellationToken ct,
        Action<OnlineInstallRetry?> reportRetry,
        TimeProvider retryClock)
    {
        var speed = new LowSpeedDetector();
        bool reconnecting = false;
        bool needSha = file.ExpectedSha256.Length != 0;
        IncrementalHash? inlineSha = null;
        long inlineShaBytes = 0;

        try
        {
            await RetryAsync(async timeout =>
            {
                var token = timeout.Token;
                while (true)
                {
                    long offset = File.Exists(partial) ? new FileInfo(partial).Length : 0;
                    EntityTagHeaderValue? etag = null;
                    if (offset > 0 && File.Exists(validator))
                        EntityTagHeaderValue.TryParse(await File.ReadAllTextAsync(validator, token), out etag);
                    if (offset >= file.SizeBytes || etag is null || etag.IsWeak || etag.Tag == "*")
                        offset = 0;
                    throttler.ForceReport(offset);

                    using var request = Request(file.DownloadUrl);
                    if (offset > 0)
                    {
                        request.Headers.Range = new RangeHeaderValue(offset, null);
                        request.Headers.IfRange = new RangeConditionHeaderValue(etag!);
                    }
                    using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, token);
                    if (offset > 0 && (response.StatusCode == HttpStatusCode.RequestedRangeNotSatisfiable ||
                        (response.StatusCode == HttpStatusCode.PartialContent && !ValidRange(response, file.SizeBytes, offset, etag!))))
                    {
                        File.Delete(partial);
                        File.Delete(validator);
                        inlineSha?.Dispose();
                        inlineSha = null;
                        inlineShaBytes = 0;
                        continue;
                    }
                    CheckStatus(response);
                    if (response.StatusCode == HttpStatusCode.OK)
                    {
                        offset = 0;
                        throttler.ForceReport(0);
                        File.Delete(partial);
                        File.Delete(validator);
                        inlineSha?.Dispose();
                        inlineSha = needSha ? IncrementalHash.CreateHash(HashAlgorithmName.SHA256) : null;
                        inlineShaBytes = 0;
                        if (response.Headers.ETag is { IsWeak: false, Tag: not "*" } strongTag)
                            await File.WriteAllTextAsync(validator, strongTag.ToString(), token);
                    }
                    else if (response.StatusCode != HttpStatusCode.PartialContent || offset == 0)
                    {
                        throw new InvalidDataException($"Unexpected payload status: {(int)response.StatusCode}.");
                    }
                    else if (inlineSha is not null && inlineShaBytes != offset)
                    {
                        // Pre-existing .part resumed from another run or mismatched offset; compute SHA from disk after transfer.
                        inlineSha.Dispose();
                        inlineSha = null;
                        inlineShaBytes = 0;
                    }

                    long remaining = file.SizeBytes - offset;
                    if (response.Content.Headers.ContentEncoding.Any(value => value != "identity") ||
                        (response.Content.Headers.ContentLength is long length && length != remaining))
                        throw new InvalidDataException($"Unexpected payload encoding or length for {file.RelativePath}.");

                    await using var input = await response.Content.ReadAsStreamAsync(token);
                    await using var output = new FileStream(partial, FileMode.Append, FileAccess.Write, FileShare.None,
                        64 * 1024, useAsync: true);
                    byte[] buffer = ArrayPool<byte>.Shared.Rent(TransferBufferSize);
                    try
                    {
                        speed.StartConnection();
                        int read;
                        while ((read = await ReadPayloadAsync(input, buffer.AsMemory(0, TransferBufferSize), token)) != 0)
                        {
                            if (read > remaining)
                            {
                                output.Close();
                                File.Delete(partial);
                                File.Delete(validator);
                                throw new InvalidDataException($"Payload exceeds manifest size: {file.RelativePath}.");
                            }
                            await output.WriteAsync(buffer.AsMemory(0, read), token);
                            if (inlineSha is not null)
                            {
                                inlineSha.AppendData(buffer, 0, read);
                                inlineShaBytes += read;
                            }
                            remaining -= read;
                            if (reconnecting)
                            {
                                reportRetry(null);
                                reconnecting = false;
                            }
                            throttler.Report(file.SizeBytes - remaining);
                            token.ThrowIfCancellationRequested();
                            if (remaining > 0 && speed.Record(read))
                            {
                                throttler.Flush();
                                string message = $"Download stalled at low speed: {file.RelativePath}.";
                                if (speed.ReconnectsExhausted)
                                    throw new LowSpeedFailureException($"{message} Retry when the connection improves.");
                                throw new RetryableException(message, lowSpeed: true);
                            }
                            timeout.CancelAfter(ReadTimeout);
                        }
                    }
                    finally
                    {
                        ArrayPool<byte>.Shared.Return(buffer);
                        throttler.Flush();
                    }

                    if (remaining != 0)
                        throw new RetryableException($"Incomplete payload: {file.RelativePath}.");
                    await output.FlushAsync(token);
                    return true;
                }
            }, ct, retry =>
            {
                throttler.Flush();
                reconnecting = true;
                reportRetry(retry);
            }, retryClock);

            bool usedInlineSha = false;
            if (needSha)
            {
                string actualSha;
                if (inlineSha is not null && inlineShaBytes == file.SizeBytes)
                {
                    actualSha = Convert.ToHexString(inlineSha.GetHashAndReset()).ToLowerInvariant();
                    usedInlineSha = true;
                }
                else
                {
                    actualSha = await BinaryInstaller.ComputeSha256Async(partial, ct);
                }

                if (actualSha != file.ExpectedSha256)
                {
                    File.Delete(partial);
                    File.Delete(validator);
                    throw new InvalidDataException($"SHA-256 mismatch for {file.RelativePath}.");
                }
            }

            return usedInlineSha;
        }
        finally
        {
            inlineSha?.Dispose();
        }
    }

    private static async Task<SegmentedMeta?> TryInitializeSegmentedAsync(
        HttpClient http,
        OnlineManifestFile file,
        string partial,
        string metaPath,
        string metaTmp,
        int segmentCount,
        CancellationToken ct)
    {
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
            timeout.CancelAfter(ReadTimeout);
            using var headRequest = Request(file.DownloadUrl, HttpMethod.Head);
            using var response = await http.SendAsync(headRequest, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
            if (!response.IsSuccessStatusCode)
                return null;

            bool acceptsBytes = response.Headers.AcceptRanges.Any(v =>
                v.Equals("bytes", StringComparison.OrdinalIgnoreCase));
            if (!acceptsBytes)
                return null;

            if (response.Content.Headers.ContentEncoding.Any(v =>
                !v.Equals("identity", StringComparison.OrdinalIgnoreCase)))
                return null;

            if (response.Content.Headers.ContentLength is long contentLength && contentLength != file.SizeBytes)
                return null;

            string? etag = response.Headers.ETag is { IsWeak: false, Tag: not "*" } strong
                ? strong.ToString()
                : null;
            if (etag is null && file.ExpectedSha256.Length == 0)
                return null;

            int effectiveSegments = (int)Math.Min(segmentCount, Math.Max(1L, file.SizeBytes / (64 * 1024)));
            if (effectiveSegments <= 1)
                return null;

            var segments = new SegmentState[effectiveSegments];
            long baseChunk = file.SizeBytes / effectiveSegments;
            long pos = 0;
            for (int i = 0; i < effectiveSegments; i++)
            {
                long end = i == effectiveSegments - 1 ? file.SizeBytes - 1 : pos + baseChunk - 1;
                segments[i] = new SegmentState { Start = pos, End = end, CompletedBytes = 0 };
                pos = end + 1;
            }

            using (var fs = new FileStream(partial, FileMode.Create, FileAccess.Write, FileShare.None))
                fs.SetLength(file.SizeBytes);

            var meta = new SegmentedMeta
            {
                TotalSize = file.SizeBytes,
                ETag = etag,
                Segments = segments,
            };
            PersistMeta(meta, metaPath, metaTmp);
            return meta;
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            throw;
        }
        catch
        {
            TryDeleteFile(partial);
            TryDeleteFile(metaPath);
            TryDeleteFile(metaTmp);
            return null;
        }
    }

    private static SegmentedMeta? TryLoadValidMeta(string metaPath, string partial, long expectedSize)
    {
        try
        {
            if (!File.Exists(partial) || new FileInfo(partial).Length != expectedSize)
                return null;
            SegmentedMeta? meta = JsonSerializer.Deserialize<SegmentedMeta>(File.ReadAllBytes(metaPath));
            if (meta is null || meta.TotalSize != expectedSize || meta.Segments is null || meta.Segments.Length < 2)
                return null;
            if (meta.ETag is not null &&
                (!EntityTagHeaderValue.TryParse(meta.ETag, out var parsed) || parsed.IsWeak || parsed.Tag == "*"))
                return null;

            long expectedStart = 0;
            foreach (SegmentState seg in meta.Segments)
            {
                if (seg is null || seg.Start != expectedStart || seg.End < seg.Start || seg.End >= expectedSize)
                    return null;
                long segLen = seg.End - seg.Start + 1;
                if (seg.CompletedBytes < 0 || seg.CompletedBytes > segLen)
                    return null;
                expectedStart = seg.End + 1;
            }
            return expectedStart == expectedSize ? meta : null;
        }
        catch
        {
            return null;
        }
    }

    private static void PersistMeta(SegmentedMeta meta, string metaPath, string metaTmp)
    {
        byte[] json = JsonSerializer.SerializeToUtf8Bytes(meta);
        File.WriteAllBytes(metaTmp, json);
        File.Move(metaTmp, metaPath, overwrite: true);
    }

    private static async Task DownloadSegmentedAsync(
        HttpClient http,
        OnlineManifestFile file,
        string partial,
        string metaPath,
        string metaTmp,
        SegmentedMeta meta,
        ProgressThrottler throttler,
        CancellationToken ct,
        Action<OnlineInstallRetry?> reportRetry,
        TimeProvider retryClock)
    {
        EntityTagHeaderValue? etag = meta.ETag is not null && EntityTagHeaderValue.TryParse(meta.ETag, out var parsed)
            ? parsed
            : null;
        long totalDownloaded = 0;
        foreach (SegmentState seg in meta.Segments)
            totalDownloaded += seg.CompletedBytes;
        throttler.ForceReport(totalDownloaded);

        object metaLock = new();
        long lastMetaSaveTs = Stopwatch.GetTimestamp();
        void SaveMeta(bool force)
        {
            long now = Stopwatch.GetTimestamp();
            if (!force && Stopwatch.GetElapsedTime(Volatile.Read(ref lastMetaSaveTs), now) < MetaPersistInterval)
                return;
            lock (metaLock)
            {
                if (!force && Stopwatch.GetElapsedTime(lastMetaSaveTs, now) < MetaPersistInterval)
                    return;
                try
                {
                    PersistMeta(meta, metaPath, metaTmp);
                    Volatile.Write(ref lastMetaSaveTs, now);
                }
                catch
                {
                }
            }
        }

        object speedLock = new();
        var speed = new LowSpeedDetector();
        speed.StartConnection();

        using var segCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        Exception? fatalError = null;
        FallbackToSingleStreamException? fallbackError = null;
        int activeRetries = 0;
        bool completedAll = false;

        try
        {
            using SafeFileHandle handle = File.OpenHandle(
                partial, FileMode.Open, FileAccess.Write, FileShare.Read, FileOptions.Asynchronous);

            var tasks = new List<Task>(meta.Segments.Length);
            for (int i = 0; i < meta.Segments.Length; i++)
            {
                SegmentState segment = meta.Segments[i];
                if (segment.Start + segment.CompletedBytes > segment.End)
                    continue;

                tasks.Add(Task.Run(async () =>
                {
                    bool segmentReconnecting = false;
                    try
                    {
                        await RetryAsync(async timeout =>
                        {
                            CancellationToken token = timeout.Token;
                            long completed = Volatile.Read(ref segment.Completed);
                            long from = segment.Start + completed;
                            long to = segment.End;
                            if (from > to)
                                return true;

                            long remaining = to - from + 1;
                            using var request = Request(file.DownloadUrl);
                            request.Headers.Range = new RangeHeaderValue(from, to);
                            if (etag is not null)
                                request.Headers.IfRange = new RangeConditionHeaderValue(etag);

                            using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, token);
                            if (response.StatusCode == HttpStatusCode.OK ||
                                response.StatusCode == HttpStatusCode.RequestedRangeNotSatisfiable)
                            {
                                throw new FallbackToSingleStreamException(
                                    $"Server returned {(int)response.StatusCode} for segmented Range request.");
                            }
                            CheckStatus(response);
                            if (response.StatusCode != HttpStatusCode.PartialContent ||
                                !ValidSegmentRange(response, file.SizeBytes, from, to, etag))
                            {
                                throw new FallbackToSingleStreamException(
                                    $"Invalid Content-Range response for segmented download of {file.RelativePath}.");
                            }
                            if (response.Content.Headers.ContentEncoding.Any(v => v != "identity") ||
                                (response.Content.Headers.ContentLength is long contentLen && contentLen != remaining))
                            {
                                throw new FallbackToSingleStreamException(
                                    $"Unexpected segment encoding or length for {file.RelativePath}.");
                            }

                            await using Stream input = await response.Content.ReadAsStreamAsync(token);
                            byte[] buffer = ArrayPool<byte>.Shared.Rent(TransferBufferSize);
                            long writePos = from;
                            try
                            {
                                int read;
                                while ((read = await ReadPayloadAsync(input, buffer.AsMemory(0, TransferBufferSize), token)) != 0)
                                {
                                    if (read > remaining)
                                        throw new FallbackToSingleStreamException($"Segment payload exceeds expected range: {file.RelativePath}.");

                                    await RandomAccess.WriteAsync(handle, buffer.AsMemory(0, read), writePos, token);
                                    writePos += read;
                                    remaining -= read;
                                    Interlocked.Add(ref segment.Completed, read);
                                    long aggregate = Interlocked.Add(ref totalDownloaded, read);

                                    if (segmentReconnecting)
                                    {
                                        segmentReconnecting = false;
                                        if (Interlocked.Decrement(ref activeRetries) == 0)
                                            reportRetry(null);
                                    }

                                    throttler.Report(aggregate);
                                    SaveMeta(force: false);
                                    token.ThrowIfCancellationRequested();

                                    bool stalled = false;
                                    bool exhausted = false;
                                    if (remaining > 0)
                                    {
                                        lock (speedLock)
                                        {
                                            if (speed.Record(read))
                                            {
                                                stalled = true;
                                                exhausted = speed.ReconnectsExhausted;
                                                if (!exhausted)
                                                    speed.StartConnection();
                                            }
                                        }
                                    }
                                    if (stalled)
                                    {
                                        string message = $"Download stalled at low speed: {file.RelativePath}.";
                                        if (exhausted)
                                            throw new LowSpeedFailureException($"{message} Retry when the connection improves.");
                                        throw new RetryableException(message, lowSpeed: true);
                                    }
                                    timeout.CancelAfter(ReadTimeout);
                                }
                            }
                            finally
                            {
                                ArrayPool<byte>.Shared.Return(buffer);
                            }

                            if (remaining != 0)
                                throw new RetryableException($"Incomplete segment payload: {file.RelativePath}.");
                            return true;
                        }, segCts.Token, retry =>
                        {
                            if (!segmentReconnecting)
                            {
                                segmentReconnecting = true;
                                Interlocked.Increment(ref activeRetries);
                            }
                            reportRetry(retry);
                        }, retryClock);
                    }
                    catch (FallbackToSingleStreamException ex)
                    {
                        Interlocked.CompareExchange(ref fallbackError, ex, null);
                        segCts.Cancel();
                    }
                    catch (OperationCanceledException) when (segCts.IsCancellationRequested)
                    {
                        // Cancelled due to user cancel/pause or sibling segment error.
                    }
                    catch (Exception ex)
                    {
                        Interlocked.CompareExchange(ref fatalError, ex, null);
                        segCts.Cancel();
                    }
                }, segCts.Token));
            }

            await Task.WhenAll(tasks);

            if (fallbackError is not null)
                throw fallbackError;
            if (fatalError is not null)
                throw fatalError;
            ct.ThrowIfCancellationRequested();

            completedAll = true;
        }
        finally
        {
            throttler.Flush();
            if (!completedAll && fallbackError is null)
                SaveMeta(force: true);
        }
    }

    private static bool ValidRange(HttpResponseMessage response, long size, long offset, EntityTagHeaderValue etag) =>
        response.Content.Headers.ContentRange is { Unit: "bytes" } range &&
        range.From == offset && range.To == size - 1 && range.Length == size &&
        (response.Headers.ETag is null || response.Headers.ETag.Equals(etag));

    private static bool ValidSegmentRange(HttpResponseMessage response, long totalSize, long from, long to, EntityTagHeaderValue? etag) =>
        response.Content.Headers.ContentRange is { Unit: "bytes" } range &&
        range.From == from && range.To == to && range.Length == totalSize &&
        (etag is null || response.Headers.ETag is null || response.Headers.ETag.Equals(etag));

    private static void TryDeleteFile(string path)
    {
        try { if (File.Exists(path)) File.Delete(path); }
        catch { }
    }

    private sealed class ProgressThrottler : IDisposable
    {
        private readonly Action<long> _sink;
        private readonly long _totalBytes;
        private readonly object _gate = new();
        private readonly Timer _timer;
        private long _latestBytes;
        private long _lastReportedBytes = -1;
        private long _lastReportTimestamp;
        private int _pending;
        private bool _disposed;

        public ProgressThrottler(Action<long> sink, long totalBytes)
        {
            _sink = sink;
            _totalBytes = totalBytes;
            _timer = new Timer(OnTimer, null, Timeout.Infinite, Timeout.Infinite);
        }

        public void Report(long bytes)
        {
            Volatile.Write(ref _latestBytes, bytes);
            long now = Stopwatch.GetTimestamp();
            long lastTs = Volatile.Read(ref _lastReportTimestamp);
            if (lastTs == 0 || bytes == 0 || bytes >= _totalBytes ||
                Stopwatch.GetElapsedTime(lastTs, now) >= ProgressThrottleInterval)
            {
                FlushCore(now, force: bytes == 0 || bytes >= _totalBytes);
                return;
            }

            if (Interlocked.Exchange(ref _pending, 1) == 0)
            {
                try { _timer.Change(ProgressThrottleInterval, Timeout.InfiniteTimeSpan); }
                catch (ObjectDisposedException) { }
            }
        }

        public void ForceReport(long bytes)
        {
            lock (_gate)
            {
                if (_disposed)
                    return;
                Volatile.Write(ref _latestBytes, bytes);
                Interlocked.Exchange(ref _pending, 0);
                _lastReportedBytes = bytes;
                Volatile.Write(ref _lastReportTimestamp, Stopwatch.GetTimestamp());
                _sink(bytes);
            }
        }

        public void Flush() => FlushCore(Stopwatch.GetTimestamp(), force: false);

        private void OnTimer(object? _)
        {
            if (Interlocked.Exchange(ref _pending, 0) == 1)
                FlushCore(Stopwatch.GetTimestamp(), force: false);
        }

        private void FlushCore(long now, bool force)
        {
            lock (_gate)
            {
                if (_disposed)
                    return;
                Interlocked.Exchange(ref _pending, 0);
                long latest = Volatile.Read(ref _latestBytes);
                if (!force && latest == _lastReportedBytes)
                    return;
                _lastReportedBytes = latest;
                Volatile.Write(ref _lastReportTimestamp, now);
                _sink(latest);
            }
        }

        public void Dispose()
        {
            lock (_gate)
            {
                if (_disposed)
                    return;
                if (Interlocked.Exchange(ref _pending, 0) == 1)
                {
                    long latest = Volatile.Read(ref _latestBytes);
                    if (latest != _lastReportedBytes)
                    {
                        _lastReportedBytes = latest;
                        _sink(latest);
                    }
                }
                _disposed = true;
            }
            _timer.Dispose();
        }
    }

    private sealed class LowSpeedDetector
    {
        private const long Threshold = 16 * 1024;
        private const long RecoveryThreshold = 32 * 1024;
        private const long RecoveryMinBytes = 128 * 1024;
        private const long GraceMs = 5_000;
        private const long SampleMs = 1_000;
        private static readonly long[] StallWindowsMs = [15_000, 30_000, 60_000];

        private readonly Stopwatch _clock = new();
        private long _windowStart, _windowBytes, _connectionBytes, _slowBytes;
        private long? _slowSince;
        private int _healthyWindows, _unrecoveredStalls;
        private bool _recovered, _pendingRecovery;

        public bool ReconnectsExhausted => _unrecoveredStalls >= StallWindowsMs.Length;

        public void StartConnection()
        {
            _windowStart = _windowBytes = _connectionBytes = _slowBytes = 0;
            _slowSince = null;
            _healthyWindows = 0;
            _recovered = _pendingRecovery = false;
            _clock.Restart();
        }

        public bool Record(int bytes)
        {
            long now = _clock.ElapsedMilliseconds;
            _windowBytes += bytes;
            _connectionBytes += bytes;
            long elapsed = now - _windowStart;
            if (elapsed < SampleMs)
                return false;

            long rate = _windowBytes * 1_000 / elapsed;
            bool recovery = rate >= RecoveryThreshold && _connectionBytes >= RecoveryMinBytes;
            if (now > GraceMs)
            {
                if (_slowSince is long since)
                {
                    _slowBytes += _windowBytes;
                    _healthyWindows = rate >= Threshold ? _healthyWindows + 1 : 0;
                    _pendingRecovery = _healthyWindows > 0 && (_pendingRecovery || recovery);
                    if (_slowBytes * 1_000 / (now - since) >= Threshold || _healthyWindows >= 2)
                        _slowSince = null;
                }
                else if (rate < Threshold)
                {
                    _slowSince = Math.Max(_windowStart, GraceMs);
                    _slowBytes = _windowBytes * (now - _slowSince.Value) / elapsed;
                    _healthyWindows = 0;
                    _pendingRecovery = false;
                }
            }

            _windowStart = now;
            _windowBytes = 0;
            if (_slowSince is not long slowSince)
            {
                if (!_recovered && (recovery || _pendingRecovery))
                {
                    _recovered = true;
                    _unrecoveredStalls = 0;
                }
                _pendingRecovery = false;
                return false;
            }

            if (now - slowSince < StallWindowsMs[_unrecoveredStalls])
                return false;
            _unrecoveredStalls++;
            return true;
        }
    }

    private static async ValueTask<int> ReadPayloadAsync(Stream input, Memory<byte> buffer, CancellationToken ct)
    {
        try { return await input.ReadAsync(buffer, ct); }
        catch (IOException ex) { throw new RetryableException(ex.Message, inner: ex); }
    }

    private static void CheckStatus(HttpResponseMessage response)
    {
        int status = (int)response.StatusCode;
        if (status is 408 or 429 || status >= 500)
        {
            var retryAfter = response.Headers.RetryAfter;
            throw new RetryableException($"HTTP {status} ({response.ReasonPhrase}).",
                retryAfter?.Delta ?? retryAfter?.Date - DateTimeOffset.UtcNow);
        }
        response.EnsureSuccessStatusCode();
    }

    internal sealed class LowSpeedFailureException(string message, Exception? inner = null)
        : IOException(message, inner);

    private sealed class FallbackToSingleStreamException(string message)
        : IOException(message);

    private sealed class RetryableException(string message, TimeSpan? delay = null, Exception? inner = null,
        bool lowSpeed = false)
        : IOException(message, inner)
    {
        public TimeSpan? Delay { get; } = delay;
        public bool LowSpeed { get; } = lowSpeed;
    }

    private static async Task<T> RetryAsync<T>(Func<CancellationTokenSource, Task<T>> operation, CancellationToken ct,
        Action<OnlineInstallRetry>? reportRetry, TimeProvider? retryClock = null)
    {
        var clock = retryClock ?? TimeProvider.System;
        for (int attempt = 0; ; attempt++)
        {
            ct.ThrowIfCancellationRequested();
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
            timeout.CancelAfter(ReadTimeout);
            try
            {
                return await operation(timeout);
            }
            catch (Exception ex) when (!ct.IsCancellationRequested &&
                (ex is RetryableException or HttpIOException or OperationCanceledException ||
                 ex is HttpRequestException { StatusCode: null }))
            {
                if (attempt == MaxRetries)
                {
                    if (ex is RetryableException { LowSpeed: true })
                        throw new LowSpeedFailureException($"{ex.Message} Retry when the connection improves.", ex);
                    throw new IOException("Download retries exhausted. Retry when the connection is available.", ex);
                }
                var delay = (ex as RetryableException)?.Delay ?? TimeSpan.FromSeconds(1 << Math.Min(attempt, 5));
                reportRetry?.Invoke(new OnlineInstallRetry(attempt + 1,
                    ex is RetryableException { LowSpeed: true }, delay, clock));
                while (delay > TimeSpan.Zero)
                {
                    var slice = delay > TimeSpan.FromMinutes(1) ? TimeSpan.FromMinutes(1) : delay;
                    await Task.Delay(slice, clock, ct);
                    delay -= slice;
                }
            }
        }
    }
}
