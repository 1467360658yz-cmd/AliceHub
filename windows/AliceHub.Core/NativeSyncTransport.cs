using System.Net;
using System.Net.Http.Headers;
using System.Runtime.InteropServices;
using System.Text;

namespace AliceHub.Core;

internal sealed class NativeSyncTransport : IRemoteSaveTransport
{
    private const int ResultOk = 0;
    private const int ErrInvalid = -1;
    private const int ErrNotFound = -2;
    private const int ErrAuth = -3;
    private const int ErrConflict = -4;
    private const int ErrTooLarge = -5;
    private const int ErrCancelled = -6;
    private const int ErrUnsupported = -7;
    private const int DefaultTimeoutMs = 15_000;
    private const int ErrBufSize = 512;
    private const int MetaBufSize = 256;

    private readonly SyncProtocol protocol;
    private readonly string serverUrl;
    private readonly string username;
    private readonly string password;
    private readonly string remotePath;
    private readonly string smbDomain;
    private readonly string sshPrivateKey;
    private readonly bool tlsInsecure;
    private readonly object syncLock = new();
    private IntPtr session;
    private bool disposed;

    public string Root { get; }
    public string StateScope { get; }
    public bool RequiresStrongEtagForUpdate => false;

    public NativeSyncTransport(WebDavEndpoint config)
    {
        if (!SyncProtocolInfo.TryNormalizeEndpoint(config, out string normalizedServer, out string root, out string stateScope))
            throw new ArgumentException($"Invalid {SyncProtocolInfo.DisplayName(config?.Protocol ?? SyncProtocol.WebDav)} settings.");
        if (config!.Protocol == SyncProtocol.WebDav)
            throw new ArgumentException("WebDAV uses WebDavClient.");
        protocol = config.Protocol;
        serverUrl = normalizedServer;
        username = config.User.Trim();
        password = config.Password;
        remotePath = root.Length == 0 ? "/" : "/" + root;
        smbDomain = config.SmbDomain.Trim();
        sshPrivateKey = config.SshPrivateKey;
        tlsInsecure = config.TlsInsecure;
        Root = root;
        StateScope = stateScope;
    }

    internal static bool IsProtocolSupported(SyncProtocol proto)
    {
        if (proto == SyncProtocol.WebDav)
            return true;
        try { return Native.alice_sync_protocol_is_supported((int)proto); }
        catch (DllNotFoundException) { return false; }
    }

    internal static bool TryNormalizeUrlViaNative(SyncProtocol proto, string raw, out string normalized)
    {
        normalized = "";
        byte[] buf = new byte[512];
        bool ok = Native.alice_sync_normalize_url((int)proto, raw, buf, (nuint)buf.Length);
        if (!ok)
            return false;
        normalized = ReadNullTerminatedUtf8(buf);
        return true;
    }

    internal static Task TestConnectionAsync(WebDavEndpoint config, CancellationToken ct)
    {
        if (!SyncProtocolInfo.TryNormalizeEndpoint(config, out string normalizedServer, out string root, out _))
            throw new ArgumentException($"Invalid {SyncProtocolInfo.DisplayName(config?.Protocol ?? SyncProtocol.WebDav)} settings.");
        return Task.Run(() =>
        {
            ct.ThrowIfCancellationRequested();
            byte[] errBuf = new byte[ErrBufSize];
            Native.CancelCallback cancelCb = _ => ct.IsCancellationRequested;
            int rc;
            try
            {
                rc = Native.alice_sync_test_params(
                    (int)config!.Protocol,
                    normalizedServer,
                    config.User.Trim(),
                    config.Password,
                    root.Length == 0 ? "/" : "/" + root,
                    config.SmbDomain.Trim(),
                    config.SshPrivateKey,
                    config.TlsInsecure,
                    DefaultTimeoutMs,
                    cancelCb,
                    IntPtr.Zero,
                    errBuf,
                    (nuint)errBuf.Length);
            }
            catch (DllNotFoundException ex)
            {
                throw MissingDllException(ex);
            }
            finally
            {
                GC.KeepAlive(cancelCb);
            }
            if (rc != ResultOk)
                throw MapError(rc, ReadNullTerminatedUtf8(errBuf));
        }, ct);
    }

