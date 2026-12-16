using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

/// <summary>
/// Pure-C# PE resource icon extractor ported from Android PEResourceExtractor.kt.
/// Reconstructs a standard Windows .ico file from RT_GROUP_ICON (14) and RT_ICON (3) resources
/// in game executables without executing untrusted binaries.
/// </summary>
public sealed class PEResourceExtractor : IDisposable
{
    public const int RtIcon = 3;
    public const int RtGroupIcon = 14;

    private const int MaxSections = 512;
    private const int MaxResourceDepth = 8;
    private const int MaxDirEntries = 4096;
    private const int MaxIconCount = 256;
    private const int MaxResourceSize = 16 * 1024 * 1024;
    private const int MaxTotalIcoSize = 32 * 1024 * 1024;

    private static readonly string[] IgnoredExePrefixes =
    [
        "unins", "setup", "install", "config", "alicehub", "xsystem", "system3", "vcredist", "dxsetup",
    ];

    private sealed record SectionRange(
        string Name,
        long VirtualAddress,
        long VirtualEnd,
        long PointerToRawData,
        long SizeOfRawData);

    private sealed record ResourceDirectoryEntry(int NameOrId, bool IsDirectory, int Offset);

    private readonly FileStream _stream;
    private readonly long _fileLength;
    private readonly long _rsrcRootFileOffset;
    private readonly long _rsrcMaxLimitOffset;
    private readonly long _rvaDelta;
    private readonly List<SectionRange> _sections;

    private PEResourceExtractor(
        FileStream stream,
        long fileLength,
        long rsrcRootFileOffset,
        long rsrcMaxLimitOffset,
        long rvaDelta,
        List<SectionRange> sections)
    {
        _stream = stream;
        _fileLength = fileLength;
        _rsrcRootFileOffset = rsrcRootFileOffset;
        _rsrcMaxLimitOffset = rsrcMaxLimitOffset;
        _rvaDelta = rvaDelta;
        _sections = sections;
    }

    public void Dispose() => _stream.Dispose();

