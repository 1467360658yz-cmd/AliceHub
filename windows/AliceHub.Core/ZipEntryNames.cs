using System.Buffers.Binary;
using System.Text;

namespace AliceHub.Core;

internal static class ZipEntryNames
{
    private static readonly UTF8Encoding Utf8 = new(encoderShouldEmitUTF8Identifier: false, throwOnInvalidBytes: true);

    internal static string[] Read(Stream input, int count, CancellationToken ct)
    {
        // ZipArchive on .NET 8 decodes FullName with one encoding for the whole archive.
        // Read the name metadata separately and leave entry data and ZIP64 extraction to ZipArchive.
        input.Position = FindDirectory(input, count);
        var result = new string[count];
        Span<byte> header = stackalloc byte[46];
        for (int i = 0; i < count; i++)
        {
            ct.ThrowIfCancellationRequested();
            input.ReadExactly(header);
            if (U32(header) != 0x02014b50)
                throw new InvalidDataException("ZIP central directory entry is invalid.");
            int nameLength = U16(header[28..]);
            int extraLength = U16(header[30..]);
            byte[] metadata = new byte[nameLength + extraLength];
            input.ReadExactly(metadata);
            input.Seek(U16(header[32..]), SeekOrigin.Current); // Entry comment.
            result[i] = Decode(metadata.AsSpan(0, nameLength), metadata.AsSpan(nameLength), U16(header[8..]));
        }
        return result;
    }

    private static long FindDirectory(Stream input, int count)
    {
        const int endSize = 22;
        byte[] tail = new byte[(int)Math.Min(input.Length, endSize + ushort.MaxValue)];
        long start = input.Length - tail.Length;
        input.Position = start;
        input.ReadExactly(tail);
        for (int i = tail.Length - endSize; i >= 0; i--)
        {
            ReadOnlySpan<byte> end = tail.AsSpan(i);
            if (U32(end) != 0x06054b50 || U16(end[20..]) > end.Length - endSize)
                continue;
            ulong offset = U32(end[16..]);
            ulong entries = U16(end[10..]);
            long endOffset = start + i;
            if ((entries == ushort.MaxValue || offset == uint.MaxValue) &&
                TryReadZip64Directory(input, endOffset, out ulong entries64, out ulong offset64))
            {
                entries = entries64;
                offset = offset64;
            }
            if (entries == (ulong)count && offset <= (ulong)endOffset)
                return (long)offset;
        }
        throw new InvalidDataException("ZIP central directory location is invalid.");
    }

    private static bool TryReadZip64Directory(Stream input, long endOffset, out ulong entries, out ulong offset)
    {
        entries = offset = 0;
        if (endOffset < 20) return false;
        Span<byte> locator = stackalloc byte[20];
        long locatorOffset = endOffset - locator.Length;
        input.Position = locatorOffset;
        input.ReadExactly(locator);
        if (U32(locator) != 0x07064b50) return false;

        Span<byte> end = stackalloc byte[56];
        ulong position = BinaryPrimitives.ReadUInt64LittleEndian(locator[8..]);
        if (locatorOffset < end.Length || position > (ulong)(locatorOffset - end.Length))
            throw new InvalidDataException("ZIP64 central directory location is invalid.");
        input.Position = (long)position;
        input.ReadExactly(end);
        if (U32(end) != 0x06064b50)
            throw new InvalidDataException("ZIP64 central directory record is invalid.");
        entries = BinaryPrimitives.ReadUInt64LittleEndian(end[32..]);
        offset = BinaryPrimitives.ReadUInt64LittleEndian(end[48..]);
        return true;
    }

    private static string Decode(ReadOnlySpan<byte> name, ReadOnlySpan<byte> extra, ushort flags)
    {
        if ((flags & 0x0800) != 0)
        {
            try { return Utf8.GetString(name); }
            catch (DecoderFallbackException ex) { throw new InvalidDataException("ZIP has an invalid UTF-8 filename.", ex); }
        }

        while (extra.Length >= 4)
        {
            ushort tag = U16(extra);
            int length = U16(extra[2..]);
            extra = extra[4..];
            if (length > extra.Length) break;
            ReadOnlySpan<byte> field = extra[..length];
            if (tag == 0x7075 && length > 5 && field[0] == 1 && U32(field[1..]) == Crc32(name))
            {
                try { return Utf8.GetString(field[5..]); }
                catch (DecoderFallbackException) { }
            }
            extra = extra[length..];
        }

        return ArchiveFiles.DecodeLegacyName(name);
    }

    private static uint Crc32(ReadOnlySpan<byte> bytes)
    {
        uint crc = uint.MaxValue;
        foreach (byte b in bytes)
        {
            crc ^= b;
            for (int bit = 0; bit < 8; bit++)
                crc = (crc >> 1) ^ (0xEDB88320u & (uint)-(int)(crc & 1));
        }
        return ~crc;
    }

    private static ushort U16(ReadOnlySpan<byte> bytes) => BinaryPrimitives.ReadUInt16LittleEndian(bytes);
    private static uint U32(ReadOnlySpan<byte> bytes) => BinaryPrimitives.ReadUInt32LittleEndian(bytes);
}
