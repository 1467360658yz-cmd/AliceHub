import SwiftUI

extension DownloadQueue.State {
    var label: String {
        switch self {
        case .waiting: return macText("等待下載", "Queued")
        case .running: return macText("下載／安裝中", "Downloading / installing")
        case .stopping: return macText("正在停止…", "Stopping…")
        case .paused: return macText("已暫停", "Paused")
        case .completed: return hubText("已完成")
        case .failed: return macText("下載失敗", "Failed")
        case .cancelled: return hubText("已取消")
        }
    }
}
struct DownloadQueueView: View {
    @ObservedObject private var queue = DownloadQueue.shared
    @Environment(\.dismiss) private var dismiss
    @State private var cancelling: UUID?
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(macText("下載隊列", "Downloads")).font(.title2.bold())
                Spacer()
                Button(macText("清除完成／取消記錄", "Clear completed / cancelled")) { queue.clearFinished() }
                Button(hubText("完成")) { dismiss() }.keyboardShortcut(.cancelAction)
            }.padding(20)
            Divider()
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    Text(macText("依序下載與安裝。可離開頁面或縮小視窗；重新開啟應用後，按「繼續」恢復未完成任務。", "Downloads install one at a time. You can browse or minimize the window. After reopening the app, resume unfinished tasks here."))
                        .font(.callout).foregroundColor(.secondary)
                    Text(macText("暫停：保留任務，稍後可繼續，其他任務照常下載。取消：退出待下載隊列，保留快取，可從歷史記錄重新加入。兩者都不刪除遊戲或存檔。", "Pause keeps the task for later; other queued tasks continue. Cancel removes it from pending downloads and keeps cached files for Add again. Neither deletes games or saves."))
                        .font(.caption).foregroundColor(.secondary)
                    if queue.records.isEmpty {
                        Label(macText("尚無下載任務", "No downloads yet"), systemImage: "tray").frame(maxWidth: .infinity).padding(40)
                    }
                    ForEach([false, true], id: \.self) { history in
                        let items = queue.records.filter { [.completed, .failed, .cancelled].contains($0.state) == history }
                        if !items.isEmpty { Text(history ? macText("歷史記錄", "History") : macText("待下載與進行中", "Pending and active")).font(.headline) }
                        ForEach(items) { record in
                        VStack(alignment: .leading, spacing: 10) {
                            HStack { Text(record.title).font(.headline); Spacer(); Text(record.state.label).foregroundColor(record.state == .failed ? .orange : .secondary) }
                            if [.running, .stopping, .paused].contains(record.state), let fraction = record.fraction { ProgressView(value: fraction) }
                            if let progress = record.progressLabel { Text(progress).font(.subheadline.monospacedDigit()) }
                            if !record.detail.isEmpty { Text(record.detail).font(.caption).foregroundColor(.secondary).textSelection(.enabled) }
                            HStack {
                                if [.running, .waiting].contains(record.state) { Button(macText("暫停下載", "Pause download")) { queue.pause(record.id) } }
                                if [.paused, .failed, .cancelled].contains(record.state) { Button(record.state == .paused ? macText("繼續下載", "Resume download") : record.state == .cancelled ? macText("重新加入", "Add again") : hubText("重试")) { queue.resume(record.id) } }
                                if record.state == .waiting { Button(macText("下一個下載", "Download next")) { queue.prioritize(record.id) } }
                                if [.running, .waiting, .paused].contains(record.state) { Button(macText("取消任務", "Cancel task"), role: .destructive) { cancelling = record.id } }
                            }.buttonStyle(.bordered)
                        }.padding(16).frame(maxWidth: .infinity, alignment: .leading)
                            .background(HubTheme.surface).clipShape(RoundedRectangle(cornerRadius: 12))
                    }
                    }
                    if let error = queue.storageError { Text(macText("隊列儲存失敗：", "Could not save queue: ") + error).foregroundColor(.orange) }
                }.padding(20)
            }
        }.background(HubTheme.background).modifier(MacSheetSize()).modifier(HubAppearanceModifier())
            .alert(macText("取消這個下載任務？", "Cancel this download task?"), isPresented: Binding(get: { cancelling != nil }, set: { if !$0 { cancelling = nil } })) {
                Button(macText("保留任務", "Keep task"), role: .cancel) { cancelling = nil }
                Button(macText("取消任務", "Cancel task"), role: .destructive) { if let id = cancelling { queue.cancel(id) }; cancelling = nil }
            } message: {
                Text(macText("任務將退出待下載隊列，不會自動恢復。已下載快取會保留，可從歷史記錄重新加入；不會刪除已安裝遊戲或存檔。若只是稍後繼續，請選「暫停下載」。", "The task will leave pending downloads and will not resume automatically. Cached files remain for Add again; installed games and saves are untouched. To continue later, choose Pause download instead."))
            }
    }
}
struct DownloadQueueBar: View {
    @ObservedObject private var queue = DownloadQueue.shared
    @State private var presented = false
    var body: some View {
        Button { presented = true } label: {
            HStack(spacing: 12) {
                Image(systemName: "arrow.down.circle")
                Text(macText("下載隊列", "Downloads") + (queue.unfinished > 0 ? " · \(queue.unfinished)" : ""))
                if let active = queue.records.first(where: { [.running, .stopping].contains($0.state) }) {
                    Text(active.title).lineLimit(1).foregroundColor(.secondary)
                    if let fraction = active.fraction { ProgressView(value: fraction).frame(width: 120); Text(active.progressLabel ?? "\(Int(fraction * 100))%").monospacedDigit() }
                }
                Spacer()
                Image(systemName: "chevron.up")
            }.padding(.horizontal, 20).padding(.vertical, 10).contentShape(Rectangle())
        }.buttonStyle(.plain).background(HubTheme.surface)
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(macText("下載隊列", "Downloads"))
            .accessibilityAddTraits(.isButton)
            .accessibilityValue("\(queue.unfinished)")
            .sheet(isPresented: $presented) { DownloadQueueView() }
    }
}
struct DownloadQueueStatus: View {
    let key: String
    @ObservedObject private var queue = DownloadQueue.shared
    @State private var presented = false
    var body: some View {
        if let record = queue.records.last(where: { $0.key == key }) {
            VStack(alignment: .leading, spacing: 8) {
                HStack { Text(record.state.label); Spacer(); Button(macText("查看下載隊列", "View downloads")) { presented = true }.buttonStyle(.borderless) }
                if record.state == .running, let fraction = record.fraction { ProgressView(value: fraction) }
                if let progress = record.progressLabel { Text(progress).font(.caption.monospacedDigit()) }
                if !record.detail.isEmpty { Text(record.detail).font(.caption).foregroundColor(.secondary) }
            }.padding(.vertical, 8).sheet(isPresented: $presented) { DownloadQueueView() }
        }
    }
}
