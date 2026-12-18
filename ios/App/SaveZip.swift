import Foundation

enum SaveZip {
    struct Entry {
        var name: String
        var data: Data
        var modified: Date = Date()
    }
    struct StreamEntry {
        enum Source {
            case data(Data)
            case file(URL, expectedSize: Int? = nil)
        }
        var name: String
        var source: Source
        var modified: Date = Date()
    }
    struct EntryHeader {
        let name: String
        let uncompressedSize: Int
        let compressedSize: Int
        let modified: Date
        fileprivate let flags: Int
        fileprivate let method: Int
        fileprivate let checksum: UInt32
        fileprivate let dataOffset: Int
    }
    enum Failure: LocalizedError {
        case invalidArchive, unsupportedArchive
        var errorDescription: String? {
            switch self {
            case .invalidArchive: return hubText("ZIP 压缩包损坏或校验失败。")
            case .unsupportedArchive: return hubText("不支持此 ZIP 格式（仅支持未加密的普通 ZIP）。")
            }
        }
    }

    private static let gregorian = Calendar(identifier: .gregorian)
    private static let streamChunkBytes = 64 * 1024
    static let maxEntryDecompressedBytes = 256 * 1024 * 1024
    static let maxTotalDecompressedBytes = 512 * 1024 * 1024

    private static func dos(_ date: Date) -> (UInt16, UInt16) {
        let c = gregorian.dateComponents([.year, .month, .day, .hour, .minute, .second], from: date)
        return (UInt16((c.hour! << 11) | (c.minute! << 5) | (c.second! / 2)),
                UInt16(((min(2107, max(1980, c.year!)) - 1980) << 9) | (c.month! << 5) | c.day!))
    }

    static func write(_ entries: [Entry], to url: URL) throws {
        try write(entries.map { StreamEntry(name: $0.name, source: .data($0.data), modified: $0.modified) }, to: url)
    }