    public static PEResourceExtractor? Create(string exePath)
    {
        if (string.IsNullOrWhiteSpace(exePath) || !File.Exists(exePath))
            return null;

        FileStream? fs = null;
        try
        {
            fs = new FileStream(exePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            long fileLength = fs.Length;
            if (fileLength < 0x40)
            {
                fs.Dispose();
                return null;
            }

            byte[]? dosBuf = ReadExact(fs, fileLength, 0, 0x40);
            if (dosBuf is null || BinaryPrimitives.ReadUInt16LittleEndian(dosBuf.AsSpan(0, 2)) != 0x5A4D)
            {
                fs.Dispose();
                return null;
            }

            long ofsPe = BinaryPrimitives.ReadInt32LittleEndian(dosBuf.AsSpan(0x3C, 4));
            if (ofsPe < 4 || ofsPe + 24 > fileLength)
            {
                fs.Dispose();
                return null;
            }

            byte[]? peCoffBuf = ReadExact(fs, fileLength, ofsPe, 24);
            if (peCoffBuf is null || BinaryPrimitives.ReadUInt32LittleEndian(peCoffBuf.AsSpan(0, 4)) != 0x00004550)
            {
                fs.Dispose();
                return null;
            }

            int numberOfSections = BinaryPrimitives.ReadUInt16LittleEndian(peCoffBuf.AsSpan(6, 2));
            if (numberOfSections < 1 || numberOfSections > MaxSections)
            {
                fs.Dispose();
                return null;
            }

            int sizeOfOptionalHeader = BinaryPrimitives.ReadUInt16LittleEndian(peCoffBuf.AsSpan(20, 2));
            long ofsOpt = ofsPe + 24;
            if (ofsOpt + sizeOfOptionalHeader > fileLength)
            {
                fs.Dispose();
                return null;
            }

            long dataDirRsrcRva = 0;
            if (sizeOfOptionalHeader >= 2)
            {
                int optReadLen = Math.Min(sizeOfOptionalHeader, 256);
                byte[]? optBuf = ReadExact(fs, fileLength, ofsOpt, optReadLen);
                if (optBuf is null)
                {
                    fs.Dispose();
                    return null;
                }

                ushort optMagic = BinaryPrimitives.ReadUInt16LittleEndian(optBuf.AsSpan(0, 2));
                int rsrcDirOffset = optMagic switch
                {
                    0x010B when optReadLen >= 96 + 3 * 8 && BinaryPrimitives.ReadUInt32LittleEndian(optBuf.AsSpan(92, 4)) >= 3 => 96 + 2 * 8,
                    0x020B when optReadLen >= 112 + 3 * 8 && BinaryPrimitives.ReadUInt32LittleEndian(optBuf.AsSpan(108, 4)) >= 3 => 112 + 2 * 8,
                    _ => -1,
                };
                if (rsrcDirOffset >= 0)
                    dataDirRsrcRva = BinaryPrimitives.ReadUInt32LittleEndian(optBuf.AsSpan(rsrcDirOffset, 4));
            }

            long ofsSectionTable = ofsOpt + sizeOfOptionalHeader;
            long sectionTableBytes = (long)numberOfSections * 40;
            if (ofsSectionTable < 0 || ofsSectionTable + sectionTableBytes > fileLength)
            {
                fs.Dispose();
                return null;
            }

            byte[]? secBuf = ReadExact(fs, fileLength, ofsSectionTable, (int)sectionTableBytes);
            if (secBuf is null)
            {
                fs.Dispose();
                return null;
            }

            var sections = new List<SectionRange>(numberOfSections);
            for (int i = 0; i < numberOfSections; i++)
            {
                int b = i * 40;
                string name = Encoding.Latin1.GetString(secBuf, b, 8);
                long virtualSize = BinaryPrimitives.ReadUInt32LittleEndian(secBuf.AsSpan(b + 8, 4));
                long virtualAddress = BinaryPrimitives.ReadUInt32LittleEndian(secBuf.AsSpan(b + 12, 4));
                long sizeOfRawData = BinaryPrimitives.ReadUInt32LittleEndian(secBuf.AsSpan(b + 16, 4));
                long pointerToRawData = BinaryPrimitives.ReadUInt32LittleEndian(secBuf.AsSpan(b + 20, 4));
                long span = Math.Max(virtualSize, sizeOfRawData);
                if (span > 0 && sizeOfRawData > 0 && pointerToRawData < fileLength)
                {
                    sections.Add(new SectionRange(
                        name,
                        virtualAddress,
                        virtualAddress + span,
                        pointerToRawData,
                        Math.Min(sizeOfRawData, fileLength - pointerToRawData)));
                }
            }

            SectionRange? rsrcSection = dataDirRsrcRva != 0
                ? sections.FirstOrDefault(s => dataDirRsrcRva >= s.VirtualAddress && dataDirRsrcRva < s.VirtualEnd)
                : null;
            rsrcSection ??= sections.FirstOrDefault(s => s.Name == ".rsrc\0\0\0");
            if (rsrcSection is null)
            {
                fs.Dispose();
                return null;
            }

            long intraOffset = dataDirRsrcRva >= rsrcSection.VirtualAddress &&
                               dataDirRsrcRva < rsrcSection.VirtualAddress + rsrcSection.SizeOfRawData
                ? dataDirRsrcRva - rsrcSection.VirtualAddress
                : 0;

            long rsrcRootFileOffset = rsrcSection.PointerToRawData + intraOffset;
            long rsrcMaxLimitOffset = Math.Min(rsrcSection.PointerToRawData + rsrcSection.SizeOfRawData, fileLength);
            if (rsrcRootFileOffset < 0 || rsrcRootFileOffset + 16 > rsrcMaxLimitOffset)
            {
                fs.Dispose();
                return null;
            }

            return new PEResourceExtractor(
                fs,
                fileLength,
                rsrcRootFileOffset,
                rsrcMaxLimitOffset,
                rsrcSection.VirtualAddress - rsrcSection.PointerToRawData,
                sections);
        }
        catch
        {
            fs?.Dispose();
            return null;
        }
    }

    public static byte[]? ExtractIconBytes(string exePath)
    {
        using PEResourceExtractor? extractor = Create(exePath);
        return extractor?.ExtractIcon();
    }

    /// <summary>
    /// Scans a game directory for candidate PE executables, extracts the first valid icon group,
    /// and caches the reconstructed .ico file under <paramref name="cacheDir"/>.
    /// </summary>
    public static string? ExtractBestIconFromGameDirectory(string gameDir, string cacheDir)
    {
        if (string.IsNullOrWhiteSpace(gameDir) || !Directory.Exists(gameDir))
            return null;

        string effectiveDir = GameLibrary.ResolveEffectiveGameDirectory(gameDir);
        var candidates = new List<string>();
        CollectExeCandidates(effectiveDir, candidates);
        if (!string.Equals(effectiveDir, gameDir, StringComparison.OrdinalIgnoreCase))
            CollectExeCandidates(gameDir, candidates);
        return ExtractBestIconFromCandidates(gameDir, candidates, cacheDir);
    }

    internal static string? ExtractBestIconFromFiles(
        string gameDir,
        IReadOnlyList<string> effectiveFiles,
        IReadOnlyList<string>? rootFiles,
        string cacheDir)
    {
        var candidates = new List<string>();
        CollectExeCandidates(effectiveFiles, candidates);
        if (rootFiles is not null)
            CollectExeCandidates(rootFiles, candidates);
        return ExtractBestIconFromCandidates(gameDir, candidates, cacheDir);
    }

    private static string? ExtractBestIconFromCandidates(string gameDir, List<string> candidates, string cacheDir)
    {
        if (candidates.Count == 0)
            return null;

        string folderName = Path.GetFileName(gameDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)) ?? string.Empty;
        candidates.Sort((a, b) => ScoreExeCandidate(a, folderName).CompareTo(ScoreExeCandidate(b, folderName)));

        string iconCacheDir = Path.Combine(cacheDir, "exe-icons");
        foreach (string exePath in candidates)
        {
            try
            {
                var info = new FileInfo(exePath);
                if (!info.Exists || info.Length < 0x40)
                    continue;

                string cacheKey = ComputeCacheKey(info.FullName, info.Length, info.LastWriteTimeUtc.Ticks);
                string cachedIco = Path.Combine(iconCacheDir, $"{cacheKey}.ico");
                if (File.Exists(cachedIco) && new FileInfo(cachedIco).Length > 6)
                    return cachedIco;

                byte[]? icoBytes = ExtractIconBytes(exePath);
                if (icoBytes is null || icoBytes.Length <= 6)
                    continue;

                Directory.CreateDirectory(iconCacheDir);
                string tmp = cachedIco + $".tmp-{Guid.NewGuid():N}";
                File.WriteAllBytes(tmp, icoBytes);
                File.Move(tmp, cachedIco, overwrite: true);
                return cachedIco;
            }
            catch
            {
            }
        }

        return null;
    }

