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

        var (id, localPath) = DataContext switch
        {
            OnlineCatalogItem item => (item.Id, null),
            GameEntry game => (game.Id, game.CoverPath),
            _ => ((string?)null, (string?)null),
        };
        if (id is null)
            return;

        string bundledPath = Path.Combine(AppContext.BaseDirectory, "Artwork", GameArtwork.GetBundledFileName(id));
        foreach (string? path in new[] { localPath, bundledPath })
        {
            if (path is null || !File.Exists(path))
                continue;

            try
            {
                byte[]? data = await Task.Run(() => ReadArtwork(path));
                if (request != _request)
                    return;
                if (data is null)
                    continue;

                using var stream = new InMemoryRandomAccessStream();
                using var writer = new DataWriter(stream);
                writer.WriteBytes(data);
                await writer.StoreAsync();
                writer.DetachStream();
                stream.Seek(0);

                var bitmap = new BitmapImage { DecodePixelWidth = 128, DecodePixelType = DecodePixelType.Logical };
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

    private static byte[]? ReadArtwork(string path)
    {
        if (!Path.GetExtension(path).Equals(".webp", StringComparison.OrdinalIgnoreCase))
            return File.ReadAllBytes(path);

        using var bitmap = SKBitmap.Decode(path);
        using var png = bitmap?.Encode(SKEncodedImageFormat.Png, 100);
        return png?.ToArray();
    }
}