    static func write(_ entries: [StreamEntry], to url: URL) throws {
        guard entries.count < 65535 else { throw Failure.unsupportedArchive }
        var knownTotal = 0
        for entry in entries {
            let knownSize: Int?
            switch entry.source {
            case .data(let data): knownSize = data.count
            case .file(_, let expectedSize): knownSize = expectedSize
            }
            if let knownSize {
                guard knownSize >= 0,
                      knownSize <= Self.maxEntryDecompressedBytes,
                      knownSize <= Self.maxTotalDecompressedBytes - knownTotal else {
                    throw Failure.unsupportedArchive
                }
                knownTotal += knownSize
            }
        }

        let files = FileManager.default
        let parent = url.deletingLastPathComponent()
        let tempURL = parent.appendingPathComponent(".\(url.lastPathComponent).\(UUID().uuidString).tmp")
        guard files.createFile(atPath: tempURL.path, contents: nil) else {
            throw CocoaError(.fileWriteUnknown)
        }
        var openHandle: FileHandle? = try FileHandle(forUpdating: tempURL)
        var committed = false
        defer {
            if let handle = openHandle {
                openHandle = nil
                try? handle.close()
            }
            if !committed {
                try? files.removeItem(at: tempURL)
            }
        }
        guard let handle = openHandle else { throw CocoaError(.fileWriteUnknown) }

        var outOffset: UInt64 = 0
        var totalUncompressed: UInt64 = 0
        var central = Data()
        var outBuffer = [Bytef](repeating: 0, count: streamChunkBytes)

        func writeBytes(_ data: Data) throws {
            guard !data.isEmpty else { return }
            try handle.write(contentsOf: data)
            outOffset += UInt64(data.count)
        }

        func flushProduced(_ produced: Int, compressedCount: inout UInt64) throws {
            guard produced > 0 else { return }
            let compressedChunk = outBuffer.withUnsafeBufferPointer { fullBuf -> Data in
                guard let base = fullBuf.baseAddress else { return Data() }
                return Data(bytes: base, count: produced)
            }
            try writeBytes(compressedChunk)
            compressedCount += UInt64(produced)
            guard compressedCount < UInt64(UInt32.max), outOffset < UInt64(UInt32.max) else {
                throw Failure.unsupportedArchive
            }
        }

        func feedDeflate(
            _ chunk: Data,
            stream: inout z_stream,
            runningCrc: inout uLong,
            entryUncompressed: inout UInt64,
            entryCompressed: inout UInt64
        ) throws {
            guard !chunk.isEmpty else { return }
            let chunkLen = UInt64(chunk.count)
            guard chunkLen <= UInt64(Self.maxEntryDecompressedBytes),
                  entryUncompressed <= UInt64(Self.maxEntryDecompressedBytes) - chunkLen,
                  totalUncompressed <= UInt64(Self.maxTotalDecompressedBytes) - chunkLen else {
                throw Failure.unsupportedArchive
            }
            entryUncompressed += chunkLen
            totalUncompressed += chunkLen

            try chunk.withUnsafeBytes { inRaw in
                guard let base = inRaw.bindMemory(to: Bytef.self).baseAddress else { return }
                runningCrc = crc32(runningCrc, base, uInt(chunk.count))
                stream.next_in = UnsafeMutablePointer(mutating: base)
                stream.avail_in = uInt(chunk.count)
                while stream.avail_in > 0 {
                    var produced = 0
                    let status: Int32 = outBuffer.withUnsafeMutableBufferPointer { outBuf in
                        stream.next_out = outBuf.baseAddress
                        stream.avail_out = uInt(outBuf.count)
                        let res = deflate(&stream, Z_NO_FLUSH)
                        produced = outBuf.count - Int(stream.avail_out)
                        return res
                    }
                    guard status == Z_OK else { throw Failure.invalidArchive }
                    try flushProduced(produced, compressedCount: &entryCompressed)
                }
            }
        }

        for entry in entries {
            let name = Data(entry.name.utf8)
            guard name.count <= 65535, outOffset < UInt64(UInt32.max) else {
                throw Failure.unsupportedArchive
            }
            let localOffset = outOffset
            let (time, date) = dos(entry.modified)

            var localHeader = Data(capacity: 30 + name.count)
            localHeader.put32(0x04034b50)
            localHeader.put16(20)
            localHeader.put16(0x800)
            localHeader.put16(8)
            localHeader.put16(time)
            localHeader.put16(date)
            localHeader.put32(0) // CRC-32 placeholder (patched after streaming)
            localHeader.put32(0) // Compressed size placeholder
            localHeader.put32(0) // Uncompressed size placeholder
            localHeader.put16(UInt16(name.count))
            localHeader.put16(0)
            localHeader.append(name)
            try writeBytes(localHeader)

            var stream = z_stream()
            guard deflateInit2_(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY, ZLIB_VERSION, Int32(MemoryLayout<z_stream>.size)) == Z_OK else {
                throw Failure.invalidArchive
            }
            var runningCrc: uLong = crc32(0, nil, 0)
            var entryUncompressed: UInt64 = 0
            var entryCompressed: UInt64 = 0

            do {
                defer { deflateEnd(&stream) }
                switch entry.source {
                case .data(let data):
                    var cursor = data.startIndex
                    while cursor < data.endIndex {
                        let remaining = data.distance(from: cursor, to: data.endIndex)
                        let sliceLen = min(remaining, streamChunkBytes)
                        let nextCursor = data.index(cursor, offsetBy: sliceLen)
                        try feedDeflate(
                            data[cursor..<nextCursor],
                            stream: &stream,
                            runningCrc: &runningCrc,
                            entryUncompressed: &entryUncompressed,
                            entryCompressed: &entryCompressed
                        )
                        cursor = nextCursor
                    }
                case .file(let fileURL, _):
                    let inputHandle = try FileHandle(forReadingFrom: fileURL)
                    defer { try? inputHandle.close() }
                    while true {
                        let chunk: Data? = try autoreleasepool {
                            try inputHandle.read(upToCount: streamChunkBytes)
                        }
                        guard let chunk, !chunk.isEmpty else { break }
                        try feedDeflate(
                            chunk,
                            stream: &stream,
                            runningCrc: &runningCrc,
                            entryUncompressed: &entryUncompressed,
                            entryCompressed: &entryCompressed
                        )
                    }
                }

                stream.next_in = nil
                stream.avail_in = 0
                while true {
                    var produced = 0
                    let status: Int32 = outBuffer.withUnsafeMutableBufferPointer { outBuf in
                        stream.next_out = outBuf.baseAddress
                        stream.avail_out = uInt(outBuf.count)
                        let res = deflate(&stream, Z_FINISH)
                        produced = outBuf.count - Int(stream.avail_out)
                        return res
                    }
                    try flushProduced(produced, compressedCount: &entryCompressed)
                    if status == Z_STREAM_END {
                        break
                    }
                    if status == Z_OK || status == Z_BUF_ERROR {
                        if produced == 0 && stream.avail_out > 0 {
                            throw Failure.invalidArchive
                        }
                        continue
                    }
                    throw Failure.invalidArchive
                }
            }

            guard entryUncompressed < UInt64(UInt32.max),
                  entryCompressed < UInt64(UInt32.max),
                  outOffset < UInt64(UInt32.max) else {
                throw Failure.unsupportedArchive
            }

            let checksum = UInt32(truncatingIfNeeded: runningCrc)
            let endOffset = outOffset
            var patch = Data(capacity: 12)
            patch.put32(checksum)
            patch.put32(UInt32(entryCompressed))
            patch.put32(UInt32(entryUncompressed))
            try handle.seek(toOffset: localOffset + 14)
            try handle.write(contentsOf: patch)
            try handle.seek(toOffset: endOffset)

            central.put32(0x02014b50)
            central.put16(20)
            central.put16(20)
            central.put16(0x800)
            central.put16(8)
            central.put16(time)
            central.put16(date)
            central.put32(checksum)
            central.put32(UInt32(entryCompressed))
            central.put32(UInt32(entryUncompressed))
            central.put16(UInt16(name.count))
            central.put16(0)
            central.put16(0)
            central.put16(0)
            central.put16(0)
            central.put32(0)
            central.put32(UInt32(localOffset))
            central.append(name)
        }

        let centralOffset = outOffset
        guard centralOffset < UInt64(UInt32.max), central.count < Int(UInt32.max) else {
            throw Failure.unsupportedArchive
        }
        try writeBytes(central)

        var eocd = Data(capacity: 22)
        eocd.put32(0x06054b50)
        eocd.put16(0)
        eocd.put16(0)
        eocd.put16(UInt16(entries.count))
        eocd.put16(UInt16(entries.count))
        eocd.put32(UInt32(central.count))
        eocd.put32(UInt32(centralOffset))
        eocd.put16(0)
        try writeBytes(eocd)

        openHandle = nil
        try handle.close()
        if files.fileExists(atPath: url.path) {
            _ = try files.replaceItemAt(url, withItemAt: tempURL)
        } else {
            try files.moveItem(at: tempURL, to: url)
        }
        committed = true
    }

