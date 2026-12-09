import Foundation
let root = URL(fileURLWithPath: CommandLine.arguments[1])
let input = root.appendingPathComponent("ios/App/zh-Hans.lproj/Localizable.strings")
let values = try PropertyListSerialization.propertyList(from: Data(contentsOf: input), format: nil) as! [String:String]
let converted = values.mapValues { $0.applyingTransform(StringTransform("Simplified-Traditional"), reverse: false) ?? $0 }
let directory = root.appendingPathComponent("macos/Resources/zh-Hant.lproj")
try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
try PropertyListSerialization.data(fromPropertyList: converted, format: .binary, options: 0).write(to: directory.appendingPathComponent("Localizable.strings"))
