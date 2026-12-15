# AGENTS.md

Guidance for coding agents working in **AliceHub** (`TomorrowX6/AliceHub`), a multi-platform native launcher and engine suite for AliceSoft System 1–4 games across **Android, iOS/iPadOS, macOS (Apple Silicon), Nintendo Switch, Linux (KDE desktop client) and Steam Deck**.

## Repository Layout

- `xsystem4/` — System 4.x engine (C, SDL2 + OpenGL ES / OpenGL); `xsystem4/subprojects/libsys4/` holds format parsers (`.ain`, `.afa`, `.ex`, `.acx`, `.flat`, savefiles).
- `xsystem4/test/native/` — Host Python/C native regression test suite (`unittest` scripts that compile targeted C harnesses directly against engine and hub sources).
- `xsystem35/` — System 3.5–3.9 engine (`xsystem35-sdl2`, C + SDL2).
- `cmake/system3/` — System 1–3 (`system3-sdl2`) build integration.
- `project/` — Android app (`arm64-v8a`, Kotlin/Java, Gradle); `archive_jni/` is the native libarchive JNI bridge; `build-shared-libs.sh` builds Android `.so` libraries via NDK + CMake.
- `ios/` — iOS/iPadOS SwiftUI app, XcodeGen spec (`ios/project.yml`), native cross-build (`ios/CMakeLists.txt`, `ios/build-app.sh`), and tests (`ios/Tests/`).
- `macos/` & `cmake/macos/` — macOS Apple Silicon (`arm64`, macOS 13+) native SwiftUI/AppKit launcher, generated shared SwiftUI views (`macos/Shared/`, synced from `ios/App/` via `macos/Scripts/port-pages.py`), engine build (`cmake/macos/build.sh`), and tests (`macos/Tests/`).
- `cmake/switch/` — Nintendo Switch homebrew build and shared C Hub UI (`cmake/switch/hub/`), also shared by the Steam Deck Hub (`cmake/linux/`).
- `cmake/linux/` — **Steam Deck** `x86_64` AppImage build (SDL / gamepad hub, formerly called "Linux"; `CMakeLists.txt`, `build-appimage.sh`). Release asset `AliceHub-<sha>-steamdeck-x86_64.AppImage`; the hub updater still accepts legacy `*.AppImage` assets and the store keeps `linux/latest.json` as an alias of `steamdeck/latest.json`.
- `linux-desktop/` — **Linux** KDE / Kirigami desktop client (Qt 6), shipped as `AliceHub-<sha>-linux-x86_64.flatpak`; see `linux-desktop/DESIGN.md`.
- `docs/` — Project website (`alice.000.moe`) and design notes; `scripts/` — self-hosted store builders.

## Build & Test Commands

### Fast Native Tests (Linux host, preferred for engine & hub changes)
```bash
# Run targeted native tests (compiles small C harnesses with gcc/cc):
PYTHONPATH=xsystem4/test/native python3 -m unittest -v test_switch_hub
PYTHONPATH=xsystem4/test/native python3 -m unittest -v test_rance03_pc_save_regressions
PYTHONPATH=xsystem4/test/native python3 -m unittest -v test_perf_runtime_gpu_regressions

# Syntax-check modified xsystem4 C files with warnings enabled:
gcc -std=gnu11 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -DUSE_GLES -D_DEFAULT_SOURCE \
  -Ixsystem4/include -Ixsystem4/src -Ixsystem4/src/hll -Ixsystem4/src/parts \
  -Ixsystem4/subprojects/libsys4/include $(pkg-config --cflags sdl2 cglm freetype2 zlib) <file.c>
```