    private protocol ZipRandomAccess {
        var byteCount: Int { get }
        func readBytes(at offset: Int, count: Int) throws -> Data
    }

    private struct DataZipSource: ZipRandomAccess {
        let data: Data
        init(_ rawBytes: Data) {
            self.data = rawBytes.startIndex == 0 ? rawBytes : Data(rawBytes)
        }
        var byteCount: Int { data.count }
        func readBytes(at offset: Int, count: Int) throws -> Data {
            guard offset >= 0, count >= 0, count <= data.count, offset <= data.count - count else {
                throw Failure.invalidArchive
            }
            if count == 0 { return Data() }
            return data.subdata(in: offset..<(offset + count))
        }
    }

    private final class FileZipSource: ZipRandomAccess {
        private var handle: FileHandle?
        let byteCount: Int

        init(url: URL) throws {
            if (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                throw Failure.invalidArchive
            }
            let opened = try FileHandle(forReadingFrom: url)
            do {
                let endOffset = try opened.seekToEnd()
                guard endOffset <= UInt64(Int.max) else {
                    try? opened.close()
                    throw Failure.unsupportedArchive
                }
                self.handle = opened
                self.byteCount = Int(endOffset)
            } catch {
                try? opened.close()
                throw error
            }
        }

        func close() {
            if let opened = handle {
                handle = nil
                try? opened.close()
            }
        }

        deinit {
            close()
        }

        func readBytes(at offset: Int, count: Int) throws -> Data {
            guard let opened = handle,
                  offset >= 0, count >= 0, count <= byteCount, offset <= byteCount - count else {
                throw Failure.invalidArchive
            }
            if count == 0 { return Data() }
            try opened.seek(toOffset: UInt64(offset))
            var result = Data()
            result.reserveCapacity(count)
            while result.count < count {
                let remaining = count - result.count
                guard let chunk = try opened.read(upToCount: remaining), !chunk.isEmpty else {
                    throw Failure.invalidArchive
                }
                result.append(chunk)
            }
            return result
        }
    }

