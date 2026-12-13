using System.Buffers.Binary;
using System.Text;

namespace AliceHub.Core;

internal static class Pc98Disk
{
    internal static void Extract(string source, string destination, CancellationToken ct)
    {
        using var disk = File.OpenRead(source);
        Span<byte> header = stackalloc byte[32];
        disk.ReadExactly(header);
        long start = U32(header[8..]), size = U32(header[12..]);
        long sector = U32(header[16..]), sectors = U32(header[20..]), heads = U32(header[24..]), cylinders = U32(header[28..]);
        var volumes = new List<Volume>();
        if (U32(header) == 0 && U32(header[4..]) <= 65535 && start is >= 32 and <= 65536 &&
            size > 0 && start + size <= disk.Length && sector is 256 or 512 or 1024 &&
            sectors is >= 1 and <= 255 && heads is >= 1 and <= 255 && cylinders is >= 1 and <= 65535 &&
            sector * sectors * heads * cylinders <= size)
        {
            var seen = new HashSet<long>();
            if (!AddVolume(start, start + size))
            {
                long end = start + size;
                if (size >= sector + 32)
                {
                    byte[] partitions = Read(disk, start + sector, (int)Math.Min(512, size - sector));
                    for (int i = 0; i + 32 <= partitions.Length; i += 32)
                    {
                        if ((partitions[i] | partitions[i + 1]) == 0) continue;
                        int s = partitions[i + 8], h = partitions[i + 9], c = U16(partitions.AsSpan(i + 10));
                        if (s >= sectors || h >= heads || c >= cylinders) continue;
                        AddVolume(start + ((c * heads + h) * sectors + s) * sector, end);
                    }
                }
                if (volumes.Count == 0 && size >= 512)
                {
                    byte[] mbr = Read(disk, start, 512);
                    if (mbr[510] == 0x55 && mbr[511] == 0xAA)
                    {
                        for (int i = 446; i < 510; i += 16)
                        {
                            long lba = U32(mbr.AsSpan(i + 8));
                            long count = U32(mbr.AsSpan(i + 12));
                            byte type = mbr[i + 4];
                            if (type == 0 || lba == 0 || count == 0) continue;
                            long partEnd = Math.Min(end, start + (lba + count) * sector);
                            if (!IsExtended(type))
                            {
                                AddVolume(start + lba * sector, partEnd);
                                continue;
                            }
                            var visited = new HashSet<long>();
                            long ebrLba = lba;
                            for (int hop = 0; hop < 16 && visited.Add(ebrLba); hop++)
                            {
                                long offset = start + ebrLba * sector;
                                if (offset + 512 > partEnd) break;
                                byte[] ebr = Read(disk, offset, 512);
                                if (ebr[510] != 0x55 || ebr[511] != 0xAA) break;
                                long rel = U32(ebr.AsSpan(454));
                                long length = U32(ebr.AsSpan(458));
                                if (ebr[450] != 0 && !IsExtended(ebr[450]) && rel != 0 && length != 0)
                                    AddVolume(offset + rel * sector, Math.Min(partEnd, offset + (rel + length) * sector));
                                long next = U32(ebr.AsSpan(470));
                                if (!IsExtended(ebr[466]) || next == 0) break;
                                ebrLba = lba + next;
                            }
                        }
                    }
                }
            }
            bool AddVolume(long offset, long end)
            {
                if (offset < start || offset > end - 512 || !seen.Add(offset)) return false;
                Volume? volume = Volume.Open(disk, offset, end - offset, false);
                if (volume is null) return false;
                volumes.Add(volume);
                return true;
            }
        }

        if (volumes.Count == 0 && disk.Length <= 4 * 1024 * 1024 &&
            Volume.Open(disk, 0, disk.Length, true) is { } raw)
            volumes.Add(raw);
        if (volumes.Count == 0)
            throw new InvalidDataException($"No supported PC-98 FAT12/FAT16 volume found in {Path.GetFileName(source)}.");

        for (int i = 0; i < volumes.Count; i++)
            volumes[i].Extract(disk, volumes.Count == 1 ? destination : Path.Combine(destination, $"Volume {i + 1}"), ct);
    }

