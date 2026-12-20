using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace AliceHub.Core;

internal static class ArchiveFiles
{
    internal static string OutputPath(string root, string name)
    {
        string normalized = name.Replace('\\', '/').TrimEnd('/');
        var parts = normalized.Split('/').Where(p => p != ".");
        foreach (string part in parts)
        {
            if (part.Length == 0 || part == ".." || part.EndsWith('.') || part.EndsWith(' ') ||
                part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                (OperatingSystem.IsWindows() && IsDeviceName(part.Split('.')[0].TrimEnd())))
                throw new InvalidDataException($"Unsafe archive path: {name}");
        }
        return Path.Combine(root, Path.Combine(parts.ToArray()));
    }

    private static bool IsDeviceName(string part) => part.ToUpperInvariant() switch
    {
        "CON" or "PRN" or "AUX" or "NUL" or "CONIN$" or "CONOUT$" => true,
        var name when name.Length == 4 && (name.StartsWith("COM") || name.StartsWith("LPT")) =>
            "0123456789¹²³".Contains(name[3]),
        _ => false,
    };

    internal static string DecodeLegacyName(ReadOnlySpan<byte> name)
    {
        try
        {
            return Encoding.GetEncoding(65001, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback)
                .GetString(name);
        }
        catch (DecoderFallbackException) { }

        string? sjis = null;
        try
        {
            sjis = Encoding.GetEncoding(932, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback)
                .GetString(name);
        }
        catch (DecoderFallbackException) { }

        string? gbk = null;
        try
        {
            gbk = Encoding.GetEncoding(936, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback)
                .GetString(name);
        }
        catch (DecoderFallbackException) { }

        if (sjis is not null)
        {
            if (gbk is not null &&
                CountHalfwidthKatakana(sjis) >= 2 &&
                CountHalfwidthKatakana(gbk) == 0 &&
                CountCjkIdeographs(gbk) >= 1)
                return gbk;
            return sjis;
        }
        if (gbk is not null)
            return gbk;
        return Encoding.GetEncoding(932).GetString(name);
    }

    private static int CountHalfwidthKatakana(string text)
    {
        int count = 0;
        foreach (char c in text)
        {
            if (c is >= '\uFF61' and <= '\uFF9F')
                count++;
        }
        return count;
    }

    private static int CountCjkIdeographs(string text)
    {
        int count = 0;
        foreach (char c in text)
        {
            if (c is >= '\u4E00' and <= '\u9FFF')
                count++;
        }
        return count;
    }

    internal static void Extract(string source, string root, IProgress<ImportProgress>? progress, CancellationToken ct)
    {
        progress?.Report(new ImportProgress(Path.GetFileName(source), 0, 0));
        IntPtr archive;
        try { archive = Native.archive_read_new(); }
        catch (DllNotFoundException ex)
        {
            throw new ImportFailure(ImportFailureKind.ArchiveReader, source,
                new IOException("The archive reader (libarchive) is missing. Extract the complete AliceHub Windows distribution and try again.", ex));
        }
        if (archive == IntPtr.Zero)
            throw new ImportFailure(ImportFailureKind.ArchiveReader, source,
                new IOException("Failed to initialize the archive reader."));
        try
        {
            Check(Native.archive_read_support_filter_gzip(archive), archive);
            Check(Native.archive_read_support_filter_xz(archive), archive);
            Check(Native.archive_read_support_format_tar(archive), archive);
            Check(Native.archive_read_support_format_7zip(archive), archive);
            Check(Native.archive_read_support_format_rar(archive), archive);
            Check(Native.archive_read_support_format_rar5(archive), archive);
            Check(Native.archive_read_open_filename_w(archive, source, 256 * 1024), archive);
            byte[] buffer = new byte[256 * 1024];
            long completed = 0;
            while (true)
            {
                ct.ThrowIfCancellationRequested();
                int status = Native.archive_read_next_header(archive, out IntPtr entry);
                if (status == 1) break; // ARCHIVE_EOF
                if (status != -20 || entry == IntPtr.Zero) Check(status, archive); // ARCHIVE_WARN can carry a usable filename.
                string name = EntryName(entry);
                string dest = OutputPath(root, name);
                uint type = Native.archive_entry_filetype(entry) & 0xF000;
                if (Native.archive_entry_hardlink(entry) != IntPtr.Zero || type is not (0x4000 or 0x8000))
                    throw new InvalidDataException($"Unsupported archive entry (only files and directories can be imported): {name}");
                if (type == 0x4000)
                {
                    Directory.CreateDirectory(dest);
                    continue;
                }
                if (dest == root) throw new InvalidDataException($"Invalid archive filename: {name}");
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                using var output = File.Open(dest, FileMode.CreateNew, FileAccess.Write);
                while (true)
                {
                    ct.ThrowIfCancellationRequested();
                    int n = checked((int)Native.archive_read_data(archive, buffer, (nuint)buffer.Length));
                    if (n == 0) break;
                    Check(n, archive);
                    output.Write(buffer, 0, n);
                    completed += n;
                }
                progress?.Report(new ImportProgress(name, completed, 0));
            }
        }
        finally { Native.archive_read_free(archive); }
    }

    private static string EntryName(IntPtr entry)
    {
        IntPtr unicode = Native.archive_entry_pathname_utf8(entry);
        if (unicode != IntPtr.Zero)
            return Marshal.PtrToStringUTF8(unicode)!;
        IntPtr bytes = Native.archive_entry_pathname(entry);
        if (bytes == IntPtr.Zero) throw new InvalidDataException("Archive contains an unreadable filename.");
        int len = 0;
        while (Marshal.ReadByte(bytes, len) != 0) len++;
        byte[] raw = new byte[len];
        Marshal.Copy(bytes, raw, 0, len);
        return DecodeLegacyName(raw);
    }

    private static void Check(int status, IntPtr archive)
    {
        if (status < 0)
            throw new InvalidDataException(Marshal.PtrToStringUTF8(Native.archive_error_string(archive)) ?? "Invalid or unsupported archive.");
    }

    private static class Native
    {
        private const string Library = "alicehub-archive";

        static Native() => NativeLibrary.SetDllImportResolver(typeof(Native).Assembly, Resolve);

        private static IntPtr Resolve(string name, Assembly assembly, DllImportSearchPath? searchPath)
        {
            if (name != Library) return IntPtr.Zero;
            if (!OperatingSystem.IsWindows()) return IntPtr.Zero;
            string path = Path.Combine(AppContext.BaseDirectory, "engines", "libarchive-13.dll");
            return LoadLibraryEx(path, IntPtr.Zero, 0x00000100 | 0x00001000);
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr archive_read_new();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_support_filter_gzip(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_support_filter_xz(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_support_format_tar(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_support_format_7zip(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_support_format_rar(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_support_format_rar5(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_open_filename_w(IntPtr archive, [MarshalAs(UnmanagedType.LPWStr)] string path, nuint blockSize);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_next_header(IntPtr archive, out IntPtr entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern uint archive_entry_filetype(IntPtr entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr archive_entry_hardlink(IntPtr entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr archive_entry_pathname_utf8(IntPtr entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr archive_entry_pathname(IntPtr entry);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern nint archive_read_data(IntPtr archive, byte[] buffer, nuint length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr archive_error_string(IntPtr archive);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int archive_read_free(IntPtr archive);
    }
}
