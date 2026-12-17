"""macOS app-owned downloads and platform control styling."""
def adapt_queue(name, s, block):
 if name=='OnlineGameCatalog':
  s=s.replace('struct OnlineGame: Identifiable', 'struct OnlineGame: Identifiable, Codable').replace('struct OnlineGameManifest: Decodable', 'struct OnlineGameManifest: Codable').replace('struct Entry: Decodable', 'struct Entry: Codable')
 if name=='ModCatalog':
  s=s.replace('struct ModReleaseEntry: Equatable', 'struct ModReleaseEntry: Equatable, Codable')
 if name=='UncensoredPatch':
  s=s.replace('struct UncensoredPatchManifest: Equatable', 'struct UncensoredPatchManifest: Equatable, Codable')
 if name in ['UncensoredPatch', 'ModInstaller']:
  s=s.replace('@Published private(set) var progressText = ""', '@Published private(set) var progressText = ""\n    @Published private(set) var completedBytes: Int64 = 0\n    @Published private(set) var totalBytes: Int64 = 0')
 if name=='UncensoredPatch':
  s=s.replace('progressText = hubText("准备下载无码补丁…"); fraction = 0', 'completedBytes = 0; totalBytes = manifest.size\n        progressText = hubText("准备下载无码补丁…"); fraction = 0')
  s=s.replace('self.fraction = frac', 'self.fraction = frac\n                        self.completedBytes = clampedDone; self.totalBytes = effTotal')
 if name=='ModInstaller':
  s=s.replace('let archive = try self.download(release, games: game.deletingLastPathComponent(), prefix: prefix)', 'let knownTotal = steps.allSatisfy { $0.expectedSize > 0 }\n                let before = knownTotal ? steps.prefix(index).reduce(Int64(0)) { $0 + $1.expectedSize } : 0\n                let planned = knownTotal ? steps.reduce(Int64(0)) { $0 + $1.expectedSize } : 0\n                let archive = try self.download(release, games: game.deletingLastPathComponent(), prefix: prefix) { done, total in\n                    let sum = before + done; let maximum = knownTotal ? planned : total\n                    self.report(prefix + release.fileName, maximum > 0 ? Double(sum) / Double(maximum) : nil)\n                    DispatchQueue.main.async { self.completedBytes = sum; self.totalBytes = maximum }\n                }')
 if name=='HubTheme':
  s=s.replace('let configuration: Configuration', '@Environment(\\.isEnabled) private var isEnabled\n        let configuration: Configuration')
  s=s.replace('.foregroundColor(HubTheme.onPrimary)', '.foregroundColor(isEnabled ? HubTheme.onPrimary : HubTheme.secondary)')
  s=s.replace('.background(HubTheme.primary.opacity(configuration.isPressed ? 0.75 : 1))', '.background(isEnabled ? HubTheme.primary.opacity(configuration.isPressed ? 0.75 : 1) : HubTheme.variant)')
 if name=='OnlineGameDetailView':
  s=s.replace('@HubLocalizedText private var localized', '@HubLocalizedText private var localized\n    @ObservedObject private var queue = DownloadQueue.shared')
  s=s.replace('if selected && download.running {', 'DownloadQueueStatus(key: DownloadQueue.gameKey(game))\n                if selected && download.running {',1)
  s=s.replace('Label(selected && download.failure != nil ? "继续下载" : "下载游戏", systemImage: "arrow.down.circle")', 'Label(queue.contains(DownloadQueue.gameKey(game)) ? macText("已加入隊列", "Queued") : macText("加入下載隊列", "Add to downloads"), systemImage: "arrow.down.circle")')
  s=s.replace('.disabled(download.running || library.importing || library.launching)', '.disabled(queue.contains(DownloadQueue.gameKey(game)))')
  s=s.replace('if download.running { Text("另有下载进行中").font(.subheadline).foregroundColor(HubTheme.secondary) }', '')
  s=s.replace('download.start(game, manifest: manifest, library: library)', 'queue.addGame(game, manifest: manifest, library: library)')
 if name=='UncensoredPatchView':
  s=s.replace('@StateObject private var installer = UncensoredPatchInstaller()', '@ObservedObject private var queue = DownloadQueue.shared\n    private var queued: Bool { queue.containsTarget(game.url) }')
  s=s.replace('installer.install(manifest, to: game.url)', 'queue.addPatch(manifest, to: game.url, library: library)')
  s=s.replace('installed ? localized("重新安装 · %@", ModCatalog.formatSize(manifest.size)) : localized("下载并安装 · %@", ModCatalog.formatSize(manifest.size))', 'queued ? macText("已加入隊列", "Queued") : macText("加入下載隊列 · ", "Add to downloads · ") + ModCatalog.formatSize(manifest.size)')
  s=block(s,'            .overlay {','')
  s=block(s,'        .onChange(of: installer.isRunning)', '        .onChange(of: queue.records.map { $0.state }) { _ in refreshState(); library.refresh() }')
  s=s.replace('.interactiveDismissDisabled(installer.isRunning)', '').replace('Button("完成") { dismiss() }.disabled(installer.isRunning)', 'Button("完成") { dismiss() }')
  s=s.replace('.listStyle(.inset).modifier(HubListStyle())\n            .disabled(installer.isRunning)', '.listStyle(.inset).modifier(HubListStyle())')
  s=s.replace('installer.isRunning', 'queued')
  s=s.replace('Button("卸载无码补丁", role: .destructive) { confirmUninstall = true }\n                            .disabled(queued)', 'Button("卸载无码补丁", role: .destructive) { confirmUninstall = true }\n                            .disabled(queued || library.macRunningGamePaths.contains(MacPaths.identity(game.url)))')
  s=s.replace('if let notice {', 'Section { DownloadQueueStatus(key: DownloadQueue.patchKey(game.url)) }.listRowBackground(HubTheme.surface)\n                if let notice {',1)
 if name=='ModManagerModel':
  s=s.replace('installer.installOnlinePlan(steps, to: directory, descriptor: descriptor)', 'DownloadQueue.shared.addMod(steps, to: directory, descriptor: descriptor)')
 if name=='ModManagerView':
  s=s.replace('@HubLocalizedText private var localized', '@HubLocalizedText private var localized\n    @ObservedObject private var queue = DownloadQueue.shared\n    private var queued: Bool { queue.containsTarget(model.directory) }')
  s=s.replace('.disabled(model.updateDisabled)', '.disabled(model.updateDisabled || queue.contains(DownloadQueue.modKey(model.directory)))')
  s=s.replace('Label(model.updateTitle(in: localized.language)', 'Label(queue.contains(DownloadQueue.modKey(model.directory)) ? macText("MOD 已加入隊列", "MOD queued") : model.updateTitle(in: localized.language)')
  s=s.replace('}.buttonStyle(.plain)\n                    Button(localized(model.descriptor', '}.buttonStyle(.plain).disabled(queued)\n                    Button(localized(model.descriptor')
  s=s.replace('.disabled(!model.canRestore)', '.disabled(!model.canRestore || queued || library.macRunningGamePaths.contains(MacPaths.identity(model.directory)))')
  s=s.replace('.disabled(queued)', '.disabled(queued || library.macRunningGamePaths.contains(MacPaths.identity(model.directory)))')
  s=s.replace('Button("完成") { dismiss() }.disabled(model.busy || queued)', 'Button("完成") { dismiss() }.disabled(model.busy)')
  s=s.replace('.onChange(of: model.busy)', '.onChange(of: queue.records.map { $0.state }) { _ in model.refreshInstalled(); library.refresh() }\n        .onChange(of: model.busy)',1)
 if name=='ModReleaseDetail':
  s=s.replace('@HubLocalizedText private var localized', '@HubLocalizedText private var localized\n    @ObservedObject private var queue = DownloadQueue.shared')
  s=s.replace('.disabled(model.busy)', '.disabled(model.busy || queue.contains(DownloadQueue.modKey(model.directory)))')
 if name=='GameDetailView':
  def must_replace(text, old, new):
   if old not in text:
    raise AssertionError(f'queue-pages.py pattern missing in GameDetailView: {old!r}')
   return text.replace(old, new)
  s=must_replace(s, '@HubLocalizedText private var localized', '@HubLocalizedText private var localized\n    @ObservedObject private var queue = DownloadQueue.shared')
  s=must_replace(s, '}.buttonStyle(HubPrimaryButton()).padding(.top, 8)', '}.buttonStyle(HubPrimaryButton()).disabled(queue.containsTarget(active.url)).padding(.top, 8)')
  s=must_replace(s, 'Button(role: .destructive) { deleting = true }', 'Button(role: .destructive) { if !queue.containsTarget(active.url) { deleting = true } }')
  s=must_replace(s, '                    }\n                }\n            }.padding(20)', '                    }.disabled(queue.containsTarget(active.url))\n                }\n            }.padding(20)')
  s=must_replace(s, 'Label("删除游戏", systemImage: "trash")', 'Label("删除游戏", systemImage: "trash").opacity(queue.containsTarget(active.url) ? 0.35 : 1)')
  s=must_replace(s, 'queue.containsTarget(active.url)', '(queue.containsTarget(active.url) || library.macRunningGamePaths.contains(MacPaths.identity(active.url)))')
  saves_old = '''                        Button {
                            guard let resolved = bootMatchedState else { return }
                            destination = .saves(saveDirectoryName: resolved.saveDirectoryName)
                        } label: {
                            HubActionLabel(title: "存档管理", symbol: "externaldrive")
                        }
                        .buttonStyle(.plain)
                        .disabled(bootMatchedState == nil)
                        .opacity(bootMatchedState == nil ? 0.5 : 1)'''
  saves_new = '''                        Button {
                            guard let resolved = bootMatchedState else { return }
                            destination = .saves(
                                saveDirectoryName: MacPaths.saveSyncName(game: active, name: resolved.saveDirectoryName, bootEntry: activeBootEntry),
                                savesDirectory: resolved.savesDirectory
                            )
                        } label: {
                            HubActionLabel(title: "存档管理", symbol: "externaldrive")
                        }
                        .buttonStyle(.plain)
                        .disabled(bootMatchedState == nil || library.macRunningGamePaths.contains(MacPaths.identity(active.url)))
                        .opacity((bootMatchedState == nil || library.macRunningGamePaths.contains(MacPaths.identity(active.url))) ? 0.5 : 1)'''
  s=must_replace(s, saves_old, saves_new)
  editor_old = '''                            Button {
                                guard let resolved = bootMatchedState else { return }
                                destination = .editor(savesDirectory: resolved.savesDirectory)
                            } label: {
                                HubActionLabel(title: "修改存档", symbol: "slider.horizontal.3")
                            }
                            .buttonStyle(.plain)
                            .disabled(bootMatchedState == nil)
                            .opacity(bootMatchedState == nil ? 0.5 : 1)'''
  editor_new = '''                            Button {
                                guard let resolved = bootMatchedState else { return }
                                destination = .editor(savesDirectory: resolved.savesDirectory)
                            } label: {
                                HubActionLabel(title: "修改存档", symbol: "slider.horizontal.3")
                            }
                            .buttonStyle(.plain)
                            .disabled(bootMatchedState == nil || library.macRunningGamePaths.contains(MacPaths.identity(active.url)))
                            .opacity((bootMatchedState == nil || library.macRunningGamePaths.contains(MacPaths.identity(active.url))) ? 0.5 : 1)'''
  s=must_replace(s, editor_old, editor_new)
 if name=='LauncherView':
  s=s.replace('private struct LauncherGameStatusBadge: View {', 'private struct LauncherGameStatusBadge: View {\n    @ObservedObject private var queue = DownloadQueue.shared')
  s=s.replace('let installing = catalogID != nil && download.running && download.activeID == catalogID', 'let queued = catalogID.flatMap { id in queue.records.last { $0.key == "game:" + id && [.waiting, .running, .stopping, .paused].contains($0.state) } }\n        let installing = queued != nil')
  s=s.replace('.disabled(download.running)', '.disabled(HubTransferActivity.isActive || DownloadQueue.shared.records.contains { $0.state == .running || $0.state == .stopping })')
  s=s.replace('@HubLocalizedText private var localized', '@HubLocalizedText private var localized\n    @ObservedObject private var queue = DownloadQueue.shared')
  s=s.replace('let installing = onlineDownload.running && onlineDownload.activeID == entry.catalog?.id', 'let queued = entry.catalog.flatMap { game in queue.records.last { $0.key == DownloadQueue.gameKey(game) && [.waiting, .running, .stopping, .paused].contains($0.state) } }\n        let installing = queued != nil')
  s=s.replace('title: installing ? "下载中" :', 'title: queued?.state.label ??')
  s=s.replace('.disabled(onlineDownload.running)', '.disabled(HubTransferActivity.isActive || DownloadQueue.shared.records.contains { $0.state == .running || $0.state == .stopping })')
 return s