    public byte[]? ExtractIcon()
    {
        try
        {
            List<ResourceDirectoryEntry> root = ReadDirectory(0, 0);
            ResourceDirectoryEntry? iconDirEntry = root.FirstOrDefault(e => e.NameOrId == RtIcon && e.IsDirectory);
            ResourceDirectoryEntry? grpDirEntry = root.FirstOrDefault(e => e.NameOrId == RtGroupIcon && e.IsDirectory);
            if (iconDirEntry is null || grpDirEntry is null)
                return null;

            List<ResourceDirectoryEntry> iconResources = ReadDirectory(iconDirEntry.Offset, 1);
            byte[]? grpBytes = GetFirstResource(grpDirEntry.Offset, 1);
            if (grpBytes is null || grpBytes.Length < 6)
                return null;

            ushort reserved = BinaryPrimitives.ReadUInt16LittleEndian(grpBytes.AsSpan(0, 2));
            ushort type = BinaryPrimitives.ReadUInt16LittleEndian(grpBytes.AsSpan(2, 2));
            ushort count = BinaryPrimitives.ReadUInt16LittleEndian(grpBytes.AsSpan(4, 2));
            if (reserved != 0 || (type != 1 && type != 2) || count < 1 || count > MaxIconCount)
                return null;
            if (grpBytes.Length < 6 + count * 14)
                return null;

            using var ms = new MemoryStream();
            Span<byte> header = stackalloc byte[6];
            BinaryPrimitives.WriteUInt16LittleEndian(header[0..2], 0);
            BinaryPrimitives.WriteUInt16LittleEndian(header[2..4], type);
            BinaryPrimitives.WriteUInt16LittleEndian(header[4..6], count);
            ms.Write(header);

            long offsetInFile = 6L + count * 16L;
            var iconBlobs = new List<byte[]>(count);
            Span<byte> dirEntry = stackalloc byte[16];

            for (int i = 0; i < count; i++)
            {
                int pos = 6 + i * 14;
                byte width = grpBytes[pos];
                byte height = grpBytes[pos + 1];
                byte colorCount = grpBytes[pos + 2];
                byte entryReserved = grpBytes[pos + 3];
                ushort planes = BinaryPrimitives.ReadUInt16LittleEndian(grpBytes.AsSpan(pos + 4, 2));
                ushort bitCount = BinaryPrimitives.ReadUInt16LittleEndian(grpBytes.AsSpan(pos + 6, 2));
                int declaredBytes = BinaryPrimitives.ReadInt32LittleEndian(grpBytes.AsSpan(pos + 8, 4));
                ushort iconId = BinaryPrimitives.ReadUInt16LittleEndian(grpBytes.AsSpan(pos + 12, 2));

                ResourceDirectoryEntry? idDir = iconResources.FirstOrDefault(e => e.NameOrId == iconId && e.IsDirectory);
                if (idDir is null)
                    return null;
                byte[]? iconBytes = GetFirstResource(idDir.Offset, 2);
                if (iconBytes is null || iconBytes.Length == 0 || iconBytes.Length > MaxResourceSize)
                    return null;
                if (offsetInFile + iconBytes.Length > MaxTotalIcoSize)
                    return null;

                int actualBytesInRes = declaredBytes > 0 && declaredBytes == iconBytes.Length
                    ? declaredBytes
                    : iconBytes.Length;

                dirEntry[0] = width;
                dirEntry[1] = height;
                dirEntry[2] = colorCount;
                dirEntry[3] = entryReserved;
                BinaryPrimitives.WriteUInt16LittleEndian(dirEntry[4..6], planes);
                BinaryPrimitives.WriteUInt16LittleEndian(dirEntry[6..8], bitCount);
                BinaryPrimitives.WriteInt32LittleEndian(dirEntry[8..12], actualBytesInRes);
                BinaryPrimitives.WriteInt32LittleEndian(dirEntry[12..16], (int)offsetInFile);
                ms.Write(dirEntry);

                offsetInFile += iconBytes.Length;
                iconBlobs.Add(iconBytes);
            }

            foreach (byte[] blob in iconBlobs)
                ms.Write(blob);

            return ms.ToArray();
        }
        catch
        {
            return null;
        }
    }