    public Task<IReadOnlyList<WebDavEntry>?> ListAsync(string path, CancellationToken ct) =>
        Task.Run<IReadOnlyList<WebDavEntry>?>(() =>
        {
            lock (syncLock)
            {
                ct.ThrowIfCancellationRequested();
                IntPtr sess = EnsureSessionLocked(ct);
                IntPtr listPtr = Native.alice_sync_entry_list_new();
                if (listPtr == IntPtr.Zero)
                    throw new IOException("Out of memory listing remote directory.");
                byte[] errBuf = new byte[ErrBufSize];
                Native.CancelCallback cancelCb = _ => ct.IsCancellationRequested;
                try
                {
                    int rc = Native.alice_sync_list_dir(
                        sess, path, "", listPtr, cancelCb, IntPtr.Zero, errBuf, (nuint)errBuf.Length);
                    if (rc == ErrNotFound)
                        return null;
                    if (rc != ResultOk)
                        throw MapError(rc, ReadNullTerminatedUtf8(errBuf));

                    nuint count = Native.alice_sync_entry_list_count(listPtr);
                    var items = new List<WebDavEntry>(checked((int)count));
                    for (nuint i = 0; i < count; i++)
                    {
                        if (!Native.alice_sync_entry_list_get(
                            listPtr, i, out IntPtr namePtr, out _, out bool isDir,
                            out long size, out long mtimeSec, out IntPtr metaPtr))
                            continue;
                        string name = Marshal.PtrToStringUTF8(namePtr) ?? "";
                        if (!WebDavClient.SafeSegment(name) || WebDavSaveSync.Ignore(name))
                            continue;
                        string meta = Marshal.PtrToStringUTF8(metaPtr) ?? "";
                        EntityTagHeaderValue? etag = null;
                        if (!isDir && meta.Length > 0 && EntityTagHeaderValue.TryParse($"\"{meta}\"", out var parsed) &&
                            parsed.Tag != "*")
                            etag = parsed;
                        string? lastModified = !isDir && mtimeSec > 0
                            ? DateTimeOffset.FromUnixTimeSeconds(mtimeSec).ToString("R")
                            : null;
                        items.Add(new WebDavEntry(name, isDir, isDir || size < 0 ? null : size, etag, lastModified));
                    }
                    return items;
                }
                finally
                {
                    GC.KeepAlive(cancelCb);
                    Native.alice_sync_entry_list_destroy(listPtr);
                }
            }
        }, ct);

    public Task EnsureAsync(string path, CancellationToken ct) =>
        Task.Run(() =>
        {
            lock (syncLock)
            {
                ct.ThrowIfCancellationRequested();
                IntPtr sess = EnsureSessionLocked(ct);
                if (string.IsNullOrEmpty(path))
                    return;
                byte[] errBuf = new byte[ErrBufSize];
                Native.CancelCallback cancelCb = _ => ct.IsCancellationRequested;
                try
                {
                    int rc = Native.alice_sync_ensure_dir(
                        sess, path, cancelCb, IntPtr.Zero, errBuf, (nuint)errBuf.Length);
                    if (rc != ResultOk)
                        throw MapError(rc, ReadNullTerminatedUtf8(errBuf));
                }
                finally
                {
                    GC.KeepAlive(cancelCb);
                }
            }
        }, ct);

    public Task<byte[]> DownloadAsync(string path, WebDavEntry entry, CancellationToken ct) =>
        Task.Run(() =>
        {
            lock (syncLock)
            {
                ct.ThrowIfCancellationRequested();
                IntPtr sess = EnsureSessionLocked(ct);
                byte[] errBuf = new byte[ErrBufSize];
                Native.CancelCallback cancelCb = _ => ct.IsCancellationRequested;
                IntPtr dataPtr = IntPtr.Zero;
                try
                {
                    int rc = Native.alice_sync_download(
                        sess, path, (nuint)WebDavClient.MaxFileBytes,
                        out dataPtr, out nuint dataLen,
                        cancelCb, IntPtr.Zero, errBuf, (nuint)errBuf.Length);
                    if (rc != ResultOk)
                        throw MapError(rc, ReadNullTerminatedUtf8(errBuf));
                    int len = checked((int)dataLen);
                    if (len == 0)
                        return Array.Empty<byte>();
                    byte[] result = new byte[len];
                    Marshal.Copy(dataPtr, result, 0, len);
                    return result;
                }
                finally
                {
                    GC.KeepAlive(cancelCb);
                    if (dataPtr != IntPtr.Zero)
                        Native.alice_sync_free(dataPtr);
                }
            }
        }, ct);