    private static func leInt(_ bytes: Data, _ p: Int, _ length: Int) throws -> Int {
        guard p >= 0, length <= bytes.count, p <= bytes.count - length else { throw Failure.invalidArchive }
        var value = 0
        for i in 0..<length {
            value |= Int(bytes[bytes.startIndex + p + i]) << (i * 8)
        }
        return value
    }

    private static func parseHeaders(from source: ZipRandomAccess) throws -> [EntryHeader] {
        let totalSize = source.byteCount
        guard totalSize >= 22 else { throw Failure.invalidArchive }
        let tailSize = min(totalSize, 65557)
        let tailStart = totalSize - tailSize
        let tail = try source.readBytes(at: tailStart, count: tailSize)
        guard let localEnd = try stride(from: tail.count - 22, through: 0, by: -1).first(where: {
            try leInt(tail, $0, 4) == 0x06054b50 && tailStart + $0 + 22 + leInt(tail, $0 + 20, 2) == totalSize
        }) else { throw Failure.invalidArchive }
        let end = tailStart + localEnd
        guard try leInt(tail, localEnd + 4, 2) == 0,
              try leInt(tail, localEnd + 6, 2) == 0,
              try leInt(tail, localEnd + 8, 2) == leInt(tail, localEnd + 10, 2) else {
            throw Failure.unsupportedArchive
        }
        let count = try leInt(tail, localEnd + 10, 2)
        let centralSize = try leInt(tail, localEnd + 12, 4)
        let centralStart = try leInt(tail, localEnd + 16, 4)
        guard count < 65535,
              centralStart >= 0,
              centralSize >= 0,
              centralStart <= end,
              centralSize == end - centralStart else {
            throw Failure.invalidArchive
        }
        let central = try source.readBytes(at: centralStart, count: centralSize)
        var headers: [EntryHeader] = []
        headers.reserveCapacity(count)
        var totalDecompressed = 0
        var p = 0
        for _ in 0..<count {
            guard try leInt(central, p, 4) == 0x02014b50 else { throw Failure.invalidArchive }
            let flags = try leInt(central, p + 8, 2)
            let method = try leInt(central, p + 10, 2)
            guard flags & 1 == 0, method == 0 || method == 8, try leInt(central, p + 34, 2) == 0 else {
                throw Failure.unsupportedArchive
            }
            let checksum = UInt32(truncatingIfNeeded: try leInt(central, p + 16, 4))
            let packed = try leInt(central, p + 20, 4)
            let size = try leInt(central, p + 24, 4)
            let nameSize = try leInt(central, p + 28, 2)
            let extra = try leInt(central, p + 30, 2)
            let comment = try leInt(central, p + 32, 2)
            guard size >= 0, packed >= 0,
                  size <= Self.maxEntryDecompressedBytes,
                  size <= Self.maxTotalDecompressedBytes - totalDecompressed,
                  46 + nameSize + extra + comment <= centralSize - p else {
                throw Failure.invalidArchive
            }
            if method == 0 && packed != size {
                throw Failure.invalidArchive
            }
            let nameData = central.subdata(in: p + 46..<p + 46 + nameSize)
            let name: String
            if (flags & 0x0800) != 0 {
                guard let utf8 = String(data: nameData, encoding: .utf8) else { throw Failure.invalidArchive }
                name = utf8
            } else if let utf8 = String(data: nameData, encoding: .utf8) {
                name = CjkTextCodec.repairSjisAsGbkMojibake(utf8)
            } else {
                let decoded = CjkTextCodec.repairSjisAsGbkMojibake(CjkTextCodec.decodeBestCjkText(nameData))
                guard !decoded.contains("\u{FFFD}") else { throw Failure.invalidArchive }
                name = decoded
            }
            let local = try leInt(central, p + 42, 4)
            guard local >= 0, local <= totalSize - 30 else { throw Failure.invalidArchive }
            let localHeader = try source.readBytes(at: local, count: 30)
            guard try leInt(localHeader, 0, 4) == 0x04034b50,
                  try leInt(localHeader, 8, 2) == method,
                  try leInt(localHeader, 6, 2) == flags else {
                throw Failure.invalidArchive
            }
            let localNameSize = try leInt(localHeader, 26, 2)
            let localExtraSize = try leInt(localHeader, 28, 2)
            guard localNameSize <= totalSize - local - 30,
                  localExtraSize <= totalSize - local - 30 - localNameSize else {
                throw Failure.invalidArchive
            }
            let dataStart = local + 30 + localNameSize + localExtraSize
            guard dataStart <= totalSize, packed <= totalSize - dataStart else {
                throw Failure.invalidArchive
            }
            totalDecompressed += size
            let time = try leInt(central, p + 12, 2)
            let date = try leInt(central, p + 14, 2)
            let modified = gregorian.date(from: DateComponents(
                year: 1980 + (date >> 9),
                month: (date >> 5) & 15,
                day: date & 31,
                hour: time >> 11,
                minute: (time >> 5) & 63,
                second: (time & 31) * 2
            )) ?? Date(timeIntervalSince1970: 0)
            headers.append(EntryHeader(
                name: name,
                uncompressedSize: size,
                compressedSize: packed,
                modified: modified,
                flags: flags,
                method: method,
                checksum: checksum,
                dataOffset: dataStart
            ))
            p += 46 + nameSize + extra + comment
        }
        guard p == centralSize else { throw Failure.invalidArchive }
        return headers
    }

