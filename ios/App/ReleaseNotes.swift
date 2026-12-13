import Foundation
import SwiftUI

enum ReleaseNotes {
    struct Line {
        let content: String
        var heading = false
        var marker: String?
    }

    static func lines(_ notes: String, sectionTitle: String? = nil) -> [Line] {
        var result: [Line] = []
        for raw in notes.split(whereSeparator: \.isNewline) {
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
                result.append(Line(content: text[token.endIndex...].trimmingCharacters(in: .whitespaces), marker: marker))
            } else {
                result.append(Line(content: text))
            }
        }
        return result
    }

    static func inline(_ source: String) -> AttributedString {
        guard let parsed = try? AttributedString(markdown: source, options: .init(
            interpretedSyntax: .inlineOnlyPreservingWhitespace
        )) else { return AttributedString(source) }

        // Release text is remote. Keep inline styling and web links, never image attachments or app links.
        var result = AttributedString()
        for run in parsed.runs {
            var span = AttributedString(String(parsed[run.range].characters))
            span.inlinePresentationIntent = run.inlinePresentationIntent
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
        VStack(alignment: .leading, spacing: 6) {
            if lines.isEmpty { Text(verbatim: fallback) }
            ForEach(lines.indices, id: \.self) { index in
                let line = lines[index]
                HStack(alignment: .firstTextBaseline, spacing: 6) {
                    if let marker = line.marker { Text(verbatim: marker) }
                    Text(ReleaseNotes.inline(line.content))
                        .fontWeight(line.heading ? .semibold : nil)
                }
                .padding(.top, line.heading && index > 0 ? 6 : 0)
            }
        }
    }
}