### Platform Builds (matches `.github/workflows/build.yml`)
- **Android**: `./build-shared-libs.sh && (cd project && ./gradlew assembleRelease)` (unit tests: `(cd project && ./gradlew testDebugUnitTest)`).
- **iOS**: `ios/build-app.sh ipa` or `ios/build-app.sh sim` (requires macOS + Xcode + `xcodegen`); static/Python checks live in `ios/Tests/test_*.py`.
- **macOS (Apple Silicon)**: `bash cmake/macos/build.sh && xcodebuild -project macos/AliceHub.xcodeproj -scheme AliceHub -configuration Release build` (requires macOS + Xcode); whenever modifying `ios/App/*.swift` files mirrored into `macos/Shared/`, re-run `python3 macos/Scripts/port-pages.py` so `macos/Tests/test_adapters.py` stays reproducible.
- **Nintendo Switch**:
  ```bash
  aarch64-none-elf-cmake -G Ninja -S cmake/switch -B build-switch -DCMAKE_BUILD_TYPE=Release
  cmake --build build-switch --parallel 2
  ```
- **Steam Deck AppImage**:
  ```bash
  cmake -G Ninja -S cmake/linux -B build-linux -DCMAKE_BUILD_TYPE=Release
  cmake --build build-linux --parallel
  ./cmake/linux/build-appimage.sh build-linux AliceHub-steamdeck-x86_64.AppImage
  ```

## Releasing

- One command: `gh workflow run build.yml --ref main -f release=true` (details, secrets and the job structure: `RELEASING.md`). The `release` job in `.github/workflows/build.yml` renames every platform artifact to the existing asset names (`AliceHub-<sha>-…`), writes `SHA256SUMS.txt`, publishes the GitHub Release, then `stores` calls `update-stores.yml` (self-hosted store, incl. the `linux/latest.json` alias) and `site` redeploys the website via `pages.yml`. Pull requests skip all three jobs.
- Release tags are the 7-character commit SHA (e.g. `5690699`), never `v*`: every updater requires a hex SHA tag and compares it with its own commit. Versions are the plain short SHA (no `main-` prefix); old `main-<sha>` and new `<sha>` versionNames are equivalent for the Android F-Droid matching (`UpdateCheck.kt`, `UpdateCheckTest`).
- Android `versionCode = 100 + GITHUB_RUN_NUMBER` of `build.yml`: keep the workflow file/name so it stays monotonic (`build_stores.py --live-fdroid-index` rejects a lower code).

## Cross-Platform & Engine Invariants

1. **CJK Encoding & PC Save Interop (`xsystem4/src/savedata.c`, `resume.c`, `hll/VSFile.c`, `hll/PassRegister.c`)**:
   - Games may run in Shift-JIS or GBK/CP936 (`sys4_text_is_gbk`), while PC/translated saves may contain UTF-8 strings.
   - Never treat arbitrary 2-byte valid UTF-8 sequences as UTF-8 CJK — common GBK characters (e.g., `漏` `C2 A9`) are valid 2-byte UTF-8 (`©`). Require high CJK/fullwidth codepoints (`>= 0x2000`) or whole-file UTF-8 evidence before transcoding.
   - Keep save formats backwards-compatible with existing Windows PC saves and older AliceHub XPE versions; bump `CURRENT_SAVE_VERSION` in `xsystem4/src/parts/save.c` cleanly when extending XPE state.
2. **Engine Memory & VM Safety**:
   - In `libsys4/src/ex.c`, always check `rows[row][col].type` before reading `.i` or `.s` in indexed or linear lookups.
   - In `libsys4/src/acx.c` and `xsystem35/src/s39ain.c`, validate header sizes, compressed/uncompressed bounds, and NUL termination before reading payloads, and always initialize `*error` when non-NULL.
   - In `xsystem4/src/vm_v12.c`, re-fetch live heap pages (`heap_get_page(slot)`) and lengths after any script callback (`predicate`, `compare`, etc.), because callbacks can resize or reallocate the array.
3. **OpenGL / SDL Renderer Lifecycle**:
   - Pre-initialize lazy textures before binding offscreen FBOs (`dungeon.c`), because lazy `sprite_get_texture()` can call `gfx_reset_framebuffer()`.
   - Check `SDL_GL_GetCurrentContext()` before calling GL delete APIs during shutdown (`movie_plmpeg.c`).
   - In `xsystem35`, never cache raw `gfx_texture` pointers across renderer resets (`effect.c`); invalidate `staging_texture` on view resize and render reset (`gfx_draw.c`, `gfx_video.c`).