    private static func streamEntry(
        _ header: EntryHeader,
        from source: ZipRandomAccess,
        onChunk: (Data) throws -> Void
    ) throws {
        var runningCrc: uLong = crc32(0, nil, 0)
        var producedBytes = 0

        if header.method == 0 {
            guard header.compressedSize == header.uncompressedSize else {
                throw Failure.invalidArchive
            }
            var offset = header.dataOffset
            var remaining = header.compressedSize
            while remaining > 0 {
                let toRead = min(remaining, streamChunkBytes)
                let chunk = try source.readBytes(at: offset, count: toRead)
                guard chunk.count == toRead else { throw Failure.invalidArchive }
                chunk.withUnsafeBytes { raw in
                    if let base = raw.bindMemory(to: Bytef.self).baseAddress {
                        runningCrc = crc32(runningCrc, base, uInt(chunk.count))
                    }
                }
                try onChunk(chunk)
                offset += toRead
                remaining -= toRead
                producedBytes += toRead
            }
            guard producedBytes == header.uncompressedSize,
                  UInt32(truncatingIfNeeded: runningCrc) == header.checksum else {
                throw Failure.invalidArchive
            }
            return
        }

        var stream = z_stream()
        guard inflateInit2_(&stream, -MAX_WBITS, ZLIB_VERSION, Int32(MemoryLayout<z_stream>.size)) == Z_OK else {
            throw Failure.invalidArchive
        }
        defer { inflateEnd(&stream) }

        var outBuffer = [Bytef](repeating: 0, count: streamChunkBytes)
        var offset = header.dataOffset
        var remainingIn = header.compressedSize
        var finished = false
        var totalConsumed = 0

        while !finished {
            let inChunk: Data
            if remainingIn > 0 {
                let toRead = min(remainingIn, streamChunkBytes)
                inChunk = try source.readBytes(at: offset, count: toRead)
                guard inChunk.count == toRead else { throw Failure.invalidArchive }
                offset += toRead
                remainingIn -= toRead
            } else {
                inChunk = Data()
            }
            let chunkCount = inChunk.count
            try inChunk.withUnsafeBytes { inRaw in
                stream.next_in = UnsafeMutablePointer(mutating: inRaw.bindMemory(to: Bytef.self).baseAddress)
                stream.avail_in = uInt(chunkCount)
                let flushFlag: Int32 = remainingIn == 0 ? Z_FINISH : Z_NO_FLUSH

                while true {
                    let availInBefore = stream.avail_in
                    var producedThisCall = 0
                    let status: Int32 = outBuffer.withUnsafeMutableBufferPointer { outBuf in
                        stream.next_out = outBuf.baseAddress
                        stream.avail_out = uInt(outBuf.count)
                        let res = inflate(&stream, flushFlag)
                        producedThisCall = outBuf.count - Int(stream.avail_out)
                        return res
                    }

                    if producedThisCall > 0 {
                        guard producedThisCall <= header.uncompressedSize - producedBytes else {
                            throw Failure.invalidArchive
                        }
                        let chunkData = outBuffer.withUnsafeBufferPointer { fullBuf -> Data in
                            if let base = fullBuf.baseAddress {
                                runningCrc = crc32(runningCrc, base, uInt(producedThisCall))
                                return Data(bytes: base, count: producedThisCall)
                            }
                            return Data()
                        }
                        try onChunk(chunkData)
                        producedBytes += producedThisCall
                    }

                    if status == Z_STREAM_END {
                        finished = true
                        break
                    }
                    if status == Z_OK {
                        if stream.avail_out == 0 {
                            continue
                        }
                        if stream.avail_in > 0 {
                            if producedThisCall == 0 && stream.avail_in == availInBefore {
                                throw Failure.invalidArchive
                            }
                            continue
                        }
                        if remainingIn == 0 {
                            throw Failure.invalidArchive
                        }
                        break
                    }
                    if status == Z_BUF_ERROR {
                        if stream.avail_out == 0 {
                            continue
                        }
                        if stream.avail_in == 0 && remainingIn > 0 {
                            break
                        }
                        throw Failure.invalidArchive
                    }
                    throw Failure.invalidArchive
                }
                totalConsumed += chunkCount - Int(stream.avail_in)
            }
        }

        guard remainingIn == 0,
              totalConsumed == header.compressedSize,
              producedBytes == header.uncompressedSize,
              UInt32(truncatingIfNeeded: runningCrc) == header.checksum else {
            throw Failure.invalidArchive
        }
    }

