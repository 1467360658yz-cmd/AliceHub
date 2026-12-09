import Foundation
@main struct ExportChecks {
    static func main() throws {
        let files = FileManager.default
        let root = files.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try files.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? files.removeItem(at: root) }
        let source = root.appendingPathComponent("source"), target = root.appendingPathComponent("target")
        try Data("new".utf8).write(to: source)
        try MacFileExport.copyAtomically(from: source, to: target)
        try Data("replacement".utf8).write(to: source)
        try MacFileExport.copyAtomically(from: source, to: target)
        let contents = try Data(contentsOf: target), original = try Data(contentsOf: source)
        precondition(contents == original)
        do { try MacFileExport.copyAtomically(from: root.appendingPathComponent("missing"), to: target); preconditionFailure() } catch {}
        let after = try Data(contentsOf: target)
        precondition(after == contents)
        let entries = try files.contentsOfDirectory(atPath: root.path)
        precondition(entries.sorted() == ["source", "target"])
        print("PASS: export create/overwrite, source preservation, failed copy preserves destination, staging cleanup")
    }
}
