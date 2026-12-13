using System.Buffers.Binary;
using System.Text;

namespace AliceHub.Core;

internal static class DiscImage
{
    private const int SectorSize = 2048;
    private static readonly (int Stride, int Offset)[] Layouts =
        [(2048, 0), (2352, 16), (2352, 24), (2448, 16), (2448, 24)];

    internal static void Extract(string source, string output, CancellationToken ct)
    {
        using var image = File.OpenRead(source);
        byte[] sector = new byte[SectorSize];
        var layout = Layouts.FirstOrDefault(l =>
        {
            image.Position = 16L * l.Stride + l.Offset;
            return image.Length - image.Position >= 7 &&
                image.Read(sector, 0, 7) == 7 && IsDescriptor(sector);
        });
        if (layout.Stride == 0)
            throw new ImportFailure(ImportFailureKind.IsoTrack, source,
                new InvalidDataException($"No supported ISO 9660 data track found in {Path.GetFileName(source)}."));

        (uint Lba, uint Size)? primary = null;
        (uint Lba, uint Size)? joliet = null;
        for (int i = 16; i <= 64; i++)
        {
            ReadSector(i, sector);
            if (!IsDescriptor(sector) || sector[0] == 255) break;
            var extent = (U32(sector.AsSpan(158)), U32(sector.AsSpan(166)));
            if (sector[0] == 1) primary = extent;
            if (sector[0] == 2 && sector[88] == '%' && sector[89] == '/' && sector[90] is 0x40 or 0x43 or 0x45)
                joliet = extent;
        }

        var root = joliet ?? primary ?? throw new InvalidDataException("ISO 9660 root directory not found.");
        var visited = new HashSet<uint>();
        int entries = 0;
        Walk(output, root.Lba, root.Size, 0);

        void ReadSector(long lba, Span<byte> buffer)
        {
            ct.ThrowIfCancellationRequested();
            image.Position = lba * layout.Stride + layout.Offset;
            image.ReadExactly(buffer);
        }

        void Walk(string dir, uint lba, uint size, int depth)
        {
            if (depth > 32 || size == 0 || size > 64 * 1024 * 1024 || !visited.Add(lba))
                throw new InvalidDataException("Invalid or cyclic ISO 9660 directory.");
            Directory.CreateDirectory(dir);
            byte[] directory = new byte[SectorSize];
            string? pending = null;
            for (long offset = 0; offset < size; offset += SectorSize)
            {
                int length = (int)Math.Min(SectorSize, size - offset);
                ReadSector(lba + offset / SectorSize, directory.AsSpan(0, length));
                for (int i = 0; i < length && directory[i] != 0;)
                {
                    int recordLength = directory[i];
                    if (recordLength < 34 || i + recordLength > length || ++entries > 250_000)
                        throw new InvalidDataException("Invalid ISO 9660 directory record.");
                    var record = directory.AsSpan(i, recordLength);
                    i += recordLength;
                    int nameLength = record[32];
                    if (nameLength == 0 || nameLength > record.Length - 33)
                        throw new InvalidDataException("Invalid ISO 9660 filename.");
                    var raw = record.Slice(33, nameLength);
                    if (nameLength == 1 && raw[0] is 0 or 1) continue;
                    string name = joliet.HasValue ? Encoding.BigEndianUnicode.GetString(raw) : ArchiveFiles.DecodeLegacyName(raw);
                    int semi = name.LastIndexOf(';');
                    if (semi > 0 && name[(semi + 1)..].All(char.IsAsciiDigit)) name = name[..semi];
                    name = name.TrimEnd('.');
                    if (name.Contains('/') || name.Contains('\\') || name is "" or "." or "..")
                        throw new InvalidDataException($"Invalid ISO 9660 filename: {name}");
                    string dest = ArchiveFiles.OutputPath(dir, name);
                    uint entryLba = checked(U32(record[2..]) + record[1]);
                    uint entrySize = U32(record[10..]);
                    if (pending is not null && (pending != dest || (record[25] & 2) != 0))
                        throw new InvalidDataException("Incomplete multi-extent ISO 9660 file.");
                    if ((record[25] & 2) != 0)
                    {
                        Walk(dest, entryLba, entrySize, depth + 1);
                        continue;
                    }
                    if (record[26] != 0 || record[27] != 0)
                        throw new InvalidDataException("Interleaved ISO 9660 extents are not supported.");
                    using var file = File.Open(dest, pending is null ? FileMode.CreateNew : FileMode.Append, FileAccess.Write);
                    pending = (record[25] & 128) != 0 ? dest : null;
                    for (long s = 0; s < entrySize; s += SectorSize)
                    {
                        int bytes = (int)Math.Min(SectorSize, entrySize - s);
                        ReadSector(entryLba + s / SectorSize, sector.AsSpan(0, bytes));
                        file.Write(sector, 0, bytes);
                    }
                }
            }
            if (pending is not null)
                throw new InvalidDataException("Incomplete multi-extent ISO 9660 file.");
        }
    }

    private static bool IsDescriptor(byte[] block) => block.AsSpan(1, 5).SequenceEqual("CD001"u8) && block[6] == 1;
    private static uint U32(ReadOnlySpan<byte> bytes) => BinaryPrimitives.ReadUInt32LittleEndian(bytes);
}
