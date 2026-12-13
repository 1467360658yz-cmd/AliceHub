using System.Diagnostics;
using System.Net;
using System.Net.Http.Headers;

namespace AliceHub.Core;

internal static class OnlineTransfer
{
    private const string UserAgent =
        "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Mobile Safari/537.36";
    private const int MaxRetries = 8;
    private static readonly TimeSpan ReadTimeout = TimeSpan.FromSeconds(15);

    private static HttpRequestMessage Request(string url)
    {
        var request = new HttpRequestMessage(HttpMethod.Get, url);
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

    public static async Task DownloadAsync(HttpClient http, OnlineManifestFile file, string path,
        Action<long> reportBytes, CancellationToken ct, Action<OnlineInstallRetry?> reportRetry, TimeProvider retryClock)
    {
        if (File.Exists(path) && file.ExpectedSha256.Length != 0 &&
            new FileInfo(path).Length == file.SizeBytes &&
            await BinaryInstaller.ComputeSha256Async(path, ct) == file.ExpectedSha256)
        {
            reportBytes(file.SizeBytes);
            return;
        }

        File.Delete(path);
        string partial = path + ".part";
        string validator = path + ".etag";
        var speed = new LowSpeedDetector();
        bool reconnecting = false;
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
                reportBytes(offset);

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
                    continue;
                }
                CheckStatus(response);
                if (response.StatusCode == HttpStatusCode.OK)
                {
                    offset = 0;
                    reportBytes(0);
                    File.Delete(partial);
                    File.Delete(validator);
                    if (response.Headers.ETag is { IsWeak: false, Tag: not "*" } strongTag)
                        await File.WriteAllTextAsync(validator, strongTag.ToString(), token);
                }
                else if (response.StatusCode != HttpStatusCode.PartialContent || offset == 0)
                    throw new InvalidDataException($"Unexpected payload status: {(int)response.StatusCode}.");

                long remaining = file.SizeBytes - offset;
                if (response.Content.Headers.ContentEncoding.Any(value => value != "identity") ||
                    (response.Content.Headers.ContentLength is long length && length != remaining))
                    throw new InvalidDataException($"Unexpected payload encoding or length for {file.RelativePath}.");

                await using var input = await response.Content.ReadAsStreamAsync(token);
                await using var output = new FileStream(partial, FileMode.Append, FileAccess.Write, FileShare.None,
                    128 * 1024, useAsync: true);
                var buffer = new byte[128 * 1024];
                speed.StartConnection();
                int read;
                while ((read = await ReadPayloadAsync(input, buffer, token)) != 0)
                {
                    if (read > remaining)
                    {
                        output.Close();
                        File.Delete(partial);
                        File.Delete(validator);
                        throw new InvalidDataException($"Payload exceeds manifest size: {file.RelativePath}.");
                    }
                    await output.WriteAsync(buffer.AsMemory(0, read), token);
                    remaining -= read;
                    if (reconnecting)
                    {
                        reportRetry(null);
                        reconnecting = false;
                    }
                    reportBytes(file.SizeBytes - remaining);
                    token.ThrowIfCancellationRequested();
                    if (remaining > 0 && speed.Record(read))
                    {
                        string message = $"Download stalled at low speed: {file.RelativePath}.";
                        if (speed.ReconnectsExhausted)
                            throw new LowSpeedFailureException($"{message} Retry when the connection improves.");
                        throw new RetryableException(message, lowSpeed: true);
                    }
                    timeout.CancelAfter(ReadTimeout);
                }
                if (remaining != 0)
                    throw new RetryableException($"Incomplete payload: {file.RelativePath}.");
                await output.FlushAsync(token);
                return true;
            }
        }, ct, retry =>
        {
            reconnecting = true;
            reportRetry(retry);
        }, retryClock);

        if (file.ExpectedSha256.Length != 0 &&
            await BinaryInstaller.ComputeSha256Async(partial, ct) != file.ExpectedSha256)
        {
            File.Delete(partial);
            File.Delete(validator);
            throw new InvalidDataException($"SHA-256 mismatch for {file.RelativePath}.");
        }
        File.Move(partial, path);
        File.Delete(validator);
    }

    private static bool ValidRange(HttpResponseMessage response, long size, long offset, EntityTagHeaderValue etag) =>
        response.Content.Headers.ContentRange is { Unit: "bytes" } range &&
        range.From == offset && range.To == size - 1 && range.Length == size &&
        (response.Headers.ETag is null || response.Headers.ETag.Equals(etag));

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
