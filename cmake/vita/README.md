# AliceHub for PlayStation Vita

Native PlayStation Vita port of **AliceHub** (`ALHB00001`), bundling the full handheld Hub launcher plus all three AliceSoft engines (**System 1–3**, **System 3.5 / xsystem35**, and **System 4.x / xsystem4**) inside a single multi-SELF `.vpk`.

## Architecture

| Binary inside VPK | Role | Renderer |
| :--- | :--- | :--- |
| `eboot.bin` | AliceHub handheld Hub (library, online store, mods, saves, WebDAV, local ZIP/FDI/ISO import, controller remapper, settings) | Native SDL2 `VITA_GXM` (no `libshacccg` needed) |
| `xsystem4.self` | System 4.x engine (`xsystem4`, zero-libffi 32-bit static HLL dispatch, `vitaGL` GLSL ES 3.00 → 1.00 translator, constant-blend shader emulation) | `vitaGL` (requires `libshacccg.suprx`) |
| `xsystem35.self` | System 3.x engine (`xsystem35` with SDL2_mixer, WebP, TinySoundFont MIDI, runtime menu) | Native SDL2 `VITA_GXM` |
| `system3.self` | Early System 1–3 engine (`system3-sdl2` + `ymfm` FM synth, runtime menu) | Native SDL2 `VITA_GXM` |

`eboot.bin` chain-loads engine `.self` binaries via `sceAppMgrLoadExec()` and each engine returns seamlessly to `app0:/eboot.bin` on exit (triggering WebDAV exit-sync or displaying startup errors). `param.sfo` enables Vita extended memory mode (`ATTRIBUTE2=12`).

## Installation & Usage

1. Install `AliceHub-*-psvita.vpk` via **VitaShell** on a HENkaku / Enso PS Vita (or **Vita3K**).
2. **For System 4.x games**: install `ur0:data/libshacccg.suprx` using **ShaRKBR33D** (required by `vitaGL` runtime shader compilation; compiled `.gxp` shaders are cached under `ux0:data/AliceHub/shader_cache/`). System 1–3 and System 3.5 games plus the Hub UI work even without `libshacccg.suprx`.
3. Copy games to `ux0:data/AliceHub/<system3|xsystem35|xsystem4>/games/<GameName>/`, or place folders / `.zip` / `.fdi` / `.iso` archives anywhere on `ux0:` / `uma0:` / `imc0:` and import them inside AliceHub.
4. **Controls**:
   - Hub UI: D-Pad / Left Stick to navigate, system Enter button (○ or ✕) to confirm, front touchscreen tap supported, native PS Vita IME keyboard for text entry.
   - In-game: press **L + R** to open the runtime menu (10-slot quick saves, 4-bus independent audio mixer, screen upscaler, speed, font scale, clean screenshot, modifier, exit back to Hub).

> **RAM Note**: PS Vita has 512 MB total RAM (~330–400 MB usable with extended memory mode). System 1–3, System 3.5, and small/medium System 4 titles run smoothly; very large System 4 titles (e.g. Rance X) may exceed physical Vita memory.

## Building from Source

Using the official `vitasdk/vitasdk` Docker image:

```bash
docker run --rm -v "$PWD:/src" -w /src vitasdk/vitasdk bash -c \
  'apt-get update && apt-get install -y --no-install-recommends python3-pil flex bison && bash cmake/vita/build-vpk.sh'
```

Output: `AliceHub-<short-sha>-psvita.vpk`.
