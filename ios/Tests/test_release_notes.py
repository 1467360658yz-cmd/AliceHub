import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("swift"), "Swift is required to run the release-note parser")
class ReleaseNotesTests(unittest.TestCase):
    def check_parser(self, checks):
        source = (ROOT / "ios/App/ReleaseNotes.swift").read_text(encoding="utf-8")
        parser = source.split("\n    static func formatted", 1)[0].replace("import SwiftUI\n", "") + "\n}\n"
        result = subprocess.run(["swift", "-"], input=parser + checks, text=True,
                                capture_output=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_fenced_code_at_start_of_list_item(self):
        self.check_parser(r"""
let link = "[Download](https://example.org/download)"
let literal = "[literal](https://example.org/code)"

let bullet = ReleaseNotes.lines("- ```sh\n  " + literal + "\n  ```\n\n  " + link + "\n\n### Assets\n" + link)
precondition(bullet.map(\.content) == ["  " + literal, link, "Assets", link])
precondition(bullet.map(\.code) == [true, false, false, false])
precondition(bullet.map(\.heading) == [false, false, true, false])
precondition(bullet.map(\.marker) == ["•", nil, nil, nil])

let ordered = ReleaseNotes.lines("  12) ~~~~sh\n      ~~~\n      " + literal + "\n      ~~~~~\n      " + link)
precondition(ordered.map(\.content) == ["      ~~~\n      " + literal, link])
precondition(ordered.map(\.code) == [true, false])
precondition(ordered.map(\.marker) == ["  12)", nil])

let separate = ReleaseNotes.lines("- Setup\n\n  ```sh\n  " + literal + "\n  ```\n\n  " + link)
precondition(separate.map(\.content) == ["Setup", "  " + literal, link])
precondition(separate.map(\.code) == [false, true, false])

let plain = ReleaseNotes.lines("- " + link)
precondition(plain.count == 1 && !plain[0].code && plain[0].content == link)
""")

    def test_list_fences_measure_tab_indentation_in_columns(self):
        self.check_parser(r"""
let link = "[After](https://example.org)"
let ordered = ReleaseNotes.lines("10. ~~~sh\n\techo hello\n\t~~~\n" + link)
precondition(ordered.map(\.content) == ["\techo hello", link])
precondition(ordered.map(\.code) == [true, false])
precondition(ordered.map(\.marker) == ["10.", nil])

let bullet = ReleaseNotes.lines("  +\t```sh\n\t# comment\n\t- literal\n\t\t```\n \t```\n" + link)
precondition(bullet.map(\.content) == ["\t# comment\n\t- literal\n\t\t```", link])
precondition(bullet.map(\.code) == [true, false])
precondition(bullet.map(\.marker) == ["  •", nil])
precondition(bullet.allSatisfy { !$0.heading })

let parenthesized = ReleaseNotes.lines("1)\t  ~~~sh\n\t\t~~~\n" + link)
precondition(parenthesized.map(\.content) == ["", link])
precondition(parenthesized.map(\.code) == [true, false])
precondition(parenthesized.map(\.marker) == ["1)", nil])

let overPadded = ReleaseNotes.lines("* \t\t~~~sh\n" + link)
precondition(overPadded.map(\.content) == ["~~~sh", link])
precondition(overPadded.allSatisfy { !$0.code })
""")


if __name__ == "__main__":
    unittest.main()