    static func extractEntries(
        from url: URL,
        validateHeaders: ([EntryHeader]) throws -> Void = { _ in },
        extract: (EntryHeader, ((Data) throws -> Void) throws -> Void) throws -> Void
    ) throws {
        let source = try FileZipSource(url: url)
        defer { source.close() }
        try extractEntries(from: source, validateHeaders: validateHeaders, extract: extract)
    }

    static func extractEntries(
        from rawBytes: Data,
        validateHeaders: ([EntryHeader]) throws -> Void = { _ in },
        extract: (EntryHeader, ((Data) throws -> Void) throws -> Void) throws -> Void
    ) throws {
        let source = DataZipSource(rawBytes)
        try extractEntries(from: source, validateHeaders: validateHeaders, extract: extract)
    }

    private static func extractEntries(
        from source: ZipRandomAccess,
        validateHeaders: ([EntryHeader]) throws -> Void,
        extract: (EntryHeader, ((Data) throws -> Void) throws -> Void) throws -> Void
    ) throws {
        let headers = try parseHeaders(from: source)
        try validateHeaders(headers)
        for header in headers {
            var consumed = false
            try extract(header) { onChunk in
                consumed = true
                try streamEntry(header, from: source, onChunk: onChunk)
            }
            if !consumed {
                try streamEntry(header, from: source) { _ in }
            }
        }
    }

    static func read(_ url: URL) throws -> [Entry] {
        var entries: [Entry] = []
        try extractEntries(from: url, validateHeaders: { headers in
            entries.reserveCapacity(headers.count)
        }) { header, readChunks in
            var data = Data()
            data.reserveCapacity(header.uncompressedSize)
            try readChunks { chunk in
                data.append(chunk)
            }
            entries.append(Entry(name: header.name, data: data, modified: header.modified))
        }
        return entries
    }

    static func read(data rawBytes: Data) throws -> [Entry] {
        var entries: [Entry] = []
        try extractEntries(from: rawBytes, validateHeaders: { headers in
            entries.reserveCapacity(headers.count)
        }) { header, readChunks in
            var data = Data()
            data.reserveCapacity(header.uncompressedSize)
            try readChunks { chunk in
                data.append(chunk)
            }
            entries.append(Entry(name: header.name, data: data, modified: header.modified))
        }
        return entries
    }
}

private extension Data {
    mutating func put16(_ value: UInt16) { append(UInt8(value & 255)); append(UInt8(value >> 8)) }
    mutating func put32(_ value: UInt32) { put16(UInt16(value & 65535)); put16(UInt16(value >> 16)) }
}
