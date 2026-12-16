using System.Runtime.InteropServices;
using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using SkiaSharp;
using Windows.Storage.Streams;

namespace AliceHub.WinUI;

public sealed partial class GameArtworkView : UserControl
{
    private const int ArtworkDecodePixelWidth = 128;
    private const int ArtworkCacheCapacity = 96;

    private readonly record struct ArtworkCacheKey(string Path, long LastWriteTicksUtc, int DecodeWidth);

    private sealed class ArtworkCacheKeyComparer : IEqualityComparer<ArtworkCacheKey>
    {
        public static readonly ArtworkCacheKeyComparer Instance = new();

        public bool Equals(ArtworkCacheKey x, ArtworkCacheKey y) =>
            x.LastWriteTicksUtc == y.LastWriteTicksUtc &&
            x.DecodeWidth == y.DecodeWidth &&
            string.Equals(x.Path, y.Path, StringComparison.OrdinalIgnoreCase);

        public int GetHashCode(ArtworkCacheKey obj) =>
            HashCode.Combine(
                StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Path),
                obj.LastWriteTicksUtc,
                obj.DecodeWidth);
    }

    private static readonly object CacheLock = new();
    private static readonly Dictionary<ArtworkCacheKey, LinkedListNode<(ArtworkCacheKey Key, byte[] Data)>> CacheMap =
        new(ArtworkCacheCapacity, ArtworkCacheKeyComparer.Instance);
    private static readonly LinkedList<(ArtworkCacheKey Key, byte[] Data)> CacheLru = new();

    private int _request;

    public GameArtworkView()
    {
        InitializeComponent();
        Loaded += (_, _) => LoadArtwork();
        DataContextChanged += (_, _) =>
        {
            if (IsLoaded)
                LoadArtwork();
        };
        Unloaded += (_, _) => _request++;
    }

    private async void LoadArtwork()
    {
        int request = ++_request;
        ArtworkImage.Source = null;
        Placeholder.Visibility = Visibility.Visible;

        var (lookupId, localPath, extractedIconPath) = DataContext switch
        {
            OnlineCatalogItem item => (item.Id, (string?)null, (string?)null),
            GameEntry game => (game.CatalogGameId ?? game.Id, game.CoverPath, game.ExtractedIconPath),
            UnifiedLibraryItem unified => (unified.ArtworkLookupId, unified.LocalCoverPath, unified.ExtractedIconPath),
            Pages.LibraryCardViewModel card => (card.Item.ArtworkLookupId, card.Item.LocalCoverPath, card.Item.ExtractedIconPath),
            _ => ((string?)null, (string?)null, (string?)null),
        };
        if (lookupId is null && localPath is null && extractedIconPath is null)
            return;

        string? bundledPath = !string.IsNullOrWhiteSpace(lookupId)
            ? Path.Combine(AppContext.BaseDirectory, "Artwork", GameArtwork.GetBundledFileName(lookupId))
            : null;

        // Priority: explicit local cover -> bundled official artwork -> extracted PE EXE icon -> placeholder.
        string?[] candidates = [localPath, bundledPath, extractedIconPath];
        int nextIndex = 0;
        while (nextIndex < candidates.Length)
        {
            int start = nextIndex;
            (int Index, byte[] Data)? resolved = await Task.Run(() =>
                ResolveFirstArtwork(candidates, start, ArtworkDecodePixelWidth));
            if (request != _request || resolved is null)
                return;

            nextIndex = resolved.Value.Index + 1;
            try
            {
                using var stream = new InMemoryRandomAccessStream();
                using var writer = new DataWriter(stream);
                writer.WriteBytes(resolved.Value.Data);
                await writer.StoreAsync();
                writer.DetachStream();
                if (request != _request)
                    return;
                stream.Seek(0);

                var bitmap = new BitmapImage
                {
                    DecodePixelWidth = ArtworkDecodePixelWidth,
                    DecodePixelType = DecodePixelType.Logical,
                };
                await bitmap.SetSourceAsync(stream);
                if (request == _request)
                {
                    ArtworkImage.Source = bitmap;
                    Placeholder.Visibility = Visibility.Collapsed;
                }
                return;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or COMException)
            {
                if (request != _request)
                    return;
            }
        }
    }

    private static (int Index, byte[] Data)? ResolveFirstArtwork(string?[] candidates, int startIndex, int decodeWidth)
    {
        for (int i = startIndex; i < candidates.Length; i++)
        {
            string? path = candidates[i];
            if (string.IsNullOrWhiteSpace(path))
                continue;

            try
            {
                var info = new FileInfo(path);
                if (!info.Exists)
                    continue;

                var key = new ArtworkCacheKey(path, info.LastWriteTimeUtc.Ticks, decodeWidth);
                if (TryGetCached(key, out byte[]? cached) && cached is not null)
                    return (i, cached);

                byte[]? data = ReadArtwork(path);
                if (data is null || data.Length == 0)
                    continue;

                PutCached(key, data);
                return (i, data);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
            {
            }
        }

        return null;
    }

    private static bool TryGetCached(ArtworkCacheKey key, out byte[]? data)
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
                data = node.Value.Data;
                return true;
            }
        }

        data = null;
        return false;
    }

    private static void PutCached(ArtworkCacheKey key, byte[] data)
    {
        lock (CacheLock)
        {
            if (CacheMap.TryGetValue(key, out var existing))
            {
                existing.Value = (key, data);
                if (existing != CacheLru.First)
                {
                    CacheLru.Remove(existing);
                    CacheLru.AddFirst(existing);
                }
                return;
            }

            var node = new LinkedListNode<(ArtworkCacheKey Key, byte[] Data)>((key, data));
            CacheLru.AddFirst(node);
            CacheMap[key] = node;

            while (CacheMap.Count > ArtworkCacheCapacity && CacheLru.Last is { } oldest)
            {
                CacheLru.RemoveLast();
                CacheMap.Remove(oldest.Value.Key);
            }
        }
    }

    private static byte[]? ReadArtwork(string path)
    {
        if (!Path.GetExtension(path).Equals(".webp", StringComparison.OrdinalIgnoreCase))
            return File.ReadAllBytes(path);

        using var bitmap = SKBitmap.Decode(path);
        using var png = bitmap?.Encode(SKEncodedImageFormat.Png, 100);
        return png?.ToArray();
    }
}
