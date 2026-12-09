import Foundation

enum MacFileExport {
    static func copyAtomically(from source: URL, to destination: URL) throws {
        let files = FileManager.default
        let stage = destination.deletingLastPathComponent().appendingPathComponent(".alicehub-export-" + UUID().uuidString)
        defer { try? files.removeItem(at: stage) }
        try files.copyItem(at: source, to: stage)
        if files.fileExists(atPath: destination.path) {
            _ = try files.replaceItemAt(destination, withItemAt: stage)
        } else { try files.moveItem(at: stage, to: destination) }
    }
}

