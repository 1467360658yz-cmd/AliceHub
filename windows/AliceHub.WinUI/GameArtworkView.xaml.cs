using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics.Imaging;
using Windows.Storage.Streams;

namespace AliceHub.WinUI;

public sealed partial class GameArtworkView : UserControl
{
    private const int MaxCachedPixelDimension = 256;
    private const int MaxDecodedDimension = 16384;
    private const long MaxDecodedPixelBytes = 64L * 1024 * 1024;
    private const int ArtworkCacheCapacity = 128;

    private readonly record struct ArtworkCacheKey(string Path, long LastWriteTicksUtc, int MaxDimension);
    private sealed record DecodedBitmap(int Width, int Height, byte[] BgraPixels);

    private sealed class ArtworkCacheKeyComparer : IEqualityComparer<ArtworkCacheKey>
    {
        public static readonly ArtworkCacheKeyComparer Instance = new();

        public bool Equals(ArtworkCacheKey x, ArtworkCacheKey y) =>
            x.LastWriteTicksUtc == y.LastWriteTicksUtc &&
            x.MaxDimension == y.MaxDimension &&
            string.Equals(x.Path, y.Path, StringComparison.OrdinalIgnoreCase);

        public int GetHashCode(ArtworkCacheKey obj) =>
            HashCode.Combine(
                StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Path),
                obj.LastWriteTicksUtc,
                obj.MaxDimension);
    }

    private static readonly object CacheLock = new();
    private static readonly Dictionary<ArtworkCacheKey, LinkedListNode<(ArtworkCacheKey Key, DecodedBitmap Bitmap)>> CacheMap =
        new(ArtworkCacheCapacity, ArtworkCacheKeyComparer.Instance);
    private static readonly LinkedList<(ArtworkCacheKey Key, DecodedBitmap Bitmap)> CacheLru = new();

    private CancellationTokenSource? _load;
    private (string? LookupId, string? LocalPath, string? ExtractedIconPath) _lastLookup;
    private ArtworkCacheKey? _loadedKey;

    public GameArtworkView()
    {
        InitializeComponent();
        Loaded += (_, _) => LoadArtwork();
        DataContextChanged += (_, _) =>
        {
            if (IsLoaded)
                LoadArtwork();
        };
        Unloaded += (_, _) => _load?.Cancel();
    }

    private async void LoadArtwork()
    {
        _load?.Cancel();
        using var source = new CancellationTokenSource();
        _load = source;
        try
        {
            await LoadArtworkAsync(source.Token);
        }
        catch (OperationCanceledException) when (source.IsCancellationRequested)
        {
            // The card was recycled or left the viewport.
        }
        finally
        {
            if (ReferenceEquals(_load, source))
                _load = null;
        }
    }

    private async Task LoadArtworkAsync(CancellationToken cancellation)
    {
        var lookup = DataContext switch
        {
            OnlineCatalogItem item => (item.Id, (string?)null, (string?)null),
            GameEntry game => (game.CatalogGameId ?? game.Id, game.CoverPath, game.ExtractedIconPath),
            UnifiedLibraryItem unified => (unified.ArtworkLookupId, unified.LocalCoverPath, unified.ExtractedIconPath),
            Pages.LibraryCardViewModel card => (card.Item.ArtworkLookupId, card.Item.LocalCoverPath, card.Item.ExtractedIconPath),
            _ => ((string?)null, (string?)null, (string?)null),
        };
        var (lookupId, localPath, extractedIconPath) = lookup;

        if (!Equals(lookup, _lastLookup))
        {
            _lastLookup = lookup;
            _loadedKey = null;
            ArtworkImage.Source = null;
            Placeholder.Visibility = Visibility.Visible;
        }

        if (lookupId is null && localPath is null && extractedIconPath is null)
        {
            _loadedKey = null;
            ArtworkImage.Source = null;
            Placeholder.Visibility = Visibility.Visible;
            return;
        }

        string? bundledPath = !string.IsNullOrWhiteSpace(lookupId)
            ? Path.Combine(AppContext.BaseDirectory, "Artwork", GameArtwork.GetBundledFileName(lookupId))
            : null;

        // Priority: explicit local cover -> bundled official artwork -> extracted PE EXE icon -> placeholder.
        string?[] candidates = [localPath, bundledPath, extractedIconPath];
        int nextIndex = 0;
        while (nextIndex < candidates.Length)
        {
            int start = nextIndex;
            (int Index, ArtworkCacheKey Key, DecodedBitmap Bitmap)? resolved = await GameArtwork.LoadAsync(
                token => ResolveFirstArtworkAsync(candidates, start, MaxCachedPixelDimension, token), cancellation);
            if (cancellation.IsCancellationRequested)
                return;
            if (resolved is null)
            {
                _loadedKey = null;
                ArtworkImage.Source = null;
                Placeholder.Visibility = Visibility.Visible;
                return;
            }

            nextIndex = resolved.Value.Index + 1;
            if (_loadedKey.HasValue && ArtworkCacheKeyComparer.Instance.Equals(_loadedKey.Value, resolved.Value.Key) &&
                ArtworkImage.Source is not null)
            {
                Placeholder.Visibility = Visibility.Collapsed;
                return;
            }

            try
            {
                DecodedBitmap decoded = resolved.Value.Bitmap;
                var wb = new WriteableBitmap(decoded.Width, decoded.Height);
                using (Stream pixelStream = wb.PixelBuffer.AsStream())
                {
                    pixelStream.Write(decoded.BgraPixels, 0, decoded.BgraPixels.Length);
                }
                wb.Invalidate();
                if (!cancellation.IsCancellationRequested)
                {
                    _loadedKey = resolved.Value.Key;
                    ArtworkImage.Source = wb;
                    Placeholder.Visibility = Visibility.Collapsed;
                }
                return;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or COMException or ArgumentException)
            {
                if (cancellation.IsCancellationRequested)
                    return;
            }
        }
    }

    private static async Task<(int Index, ArtworkCacheKey Key, DecodedBitmap Bitmap)?> ResolveFirstArtworkAsync(
        string?[] candidates,
        int startIndex,
        int maxDimension,
        CancellationToken cancellation)
    {
        for (int i = startIndex; i < candidates.Length; i++)
        {
            cancellation.ThrowIfCancellationRequested();
            string? path = candidates[i];
            if (string.IsNullOrWhiteSpace(path))
                continue;

            try
            {
                var info = new FileInfo(path);
                if (!info.Exists || info.Length == 0)
                    continue;

                var key = new ArtworkCacheKey(path, info.LastWriteTimeUtc.Ticks, maxDimension);
                if (TryGetCached(key, out DecodedBitmap? cached) && cached is not null)
                    return (i, key, cached);

                DecodedBitmap? decoded = await DecodeArtworkAsync(path, maxDimension, cancellation).ConfigureAwait(false);
                if (decoded is null)
                    continue;

                PutCached(key, decoded);
                return (i, key, decoded);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException or COMException)
            {
            }
        }

        return null;
    }

    private static bool TryGetCached(ArtworkCacheKey key, out DecodedBitmap? bitmap)
    {
        lock (CacheLock)
        {
            if (CacheMap.TryGetValue(key, out var node))
            {
                if (node != CacheLru.First)
                {
                    CacheLru.Remove(node);
                    CacheLru.AddFirst(node);
                }
                bitmap = node.Value.Bitmap;
                return true;
            }
        }

        bitmap = null;
        return false;
    }

    private static void PutCached(ArtworkCacheKey key, DecodedBitmap bitmap)
    {
        lock (CacheLock)
        {
            if (CacheMap.TryGetValue(key, out var existing))
            {
                existing.Value = (key, bitmap);
                if (existing != CacheLru.First)
                {
                    CacheLru.Remove(existing);
                    CacheLru.AddFirst(existing);
                }
                return;
            }

            var node = new LinkedListNode<(ArtworkCacheKey Key, DecodedBitmap Bitmap)>((key, bitmap));
            CacheLru.AddFirst(node);
            CacheMap[key] = node;

            while (CacheMap.Count > ArtworkCacheCapacity && CacheLru.Last is { } oldest)
            {
                CacheLru.RemoveLast();
                CacheMap.Remove(oldest.Value.Key);
            }
        }
    }

    private static async Task<DecodedBitmap?> DecodeArtworkAsync(string path, int maxDimension, CancellationToken cancellation)
    {
        if (Path.GetExtension(path).Equals(".webp", StringComparison.OrdinalIgnoreCase))
        {
            byte[] encoded = await File.ReadAllBytesAsync(path, cancellation).ConfigureAwait(false);
            cancellation.ThrowIfCancellationRequested();
            DecodedBitmap? webp = NativeWebP.Decode(encoded, maxDimension);
            if (webp is not null)
                return webp;

            // Clean fallback: try Windows WIC WebP codec if engines/libwebp*.dll is absent.
            return await DecodeWithWicAsync(path, maxDimension, cancellation).ConfigureAwait(false);
        }

        return await DecodeWithWicAsync(path, maxDimension, cancellation).ConfigureAwait(false);
    }

    private static async Task<DecodedBitmap?> DecodeWithWicAsync(string path, int maxDimension, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        using FileStream fileStream = File.OpenRead(path);
        using IRandomAccessStream randomAccess = fileStream.AsRandomAccessStream();
        BitmapDecoder decoder = await BitmapDecoder.CreateAsync(randomAccess).AsTask(cancellation).ConfigureAwait(false);

        uint srcW = decoder.PixelWidth;
        uint srcH = decoder.PixelHeight;
        if (srcW == 0 || srcH == 0 || srcW > MaxDecodedDimension || srcH > MaxDecodedDimension)
            return null;

        uint scaledW = srcW;
        uint scaledH = srcH;
        uint maxSrc = Math.Max(srcW, srcH);
        if (maxDimension > 0 && maxSrc > (uint)maxDimension)
        {
            double scale = (double)maxDimension / maxSrc;
            scaledW = Math.Max(1u, (uint)Math.Round(srcW * scale));
            scaledH = Math.Max(1u, (uint)Math.Round(srcH * scale));
        }

        var transform = new BitmapTransform
        {
            ScaledWidth = scaledW,
            ScaledHeight = scaledH,
            InterpolationMode = BitmapInterpolationMode.Fant,
        };
        PixelDataProvider provider = await decoder.GetPixelDataAsync(
            BitmapPixelFormat.Bgra8,
            BitmapAlphaMode.Premultiplied,
            transform,
            ExifOrientationMode.RespectExifOrientation,
            ColorManagementMode.ColorManageToSRgb).AsTask(cancellation).ConfigureAwait(false);
        byte[] pixels = provider.DetachPixelData();

        bool swapped = decoder.OrientedPixelWidth != decoder.PixelWidth;
        int finalW = (int)(swapped ? scaledH : scaledW);
        int finalH = (int)(swapped ? scaledW : scaledH);
        long expectedBytes = (long)finalW * finalH * 4L;
        if (finalW <= 0 || finalH <= 0 || pixels.Length != expectedBytes)
            return null;

        return new DecodedBitmap(finalW, finalH, pixels);
    }

    private static void PremultiplyBgraInPlace(byte[] bgra)
    {
        for (int i = 0; i <= bgra.Length - 4; i += 4)
        {
            byte a = bgra[i + 3];
            if (a == 255)
                continue;
            if (a == 0)
            {
                bgra[i] = 0;
                bgra[i + 1] = 0;
                bgra[i + 2] = 0;
                continue;
            }
            bgra[i] = (byte)((bgra[i] * a + 127) / 255);
            bgra[i + 1] = (byte)((bgra[i + 1] * a + 127) / 255);
            bgra[i + 2] = (byte)((bgra[i + 2] * a + 127) / 255);
        }
    }

    private static DecodedBitmap DownscalePremultipliedBgra(int srcW, int srcH, byte[] src, int maxDimension)
    {
        int maxSrc = Math.Max(srcW, srcH);
        if (maxDimension <= 0 || maxSrc <= maxDimension)
            return new DecodedBitmap(srcW, srcH, src);

        double scale = (double)maxDimension / maxSrc;
        int dstW = Math.Max(1, (int)Math.Round(srcW * scale));
        int dstH = Math.Max(1, (int)Math.Round(srcH * scale));
        byte[] dst = new byte[dstW * dstH * 4];

        double xRatio = (double)srcW / dstW;
        double yRatio = (double)srcH / dstH;
        for (int y = 0; y < dstH; y++)
        {
            double sy = (y + 0.5) * yRatio - 0.5;
            int y0 = Math.Clamp((int)Math.Floor(sy), 0, srcH - 1);
            int y1 = Math.Min(y0 + 1, srcH - 1);
            double fy = Math.Clamp(sy - y0, 0, 1);
            double iy = 1.0 - fy;

            int row0 = y0 * srcW * 4;
            int row1 = y1 * srcW * 4;
            int dstRow = y * dstW * 4;

            for (int x = 0; x < dstW; x++)
            {
                double sx = (x + 0.5) * xRatio - 0.5;
                int x0 = Math.Clamp((int)Math.Floor(sx), 0, srcW - 1);
                int x1 = Math.Min(x0 + 1, srcW - 1);
                double fx = Math.Clamp(sx - x0, 0, 1);
                double ix = 1.0 - fx;

                double w00 = ix * iy;
                double w10 = fx * iy;
                double w01 = ix * fy;
                double w11 = fx * fy;

                int p00 = row0 + x0 * 4;
                int p10 = row0 + x1 * 4;
                int p01 = row1 + x0 * 4;
                int p11 = row1 + x1 * 4;
                int d = dstRow + x * 4;

                dst[d] = (byte)Math.Clamp((int)Math.Round(src[p00] * w00 + src[p10] * w10 + src[p01] * w01 + src[p11] * w11), 0, 255);
                dst[d + 1] = (byte)Math.Clamp((int)Math.Round(src[p00 + 1] * w00 + src[p10 + 1] * w10 + src[p01 + 1] * w01 + src[p11 + 1] * w11), 0, 255);
                dst[d + 2] = (byte)Math.Clamp((int)Math.Round(src[p00 + 2] * w00 + src[p10 + 2] * w10 + src[p01 + 2] * w01 + src[p11 + 2] * w11), 0, 255);
                dst[d + 3] = (byte)Math.Clamp((int)Math.Round(src[p00 + 3] * w00 + src[p10 + 3] * w10 + src[p01 + 3] * w01 + src[p11 + 3] * w11), 0, 255);
            }
        }

        return new DecodedBitmap(dstW, dstH, dst);
    }

    private static class NativeWebP
    {
        private const uint LoadLibrarySearchDllLoadDir = 0x00000100;
        private const uint LoadLibrarySearchDefaultDirs = 0x00001000;

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int WebPGetInfoDelegate(byte[] data, nuint dataSize, out int width, out int height);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate IntPtr WebPDecodeBGRADelegate(byte[] data, nuint dataSize, out int width, out int height);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void WebPFreeDelegate(IntPtr ptr);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);

        private static readonly object InitLock = new();
        private static bool _initialized;
        private static WebPGetInfoDelegate? _getInfo;
        private static WebPDecodeBGRADelegate? _decodeBgra;
        private static WebPFreeDelegate? _free;

        public static DecodedBitmap? Decode(byte[] encoded, int maxDimension)
        {
            if (encoded.Length < 12)
                return null;
            EnsureInitialized();
            if (_getInfo is null || _decodeBgra is null || _free is null)
                return null;

            if (_getInfo(encoded, (nuint)encoded.Length, out int infoW, out int infoH) == 0)
                return null;
            if (infoW <= 0 || infoH <= 0 || infoW > MaxDecodedDimension || infoH > MaxDecodedDimension)
                return null;
            long expectedBytes = (long)infoW * infoH * 4L;
            if (expectedBytes <= 0 || expectedBytes > MaxDecodedPixelBytes)
                return null;

            IntPtr ptr = _decodeBgra(encoded, (nuint)encoded.Length, out int width, out int height);
            if (ptr == IntPtr.Zero)
                return null;
            try
            {
                if (width <= 0 || height <= 0 || width > MaxDecodedDimension || height > MaxDecodedDimension)
                    return null;
                long byteCount = (long)width * height * 4L;
                if (byteCount <= 0 || byteCount > MaxDecodedPixelBytes)
                    return null;
                byte[] pixels = new byte[(int)byteCount];
                Marshal.Copy(ptr, pixels, 0, pixels.Length);
                PremultiplyBgraInPlace(pixels);
                return DownscalePremultipliedBgra(width, height, pixels, maxDimension);
            }
            finally
            {
                _free(ptr);
            }
        }

        private static void EnsureInitialized()
        {
            if (_initialized)
                return;
            lock (InitLock)
            {
                if (_initialized)
                    return;
                try
                {
                    TryLoadAndBind();
                }
                catch
                {
                    _getInfo = null;
                    _decodeBgra = null;
                    _free = null;
                }
                finally
                {
                    _initialized = true;
                }
            }
        }

        private static void TryLoadAndBind()
        {
            string enginesDir = Path.Combine(AppContext.BaseDirectory, "engines");
            var candidates = new List<string>
            {
                Path.Combine(enginesDir, "libwebp-7.dll"),
                Path.Combine(enginesDir, "libwebp.dll"),
            };

            if (Directory.Exists(enginesDir))
            {
                try
                {
                    foreach (string file in Directory.EnumerateFiles(enginesDir, "libwebp*.dll"))
                    {
                        string name = Path.GetFileName(file);
                        if (name.StartsWith("libwebpmux", StringComparison.OrdinalIgnoreCase) ||
                            name.StartsWith("libwebpdemux", StringComparison.OrdinalIgnoreCase))
                        {
                            continue;
                        }
                        if (!candidates.Contains(file, StringComparer.OrdinalIgnoreCase))
                            candidates.Add(file);
                    }
                }
                catch
                {
                }
            }

            foreach (string candidate in candidates)
            {
                if (!File.Exists(candidate))
                    continue;
                IntPtr handle = LoadLibraryEx(candidate, IntPtr.Zero, LoadLibrarySearchDllLoadDir | LoadLibrarySearchDefaultDirs);
                if (handle == IntPtr.Zero)
                    NativeLibrary.TryLoad(candidate, out handle);
                if (TryBindExports(handle))
                    return;
            }

            foreach (string fallbackName in new[] { "libwebp-7.dll", "libwebp.dll" })
            {
                if (NativeLibrary.TryLoad(fallbackName, out IntPtr handle) && TryBindExports(handle))
                    return;
            }
        }

        private static bool TryBindExports(IntPtr handle)
        {
            if (handle == IntPtr.Zero)
                return false;
            if (NativeLibrary.TryGetExport(handle, "WebPGetInfo", out IntPtr getInfoPtr) &&
                NativeLibrary.TryGetExport(handle, "WebPDecodeBGRA", out IntPtr decodePtr) &&
                NativeLibrary.TryGetExport(handle, "WebPFree", out IntPtr freePtr))
            {
                _getInfo = Marshal.GetDelegateForFunctionPointer<WebPGetInfoDelegate>(getInfoPtr);
                _decodeBgra = Marshal.GetDelegateForFunctionPointer<WebPDecodeBGRADelegate>(decodePtr);
                _free = Marshal.GetDelegateForFunctionPointer<WebPFreeDelegate>(freePtr);
                return true;
            }
            NativeLibrary.Free(handle);
            return false;
        }
    }
}
