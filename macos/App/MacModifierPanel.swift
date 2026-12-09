import SwiftUI
import AppKit

struct MacModifierPanel: View {
    let client: MacModifierClient
    let gameID: String
    @Environment(\.dismiss) private var dismiss
    @State private var failure = false
    @State private var speed = 100
    @State private var skip = false
    @State private var scale: GameDisplayScale?
    var body: some View {
        VStack(spacing: 0) {
            if client.engine == "system4" {
                HStack {
                    Toggle(macLocalized("Ctrl 快進"), isOn: Binding(get: { skip }, set: { skip = $0; MacModifierClient.send("skip", ["enabled": $0]) }))
                    Spacer()
                    Text(macLocalized("遊戲倍速") + " · " + String(format: "%.2f×", Double(speed) / 100))
                    Slider(value: Binding(get: { Double(speed) }, set: {
                        speed = Int($0)
                        MacModifierClient.send("speed", ["speed": speed])
                        UserDefaults.standard.set(speed, forKey: "modifier.speed." + gameID)
                    }), in: 50...500, step: 1).frame(width: 200)

                }.padding()
                Divider()
            }
        ModifierView(dismiss: { dismiss() }, editScale: { _, value in scale = value })
        }
            .frame(width: min(900, (NSScreen.main?.visibleFrame.width ?? 1100) - 120), height: min(720, (NSScreen.main?.visibleFrame.height ?? 900) - 120))
            .onAppear {
                if client.engine == "system4", let controls = try? client.request("getControls") {
                    speed = controls["speed"] as? Int ?? 100; skip = controls["skip"] as? Bool ?? false
                }
            }
            .onReceive(NotificationCenter.default.publisher(for: MacModifierClient.failure)) { _ in failure = true }
            .alert(hubText("执行失败"), isPresented: $failure) {
                Button(hubText("完成")) { dismiss() }
            } message: { Text(macLocalized("遊戲已退出或暫停，請恢復遊戲後重新開啟修改器。")) }
            .sheet(item: $scale) { item in
                GameDisplayScaleEditor(scale: item, initialPercent: item.percent(for: gameID), live: true, preview: { value in
                    ModifierBridge.applyDisplayScale(for: gameID, preview: (item, value))
                }, finish: { value in
                    if let value { item.save(value, for: gameID) }
                    ModifierBridge.applyDisplayScale(for: gameID)
                    scale = nil
                }).frame(minWidth: 600, minHeight: 400)
            }
    }
}