    private List<ResourceDirectoryEntry> ReadDirectory(int offsetFromSectionTop, int depth)
    {
        var entries = new List<ResourceDirectoryEntry>();
        if (depth > MaxResourceDepth || offsetFromSectionTop < 0)
            return entries;

        long dirOffset = _rsrcRootFileOffset + offsetFromSectionTop;
        if (dirOffset < _rsrcRootFileOffset || dirOffset + 16 > _rsrcMaxLimitOffset)
            return entries;

        byte[]? hdr = ReadExact(_stream, _fileLength, dirOffset, 16);
        if (hdr is null)
            return entries;

        int numNamed = BinaryPrimitives.ReadUInt16LittleEndian(hdr.AsSpan(12, 2));
        int numId = BinaryPrimitives.ReadUInt16LittleEndian(hdr.AsSpan(14, 2));
        int totalEntries = numNamed + numId;
        if (totalEntries < 1 || totalEntries > MaxDirEntries)
            return entries;

        long entriesBytes = (long)totalEntries * 8;
        if (dirOffset + 16 + entriesBytes > _rsrcMaxLimitOffset)
            return entries;

        byte[]? entBuf = ReadExact(_stream, _fileLength, dirOffset + 16, (int)entriesBytes);
        if (entBuf is null)
            return entries;

        for (int i = 0; i < totalEntries; i++)
        {
            int b = i * 8;
            int nameOrId = BinaryPrimitives.ReadInt32LittleEndian(entBuf.AsSpan(b, 4));
            int ofs = BinaryPrimitives.ReadInt32LittleEndian(entBuf.AsSpan(b + 4, 4));
            if (ofs < 0)
                entries.Add(new ResourceDirectoryEntry(nameOrId, true, ofs & 0x7FFFFFFF));
            else
                entries.Add(new ResourceDirectoryEntry(nameOrId, false, ofs));
        }

        return entries;
    }