    public Task<WebDavUploadResult> UploadAsync(string path, byte[] bytes, EntityTagHeaderValue? etag,
        CancellationToken ct, bool forceOverwrite = false)
    {
        if (bytes.Length > WebDavClient.MaxFileBytes)
            throw new IOException("The save exceeds the 64 MB size limit.");

        return Task.Run(() =>
        {
            lock (syncLock)
            {
                ct.ThrowIfCancellationRequested();
                IntPtr sess = EnsureSessionLocked(ct);

                string? expectedMeta = null;
                if (!forceOverwrite && etag is { IsWeak: false })
                {
                    string tag = etag.Tag;
                    if (tag.Length >= 2 && tag[0] == '"' && tag[^1] == '"')
                        tag = tag[1..^1];
                    if (tag.Length > 0 && tag != "*")
                        expectedMeta = tag;
                }
                bool createOnly = !forceOverwrite && etag is null;

                byte[] metaBuf = new byte[MetaBufSize];
                byte[] errBuf = new byte[ErrBufSize];
                Native.CancelCallback cancelCb = _ => ct.IsCancellationRequested;
                try
                {
                    int rc = Native.alice_sync_upload_flat(
                        sess,
                        path,
                        bytes.Length == 0 ? Array.Empty<byte>() : bytes,
                        (nuint)bytes.Length,
                        expectedMeta,
                        createOnly,
                        metaBuf,
                        (nuint)metaBuf.Length,
                        out long outMtime,
                        cancelCb,
                        IntPtr.Zero,
                        errBuf,
                        (nuint)errBuf.Length);
                    if (rc == ErrConflict)
                        return new WebDavUploadResult(false);
                    if (rc != ResultOk)
                        throw MapError(rc, ReadNullTerminatedUtf8(errBuf));

                    string outMeta = ReadNullTerminatedUtf8(metaBuf);
                    string? resultEtag = outMeta.Length > 0 ? $"\"{outMeta}\"" : null;
                    string? resultLastModified = outMtime > 0
                        ? DateTimeOffset.FromUnixTimeSeconds(outMtime).ToString("R")
                        : null;
                    return new WebDavUploadResult(true, resultEtag, resultLastModified);
                }
                finally
                {
                    GC.KeepAlive(cancelCb);
                }
            }
        }, ct);
    }

    public void Dispose()
    {
        lock (syncLock)
        {
            disposed = true;
            if (session != IntPtr.Zero)
            {
                Native.alice_sync_session_close(session);
                session = IntPtr.Zero;
            }
        }
    }

    private IntPtr EnsureSessionLocked(CancellationToken ct)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        if (session != IntPtr.Zero)
            return session;

        byte[] errBuf = new byte[ErrBufSize];
        Native.CancelCallback cancelCb = _ => ct.IsCancellationRequested;
        int openRc;
        IntPtr opened;
        try
        {
            opened = Native.alice_sync_session_open_params(
                (int)protocol,
                serverUrl,
                username,
                password,
                remotePath,
                smbDomain,
                sshPrivateKey,
                tlsInsecure,
                DefaultTimeoutMs,
                cancelCb,
                IntPtr.Zero,
                out openRc,
                errBuf,
                (nuint)errBuf.Length);
        }
        catch (DllNotFoundException ex)
        {
            throw MissingDllException(ex);
        }
        finally
        {
            GC.KeepAlive(cancelCb);
        }

        if (opened == IntPtr.Zero)
            throw MapError(openRc == ResultOk ? -8 : openRc, ReadNullTerminatedUtf8(errBuf));

