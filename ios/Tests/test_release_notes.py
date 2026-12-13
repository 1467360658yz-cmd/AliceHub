import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("swift"), "Swift is required to run the release-note parser")
class ReleaseNotesTests(unittest.TestCase):
    def test_fenced_code_at_start_of_list_item(self):
        source = (ROOT / "ios/App/ReleaseNotes.swift").read_text(encoding="utf-8")
        parser = source.split("\n    static func formatted", 1)[0].replace("import SwiftUI\n", "") + "\n}\n"
        checks = r"""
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
"""
        result = subprocess.run(["swift", "-"], input=parser + checks, text=True,
                                capture_output=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