    private byte[]? GetFirstResource(int dirOffsetFromSectionTop, int depth)
    {
        if (depth > MaxResourceDepth)
            return null;
        List<ResourceDirectoryEntry> entries = ReadDirectory(dirOffsetFromSectionTop, depth);
        if (entries.Count == 0)
            return null;
        ResourceDirectoryEntry first = entries[0];
        return first.IsDirectory
            ? GetFirstResource(first.Offset, depth + 1)
            : ReadResourceData(first.Offset);
    }

    private byte[]? ReadResourceData(int offset)
    {
        if (offset < 0)
            return null;
        long entryOffset = _rsrcRootFileOffset + offset;
        if (entryOffset < _rsrcRootFileOffset || entryOffset + 16 > _rsrcMaxLimitOffset)
            return null;

        byte[]? dataEntry = ReadExact(_stream, _fileLength, entryOffset, 16);
        if (dataEntry is null)
            return null;

        long dataRva = BinaryPrimitives.ReadUInt32LittleEndian(dataEntry.AsSpan(0, 4));
        int size = BinaryPrimitives.ReadInt32LittleEndian(dataEntry.AsSpan(4, 4));
        if (size < 1 || size > MaxResourceSize)
            return null;

        long offsetInFile = RvaToFileOffset(dataRva);
        if (offsetInFile < 0 || offsetInFile + size > _fileLength)
            return null;

        return ReadExact(_stream, _fileLength, offsetInFile, size);
    }

    private long RvaToFileOffset(long rva)
    {
        foreach (SectionRange sec in _sections)
        {
            if (rva >= sec.VirtualAddress && rva < sec.VirtualAddress + sec.SizeOfRawData)
                return sec.PointerToRawData + (rva - sec.VirtualAddress);
        }
        return rva - _rvaDelta;
    }

    private static byte[]? ReadExact(FileStream fs, long fileLength, long offset, int size)
    {
        if (size < 0 || offset < 0 || offset + size > fileLength)
            return null;
        byte[] buf = new byte[size];
        fs.Seek(offset, SeekOrigin.Begin);
        int readTotal = 0;
        while (readTotal < size)
        {
            int n = fs.Read(buf, readTotal, size - readTotal);
            if (n <= 0)
                return null;
            readTotal += n;
        }
        return buf;
    }

    private static void CollectExeCandidates(string dir, List<string> target)
    {
        try
        {
            foreach (string file in Directory.EnumerateFiles(dir))
            {
                if (Path.GetExtension(file).Equals(".exe", StringComparison.OrdinalIgnoreCase))
                    target.Add(file);
            }
        }
        catch
        {
        }
    }

    private static void CollectExeCandidates(IReadOnlyList<string> files, List<string> target)
    {
        foreach (string file in files)
        {
            if (Path.GetExtension(file).Equals(".exe", StringComparison.OrdinalIgnoreCase))
                target.Add(file);
        }
    }

    private static int ScoreExeCandidate(string exePath, string folderName)
    {
        string stem = Path.GetFileNameWithoutExtension(exePath);
        string lower = stem.ToLowerInvariant();
        if (IgnoredExePrefixes.Any(p => lower.StartsWith(p, StringComparison.Ordinal)))
            return 100;
        if (!string.IsNullOrWhiteSpace(folderName) &&
            stem.Equals(folderName, StringComparison.OrdinalIgnoreCase))
            return 0;
        if (lower.Contains("system40") || lower.Contains("alicestart"))
            return 1;
        return 10;
    }

    private static string ComputeCacheKey(string fullPath, long length, long ticks)
    {
        byte[] hash = SHA256.HashData(Encoding.UTF8.GetBytes($"{fullPath.ToLowerInvariant()}|{length}|{ticks}"));
        return Convert.ToHexString(hash).ToLowerInvariant()[..16];
    }
}