        session = opened;
        return session;
    }

    private static Exception MissingDllException(DllNotFoundException ex) =>
        new InvalidOperationException(
            "The multi-protocol sync library (alicehub_sync_transport.dll) is missing. Reinstall AliceHub and try again.", ex);

    private static Exception MapError(int rc, string detail)
    {
        string msg = string.IsNullOrWhiteSpace(detail) ? $"Sync transport error ({rc})." : detail;
        return rc switch
        {
            ErrCancelled => new OperationCanceledException(msg),
            ErrAuth => new HttpRequestException(msg, null, HttpStatusCode.Unauthorized),
            ErrConflict => new HttpRequestException(msg, null, HttpStatusCode.Conflict),
            ErrInvalid => new ArgumentException(msg),
            ErrTooLarge => new IOException(msg),
            ErrUnsupported => new InvalidOperationException(msg),
            _ when msg.Contains("timed out", StringComparison.OrdinalIgnoreCase) ||
                   msg.Contains("timeout", StringComparison.OrdinalIgnoreCase) => new TimeoutException(msg),
            _ => new HttpRequestException(msg),
        };
    }

    private static string ReadNullTerminatedUtf8(byte[] buf)
    {
        int len = Array.IndexOf(buf, (byte)0);
        if (len < 0) len = buf.Length;
        return len == 0 ? "" : Encoding.UTF8.GetString(buf, 0, len);
    }

    private static class Native
    {
        private const string Library = NativeDllLoader.SyncLibrary;

        static Native() => NativeDllLoader.EnsureRegistered();

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        [return: MarshalAs(UnmanagedType.I1)]
        internal delegate bool CancelCallback(IntPtr ctx);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        [return: MarshalAs(UnmanagedType.I1)]
        internal static extern bool alice_sync_protocol_is_supported(int proto);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        [return: MarshalAs(UnmanagedType.I1)]
        internal static extern bool alice_sync_normalize_url(
            int proto,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string raw,
            [Out] byte[] outBuf,
            nuint outCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int alice_sync_test_params(
            int protocol,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string serverUrl,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string username,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string password,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string remotePath,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string smbDomain,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string sshPrivateKey,
            [MarshalAs(UnmanagedType.I1)] bool tlsInsecure,
            int timeoutMs,
            CancelCallback? cancelFn,
            IntPtr cancelCtx,
            [Out] byte[] err,
            nuint errCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr alice_sync_session_open_params(
            int protocol,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string serverUrl,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string username,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string password,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string remotePath,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string smbDomain,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string sshPrivateKey,
            [MarshalAs(UnmanagedType.I1)] bool tlsInsecure,
            int timeoutMs,
            CancelCallback? cancelFn,
            IntPtr cancelCtx,
            out int outRc,
            [Out] byte[] err,
            nuint errCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void alice_sync_session_close(IntPtr sess);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr alice_sync_entry_list_new();

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void alice_sync_entry_list_destroy(IntPtr list);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern nuint alice_sync_entry_list_count(IntPtr list);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        [return: MarshalAs(UnmanagedType.I1)]
        internal static extern bool alice_sync_entry_list_get(
            IntPtr list,
            nuint index,
            out IntPtr outName,
            out IntPtr outRelPath,
            [MarshalAs(UnmanagedType.I1)] out bool outIsDir,
            out long outSize,
            out long outMtimeSec,
            out IntPtr outMetaTag);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int alice_sync_list_dir(
            IntPtr sess,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string relDir,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string parentRel,
            IntPtr outList,
            CancelCallback? cancelFn,
            IntPtr cancelCtx,
            [Out] byte[] err,
            nuint errCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int alice_sync_ensure_dir(
            IntPtr sess,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string relDir,
            CancelCallback? cancelFn,
            IntPtr cancelCtx,
            [Out] byte[] err,
            nuint errCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int alice_sync_download(
            IntPtr sess,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string relPath,
            nuint maxBytes,
            out IntPtr outData,
            out nuint outLen,
            CancelCallback? cancelFn,
            IntPtr cancelCtx,
            [Out] byte[] err,
            nuint errCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int alice_sync_upload_flat(
            IntPtr sess,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string relPath,
            byte[] data,
            nuint len,
            [MarshalAs(UnmanagedType.LPUTF8Str)] string? expectedMetaTag,
            [MarshalAs(UnmanagedType.I1)] bool createOnly,
            [Out] byte[] outMetaTag,
            nuint outMetaCap,
            out long outMtimeSec,
            CancelCallback? cancelFn,
            IntPtr cancelCtx,
            [Out] byte[] err,
            nuint errCap);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void alice_sync_free(IntPtr ptr);
    }
}
