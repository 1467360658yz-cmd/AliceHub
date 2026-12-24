import AppKit
import Foundation
import Darwin

@MainActor
final class MacAiSubtitleOverlay {
    static let shared = MacAiSubtitleOverlay()

    private var panel: NSPanel?
    private var textField: NSTextField?
    private var container: NSView?

    func show(_ text: String, transparent: Bool) {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            hide()
            return
        }
        ensurePanel()
        guard let panel, let textField, let container else { return }
        textField.stringValue = trimmed
        container.layer?.backgroundColor = NSColor.black.withAlphaComponent(transparent ? 0.22 : 0.74).cgColor
        if let screen = NSScreen.main ?? NSScreen.screens.first {
            let visible = screen.visibleFrame
            let width = min(840, max(360, visible.width * 0.65))
            let height: CGFloat = 88
            let x = visible.midX - width / 2
            let y = visible.minY + 32
            panel.setFrame(NSRect(x: x, y: y, width: width, height: height), display: true)
        }
        panel.orderFront(nil)
    }

    func hide() {
        panel?.orderOut(nil)
    }

    private func ensurePanel() {
        if panel != nil { return }
        let p = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 640, height: 84),
            styleMask: [.borderless, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        p.level = .floating
        p.isOpaque = false
        p.backgroundColor = .clear
        p.hasShadow = true
        p.ignoresMouseEvents = true
        p.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]

        let box = NSView(frame: p.contentView?.bounds ?? .zero)
        box.autoresizingMask = [.width, .height]
        box.wantsLayer = true
        box.layer?.cornerRadius = 12
        box.layer?.backgroundColor = NSColor.black.withAlphaComponent(0.74).cgColor

        let label = NSTextField(wrappingLabelWithString: "")
        label.translatesAutoresizingMaskIntoConstraints = false
        label.alignment = .center
        label.font = NSFont.systemFont(ofSize: 16, weight: .semibold)
        label.textColor = .white
        label.maximumNumberOfLines = 4

        box.addSubview(label)
        p.contentView = box
        NSLayoutConstraint.activate([
            label.topAnchor.constraint(equalTo: box.topAnchor, constant: 10),
            label.bottomAnchor.constraint(equalTo: box.bottomAnchor, constant: -10),
            label.leadingAnchor.constraint(equalTo: box.leadingAnchor, constant: 16),
            label.trailingAnchor.constraint(equalTo: box.trailingAnchor, constant: -16),
        ])
        panel = p
        textField = label
        container = box
    }
}

/// POSIX AF_UNIX server speaking the exact 4-byte LE framed protocol in cmake/windows/game_translation.h.
final class MacTranslationServer: @unchecked Sendable {
    let socketPath: String
    let mode: String
    private var listenFd: Int32 = -1
    private let stateLock = NSLock()
    private var stopped = false
    private let queue = DispatchQueue(label: "AliceHub.MacTranslationServer", qos: .userInitiated, attributes: .concurrent)

