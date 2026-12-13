import Foundation
import SwiftUI

enum ReleaseNotes {
    struct Line {
        let content: String
        var heading = false
        var marker: String?
        var code = false
    }

    static func lines(_ notes: String, sectionTitle: String? = nil) -> [Line] {
        var result: [Line] = []
        var fence: Substring?
        var code: [Substring] = []
        for raw in notes.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline) {
            // Fences can be indented up to three spaces. Keep their contents verbatim.
            let start = raw.drop { $0 == " " }
            let validIndent = !raw.hasPrefix("    ")
            if let opening = fence {
                if validIndent, start.hasPrefix(opening),
                   start.drop(while: { $0 == opening.first }).allSatisfy(\.isWhitespace) {
                    result.append(Line(content: code.joined(separator: "\n"), code: true))
                    code.removeAll()
                    fence = nil
                } else {
                    code.append(raw)
                }
                continue
            }
            if validIndent, let first = start.first, first == "`" || first == "~" {
                let delimiter = start.prefix { $0 == first }
                if delimiter.count >= 3, first == "~" || !start[delimiter.endIndex...].contains("`") {
                    fence = delimiter
                    continue
                }
            }
            let text = raw.trimmingCharacters(in: .whitespaces)
            guard !text.isEmpty else { continue }
            let hashes = text.prefix { $0 == "#" }
            if (1...6).contains(hashes.count), text.dropFirst(hashes.count).first?.isWhitespace == true {
                let title = text.dropFirst(hashes.count).trimmingCharacters(in: .whitespaces)
                if result.isEmpty && title == sectionTitle { continue }
                result.append(Line(content: title, heading: true))
                continue
            }

            let token = text.prefix { !$0.isWhitespace }
            let digits = token.dropLast()
            let marker: String?
            if token == "-" || token == "*" || token == "+" {
                marker = "•"
            } else if (token.last == "." || token.last == ")"), (1...9).contains(digits.count),
                      digits.allSatisfy({ $0.isASCII && $0.isNumber }) {
                marker = String(token)
            } else {
                marker = nil
            }
            if let marker = marker, token.endIndex < text.endIndex {
                let indent = raw.prefix(while: \.isWhitespace)
                result.append(Line(content: text[token.endIndex...].trimmingCharacters(in: .whitespaces),
                                   marker: String(indent) + marker))
            } else {
                result.append(Line(content: text))
            }
        }
        if fence != nil { result.append(Line(content: code.joined(separator: "\n"), code: true)) }
        return result
    }

    // Keep the whole note, including list labels, in one selectable Text.
    static func formatted(_ lines: [Line]) -> AttributedString {
        var result = AttributedString()
        for (index, line) in lines.enumerated() {
            if index > 0 { result.append(AttributedString(line.heading ? "\n\n" : "\n")) }
            if let marker = line.marker { result.append(AttributedString(marker + " ")) }
            if line.code {
                var code = AttributedString(line.content)
                code.inlinePresentationIntent = .code
                result.append(code)
            } else {
                result.append(inline(line.content, heading: line.heading))
            }
        }
        return result
    }

    static func inline(_ source: String, heading: Bool = false) -> AttributedString {
        guard let parsed = try? AttributedString(markdown: source, options: .init(
            interpretedSyntax: .inlineOnlyPreservingWhitespace
        )) else { return AttributedString(source) }

        // Release text is remote. Keep inline styling and web links, never image attachments or app links.
        var result = AttributedString()
        for run in parsed.runs {
            var span = AttributedString(String(parsed[run.range].characters))
            var intent = run.inlinePresentationIntent ?? []
            if heading { intent.insert(.stronglyEmphasized) }
            if !intent.isEmpty { span.inlinePresentationIntent = intent }
            if let link = run.link, let scheme = link.scheme?.lowercased(),
               (scheme == "https" || scheme == "http"), link.host?.isEmpty == false {
                span.link = link
            }
            result.append(span)
        }
        return result
    }
}

struct ReleaseNotesView: View {
    let notes: String
    var sectionTitle: String?
    var fallback = ""

    var body: some View {
        let lines = ReleaseNotes.lines(notes, sectionTitle: sectionTitle)
        Text(lines.isEmpty ? AttributedString(fallback) : ReleaseNotes.formatted(lines))
            .lineSpacing(4)
    }
}
