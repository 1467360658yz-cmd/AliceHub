import SwiftUI

extension DownloadQueue.State {
    var label: String {
        switch self {
        case .waiting: return macLocalized("等待下載")
        case .running: return macLocalized("下載／安裝中")
        case .stopping: return macLocalized("正在停止…")
        case .paused: return macLocalized("已暫停")
        case .completed: return hubText("已完成")
        case .failed: return macLocalized("下載失敗")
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
                Text(macLocalized("下載隊列")).font(.title2.bold())
                Spacer()
                Button(macLocalized("清除完成／失敗／取消記錄")) { queue.clearFinished() }
                Button(hubText(macLocalized("完成"))) { dismiss() }.keyboardShortcut(.cancelAction)
            }.padding(20)
            Divider()
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    Text(macLocalized("依序下載與安裝。可離開頁面或縮小視窗；重新開啟應用後，按「繼續」恢復未完成任務。"))
                        .font(.callout).foregroundColor(.secondary)
                    Text(macLocalized("暫停：保留任務，稍後可繼續，其他任務照常下載。取消：退出待下載隊列，保留快取，可從歷史記錄重新加入。兩者都不刪除遊戲或存檔。"))
                        .font(.caption).foregroundColor(.secondary)
                    if queue.records.isEmpty {
                        Label(macLocalized("尚無下載任務"), systemImage: "tray").frame(maxWidth: .infinity).padding(40)
                    }
                    ForEach([false, true], id: \.self) { history in
                        let items = queue.records.filter { [.completed, .failed, .cancelled].contains($0.state) == history }
                        if !items.isEmpty { Text(history ? macLocalized("歷史記錄") : macLocalized("待下載與進行中")).font(.headline) }
                        ForEach(items) { record in
                        VStack(alignment: .leading, spacing: 10) {
                            HStack { Text(record.title).font(.headline); Spacer(); Text(record.state.label).foregroundColor(record.state == .failed ? .orange : .secondary) }
                            if [.running, .stopping, .paused].contains(record.state), let fraction = record.fraction { ProgressView(value: fraction) }
                            if let progress = record.progressLabel { Text(progress).font(.subheadline.monospacedDigit()) }
                            if !record.detail.isEmpty { Text(record.detail).font(.caption).foregroundColor(.secondary).textSelection(.enabled) }
                            HStack {
                                if [.running, .waiting].contains(record.state) { Button(macLocalized("暫停下載")) { queue.pause(record.id) } }
                                if [.paused, .failed, .cancelled].contains(record.state) { Button(record.state == .paused ? macLocalized("繼續下載") : record.state == .cancelled ? macLocalized("重新加入") : hubText("重试")) { queue.resume(record.id) } }
                                if record.state == .waiting { Button(macLocalized("下一個下載")) { queue.prioritize(record.id) } }
                                if [.running, .waiting, .paused].contains(record.state) { Button(macLocalized("取消任務"), role: .destructive) { cancelling = record.id } }
                            }.buttonStyle(.bordered)
                        }.padding(16).frame(maxWidth: .infinity, alignment: .leading)
                            .background(HubTheme.surface).clipShape(RoundedRectangle(cornerRadius: 12))
                    }
                    }
                    if let error = queue.storageError { Text(macLocalized("隊列儲存失敗：") + error).foregroundColor(.orange) }
                }.padding(20)
            }
        }.background(HubTheme.background).modifier(MacSheetSize()).modifier(HubAppearanceModifier())
            .alert(macLocalized("取消這個下載任務？"), isPresented: Binding(get: { cancelling != nil }, set: { if !$0 { cancelling = nil } })) {
                Button(macLocalized("保留任務"), role: .cancel) { cancelling = nil }
                Button(macLocalized("取消任務"), role: .destructive) { if let id = cancelling { queue.cancel(id) }; cancelling = nil }
            } message: {
                Text(macLocalized("任務將退出待下載隊列，不會自動恢復。已下載快取會保留，可從歷史記錄重新加入；不會刪除已安裝遊戲或存檔。若只是稍後繼續，請選「暫停下載」。"))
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
                Text(macLocalized("下載隊列") + (queue.unfinished > 0 ? " · \(queue.unfinished)" : ""))
                if let active = queue.records.first(where: { [.running, .stopping].contains($0.state) }) {
                    Text(active.title).lineLimit(1).foregroundColor(.secondary)
                    if let fraction = active.fraction { ProgressView(value: fraction).frame(width: 120); Text(active.progressLabel ?? "\(Int(fraction * 100))%").monospacedDigit() }
                }
                Spacer()
                Image(systemName: "chevron.up")
            }.padding(.horizontal, 20).padding(.vertical, 10).contentShape(Rectangle())
        }.buttonStyle(.plain).background(HubTheme.surface)
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(macLocalized("下載隊列"))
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
                HStack { Text(record.state.label); Spacer(); Button(macLocalized("查看下載隊列")) { presented = true }.buttonStyle(.borderless) }
                if record.state == .running, let fraction = record.fraction { ProgressView(value: fraction) }
                if let progress = record.progressLabel { Text(progress).font(.caption.monospacedDigit()) }
                if !record.detail.isEmpty { Text(record.detail).font(.caption).foregroundColor(.secondary) }
            }.padding(.vertical, 8).sheet(isPresented: $presented) { DownloadQueueView() }
        }
    }
}