    private sealed record Volume(long RootOffset, int RootSize, long DataOffset, int ClusterSize, int ClusterCount, bool Fat16, byte[] Fat)
    {
        internal static Volume? Open(Stream disk, long offset, long length, bool raw)
        {
            if (length < 512) return null;
            byte[] boot = Read(disk, offset, 64);
            int bps = U16(boot.AsSpan(11)), spc = boot[13], reserved = U16(boot.AsSpan(14));
            int fats = boot[16], rootSize = U16(boot.AsSpan(17)) * 32, fatSectors = U16(boot.AsSpan(22));
            long total = U16(boot.AsSpan(19));
            if (total == 0) total = U32(boot.AsSpan(32));
            if (bps is not (256 or 512 or 1024) || spc == 0 || spc > 128 || (spc & (spc - 1)) != 0 ||
                reserved == 0 || fats is not (1 or 2) || rootSize == 0 || fatSectors == 0 || total * bps > length)
                return null;
            if (raw && (boot[0] is not (0xEB or 0xE9) || total * bps != length || reserved > 32 || boot[21] < 0xF0 ||
                rootSize % bps != 0 || U16(boot.AsSpan(24)) is < 1 or > 64 || U16(boot.AsSpan(26)) is < 1 or > 2))
                return null;
            int fatSize = fatSectors * bps;
            int rootSectors = (rootSize + bps - 1) / bps;
            long clusters = (total - reserved - fats * fatSectors - rootSectors) / spc;
            if (clusters is < 1 or >= 65525 || fatSize > 1024 * 1024) return null;
            bool fat16 = clusters >= 4085;
            if ((fat16 ? (clusters + 1) * 2 : (clusters + 1) * 3 / 2) + 2 > fatSize) return null;
            byte[] fat = Read(disk, offset + reserved * bps, fatSize);
            if (raw && (fat[0] < 0xF0 || fat[1] != 0xFF || fat[2] != 0xFF)) return null;
            long root = offset + (reserved + fats * fatSectors) * bps;
            return new(root, rootSize, root + rootSectors * bps, bps * spc, (int)clusters, fat16, fat);
        }

        internal void Extract(Stream disk, string destination, CancellationToken ct)
        {
            var claimedClusters = new HashSet<int>();
            var encoding = Encoding.GetEncoding(932);
            byte[] buffer = new byte[ClusterSize];
            Walk(Read(disk, RootOffset, RootSize), destination, 0);

            void Walk(byte[] entries, string dir, int depth)
            {
                if (depth > 32) throw new InvalidDataException("Too many nested directories in PC-98 image.");
                Directory.CreateDirectory(dir);
                for (int i = 0; i + 32 <= entries.Length && entries[i] != 0; i += 32)
                {
                    ct.ThrowIfCancellationRequested();
                    if (entries[i] == 0xE5 || (entries[i + 11] & 0x08) != 0) continue;
                    if (entries[i] == 0x05) entries[i] = 0xE5;
                    string name = encoding.GetString(entries, i, 8).TrimEnd(' ');
                    string ext = encoding.GetString(entries, i + 8, 3).TrimEnd(' ');
                    if (name is "" or "." or "..") continue;
                    if (ext != "") name += "." + ext;
                    if (name.Contains('/') || name.Contains('\\'))
                        throw new InvalidDataException($"Invalid PC-98 filename: {name}");
                    string dest = ArchiveFiles.OutputPath(dir, name);
                    int cluster = U16(entries.AsSpan(i + 26));
                    if ((entries[i + 11] & 0x10) != 0)
                    {
                        using var sub = new MemoryStream();
                        ReadChain(cluster, null, sub);
                        Walk(sub.ToArray(), dest, depth + 1);
                    }
                    else
                    {
                        using var file = File.Open(dest, FileMode.CreateNew, FileAccess.Write);
                        ReadChain(cluster, U32(entries.AsSpan(i + 28)), file);
                    }
                }
            }

            void ReadChain(int cluster, long? length, Stream output)
            {
                long remaining = length ?? (16 * 1024 * 1024 + 1);
                int reserved = Fat16 ? 0xFFF0 : 0xFF0;
                int eof = reserved + 8;
                while (remaining > 0 && cluster < eof)
                {
                    ct.ThrowIfCancellationRequested();
                    if (cluster < 2 || cluster >= ClusterCount + 2 || cluster >= reserved || !claimedClusters.Add(cluster))
                        throw new InvalidDataException($"Invalid or cyclic PC-98 cluster chain at cluster {cluster}.");
                    int count = (int)Math.Min(remaining, ClusterSize);
                    disk.Position = DataOffset + (cluster - 2L) * ClusterSize;
                    disk.ReadExactly(buffer.AsSpan(0, count));
                    output.Write(buffer, 0, count);
                    remaining -= count;
                    int value = U16(Fat.AsSpan(Fat16 ? cluster * 2 : cluster * 3 / 2));
                    cluster = Fat16 ? value : (cluster % 2 == 0 ? value & 0xFFF : value >> 4);
                }
                if ((length.HasValue && remaining != 0) || (!length.HasValue && remaining == 0))
                    throw new InvalidDataException("Truncated or oversized PC-98 cluster chain.");
            }
        }
    }

    private static bool IsExtended(byte type) => type is 0x05 or 0x0F or 0x85;
    private static ushort U16(ReadOnlySpan<byte> bytes) => BinaryPrimitives.ReadUInt16LittleEndian(bytes);
    private static uint U32(ReadOnlySpan<byte> bytes) => BinaryPrimitives.ReadUInt32LittleEndian(bytes);
    private static byte[] Read(Stream stream, long position, int size)
    {
        byte[] bytes = new byte[size];
        stream.Position = position;
        stream.ReadExactly(bytes);
        return bytes;
    }
}
