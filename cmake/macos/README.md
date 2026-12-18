# Experimental macOS port

Apple Silicon (`arm64`) and Intel (`x86_64`), deployment target macOS 13.
This is a local experimental port, not an upstream release. It reuses the POSIX
Linux launcher and engine integration with `ALICEHUB_MACOS` overrides.

## Build

Requires Xcode command-line tools, Python 3 with Pillow, CMake >= 3.24 and Ninja.
No Homebrew installation is required. For example, create a local virtualenv and
install `cmake ninja pillow`, activate it, then run:

```sh
cmake/macos/build.sh
```

Dependencies are downloaded at pinned versions and built statically in
`build-macos-deps/stage`. Bison 3.8.2 is built locally because the version bundled
with macOS is too old. Output: `build-macos/AliceHub.app`.
The bundle is ad-hoc signed, not Developer ID signed or notarized.

## Use

Open AliceHub.app. Press Y or Tab for Settings, use arrows and Return to select,
Escape to go back, Q/E to change pages. A mouse also works. Language can be selected
in Settings (the current Chinese translation is Simplified Chinese). On macOS,
Follow system reads the native preferred-language list, including both Simplified
and Traditional Chinese locales; both currently use the Simplified translation.
The existing UI uses gamepad button labels even with a keyboard.

The default data directory is `~/Library/Application Support/AliceHub`.
Games go into `<data>/<engine>/games/<game name>/`, where engine is `system3`,
`xsystem35`, or `xsystem4`. Use the local import UI or place your own game folder
there, then Settings > Rescan game folders. Saves stay outside the application.
Set `ALICEHUB_DATA_DIR` to isolate test data or use another data directory.
The bundle contains no commercial games. Online content was not tested.

## Validation

```sh
cmake --build build-macos --target alicehub_gl_smoke
python3 cmake/macos/tests/run_checks.py build-macos
```

Checks exercise a real macOS OpenGL core context, compile all 54 shipped shader
files, verify framebuffer readback, and run xsystem35's bundled scenario suite
with dummy video/audio drivers (261 tests passed, 0 failed). They also check the
bundle signature, target architecture (`arm64` or `x86_64`), and absence of non-system dylib dependencies.
Manual UI checks covered startup, settings, library rescan, and launching the
bundled xsystem35 fixture from the Hub and returning to the launcher.

## Limits

- System 1–3 and System 4 compile, but full games, audio playback, saves, movies,
  controller support and archive imports need game-based validation.
- The shader check verifies compilation and pixel readback, not every game's
  rendering or linked shader-program behavior.
- Both `arm64` and `x86_64` are supported via `ALICEHUB_MAC_ARCH` (defaulting to host arch); macOS 13 is the minimum deployment target.
- System 4 uses Apple's desktop OpenGL core profile (GLSL 150); this is not a
  rewritten Metal renderer. SDL's launcher rendering remains platform-selected.
- Steam Deck AppImage update checks and their menu entry are disabled for this build.
- libarchive uses zlib and LZMA; optional BZip2/Zstd codecs are not built here.
- `ALICEHUB_LINUX` currently selects shared POSIX code. A future upstream cleanup
  should rename this shared desktop abstraction rather than duplicate it.