    init?(config: AiTranslateConfig) {
        guard config.enabled else { return nil }
        let hex = UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
        let path = "/tmp/AliceHub-translation-\(hex).sock"
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { return nil }
        _ = fcntl(fd, F_SETFD, FD_CLOEXEC)

        var addr = sockaddr_un()
        addr.sun_family = sa_family_t(AF_UNIX)
        let pathBytes = Array(path.utf8CString)
        let maxLen = MemoryLayout.size(ofValue: addr.sun_path)
        guard pathBytes.count <= maxLen else {
            close(fd)
            return nil
        }
        withUnsafeMutableBytes(of: &addr.sun_path) { raw in
            for i in 0..<pathBytes.count {
                raw[i] = UInt8(bitPattern: pathBytes[i])
            }
        }
        unlink(path)
        let bound = withUnsafePointer(to: &addr) { ptr -> Int32 in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                bind(fd, sa, socklen_t(MemoryLayout<sockaddr_un>.size))
            }
        }
        guard bound == 0, listen(fd, 16) == 0 else {
            close(fd)
            unlink(path)
            return nil
        }
        chmod(path, 0o600)
        self.socketPath = path
        self.mode = config.isInjectMode ? "inject" : "subtitles"
        self.listenFd = fd
        startAcceptLoop()
    }

    deinit {
        stop()
    }

    func stop() {
        stateLock.lock()
        if stopped {
            stateLock.unlock()
            return
        }
        stopped = true
        let fd = listenFd
        listenFd = -1
        stateLock.unlock()
        if fd >= 0 {
            shutdown(fd, SHUT_RDWR)
            close(fd)
        }
        unlink(socketPath)
        Task { @MainActor in
            MacAiSubtitleOverlay.shared.hide()
        }
    }

    private func startAcceptLoop() {
        queue.async { [weak self] in
            while let self {
                self.stateLock.lock()
                let fd = self.listenFd
                let isStopped = self.stopped
                self.stateLock.unlock()
                if isStopped || fd < 0 { break }

                var clientAddr = sockaddr_un()
                var clientLen = socklen_t(MemoryLayout<sockaddr_un>.size)
                let clientFd = withUnsafeMutablePointer(to: &clientAddr) { ptr -> Int32 in
                    ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sa in
                        accept(fd, sa, &clientLen)
                    }
                }
                if clientFd < 0 {
                    if errno == EINTR { continue }
                    break
                }
                self.queue.async { [weak self] in
                    self?.handleClient(fd: clientFd)
                }
            }
        }
    }

    private func readExact(fd: Int32, count: Int) -> Data? {
        guard count > 0 else { return Data() }
        var buf = Data(count: count)
        var done = 0
        while done < count {
            let n = buf.withUnsafeMutableBytes { raw -> ssize_t in
                guard let base = raw.baseAddress else { return -1 }
                return recv(fd, base.advanced(by: done), count - done, 0)
            }
            if n < 0 {
                if errno == EINTR { continue }
                return nil
            }
            if n == 0 { return nil }
            done += Int(n)
        }
        return buf
    }

    private func writeFramed(fd: Int32, text: String) {
        let bytes = Array(text.utf8)
        guard !bytes.isEmpty, bytes.count <= 8192 else { return }
        var len = UInt32(bytes.count).littleEndian
        var frame = Data(bytes: &len, count: 4)
        frame.append(contentsOf: bytes)
        var done = 0
        while done < frame.count {
            let n = frame.withUnsafeBytes { raw -> ssize_t in
                guard let base = raw.baseAddress else { return -1 }
                return send(fd, base.advanced(by: done), frame.count - done, 0)
            }
            if n < 0 {
                if errno == EINTR { continue }
                return
            }
            if n == 0 { return }
            done += Int(n)
        }
    }

    private func handleClient(fd: Int32) {
        defer { close(fd) }
        var nosig: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, socklen_t(MemoryLayout<Int32>.size))
        guard let hdr = readExact(fd: fd, count: 4) else { return }
        let frameLen = Int(UInt32(hdr[0]) | (UInt32(hdr[1]) << 8) | (UInt32(hdr[2]) << 16) | (UInt32(hdr[3]) << 24))
        guard frameLen > 1, frameLen <= 8193, let payload = readExact(fd: fd, count: frameLen) else { return }
        let kind = payload[0]
        guard let text = String(data: payload.dropFirst(), encoding: .utf8) else { return }
        let cfg = AiTranslateConfig.load()
        guard cfg.enabled else { return }

        switch kind {
        case UInt8(ascii: "C"):
            if let hit = AiTranslateClient.shared.cachedTranslation(for: text.trimmingCharacters(in: .whitespacesAndNewlines), config: cfg) {
                writeFramed(fd: fd, text: hit)
            }
        case UInt8(ascii: "I"):
            final class LockedTranslationBox: @unchecked Sendable {
                private let lock = NSLock()
                private var value: String?
                func set(_ v: String?) {
                    lock.lock()
                    value = v
                    lock.unlock()
                }
                func get() -> String? {
                    lock.lock()
                    defer { lock.unlock() }
                    return value
                }
            }
            let sem = DispatchSemaphore(value: 0)
            let box = LockedTranslationBox()
            Task.detached(priority: .userInitiated) {
                box.set(try? await AiTranslateClient.shared.translate(text, config: cfg))
                sem.signal()
            }
            if sem.wait(timeout: .now() + 20) == .success,
               let translated = box.get(), !translated.isEmpty {
                writeFramed(fd: fd, text: translated)
            }
        case UInt8(ascii: "S"):
            Task.detached(priority: .userInitiated) {
                if let translated = try? await AiTranslateClient.shared.translate(text, config: cfg), !translated.isEmpty {
                    await MainActor.run {
                        MacAiSubtitleOverlay.shared.show(translated, transparent: cfg.transparentSubtitles)
                    }
                }
            }
        case UInt8(ascii: "P"):
            let lines = text.split(separator: "\u{1E}").map { String($0).trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
            for line in lines.prefix(8) {
                Task.detached(priority: .utility) {
                    _ = try? await AiTranslateClient.shared.translate(line, config: cfg)
                }
            }
        default:
            break
        }
    }
}