4. **Native Harness & Mock-Header Constraints**:
   - Several tests in `xsystem4/test/native/` compile C units standalone with minimal mock headers:
     - Guard optional libarchive format macros (`ARCHIVE_FORMAT_ZIP`, `ARCHIVE_FORMAT_BASE_MASK`) with `#if defined(...)`.
     - `test_switch_hub.py` compiles `cmake/switch/hub/online_install.c` without `platform_linux.c` or `sha256.c`; use standard POSIX `clock_gettime(CLOCK_MONOTONIC, ...)` rather than `hub_monotonic_ns()`, and do not add `stall_detector` inside `online_fetch_verified_to`.

## Platform-Specific Rules

### Android (`project/`, `archive_jni/`)
- **Multi-process state**: Game activities run in `android:process=":game"`. Cross-process settings (`AppSettings`, themes, palettes, language, fonts, gamepad profiles) must validate file `lastModified` stamps or reload from disk instead of relying on process-local static caches alone.
- **Activity & dialog lifecycle**: Guard all post-IO UI updates and dialog `.show()` calls with `!isFinishing && !isDestroyed`, and dismiss dialogs when the host activity is destroyed.
- **Safe installs & MOD overlays**: Keep live `targetDir` mutation non-cancellable once started (check cancellation before mutating live files), disallow unsafe patch-only downgrades over newer installed patches in the same series, preserve `fd.sync()` for save carry-over durability, and keep SHA-256 verification off the UI thread.
- **Linked game keys**: Always compute per-installation keys via `GameFontSettings.gameKey(context, dir)` / `LinkedGameStorage.resolveSaveDirBaseName(...)` rather than raw `dir.name`.

### iOS (`ios/`)
- **SwiftUI bindings**: Never bind directly to array indices (`$array[index]`) for editable/deletable lists (`GamepadEditor.swift`); use stable ID lookups so deleting an element cannot trigger `Index out of range`.
- **UIKit presentation**: Defer chained `confirmationDialog` / `sheet` transitions to `DispatchQueue.main.async`, and check `presentedViewController == nil` before presenting modals over the engine controller.
- **Filesystem paths**: Use `URL.relativeFilePath(to:)` rather than slicing raw `.path` strings, because iOS resolves `/var` vs `/private/var` inconsistently across APIs.

### Nintendo Switch & Steam Deck Hub (`cmake/switch/`, `cmake/linux/`)
- **Switch `fsdev` rule**: Never unlink, rmdir, or rename entries while iterating an open `DIR *`. Always collect entry names first, call `closedir()`, and then mutate (`fs_util.c`, `instances.c`, `save_store.c`).
- **Resource & thread safety**: Always call `fclose()` even if `fflush()` fails (`update_screen.c`). Block game launches while background online workers are busy (`hub_online_worker_busy()`), and join background threads cleanly via `hub_lifecycle_register` / `hub_lifecycle_notify_exit()`.
- **Atomic staging & durability**: Stage downloads/saves outside live directories and publish atomically; on Linux use a single `syncfs()` barrier before committing online installs (`online_install.c`).
- **Case-insensitive asset lookups**: Game data (`Manual/index.html`, covers, save/resource files) may use mixed case on Windows; perform case-insensitive lookups on Linux as well as Switch.

## Git & Pull Request Guidelines

- Keep PRs focused by concern and branch off the latest `main` (or the target platform branch when working on a platform-specific branch).
- Add or update regression tests (especially in `xsystem4/test/native/`) for every non-trivial engine, save, archive, or hub fix, and verify modified C files compile cleanly before pushing.
- Never commit generated build directories (`build*`, `project/.gradle`, `ios/build`), `xsystem4/test/native/__pycache__/`, keystores, or secrets.
- Note that `.github/workflows/build.yml` sets `paths-ignore: ['**/*.md']`, so documentation-only PRs do not trigger full multi-platform builds.
