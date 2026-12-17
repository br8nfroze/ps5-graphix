# GRAPHIX — Native PS5 App (`PPSA99420`)

Native C++20 / OpenGL 4.6 Core (GLSL 4.60) PlayStation 5 build of **GRAPHIX** — **no WebView**, **no helper `.elf` payloads**, and **one single `eboot.bin`**.

Built on the same open-source stack as [ProsperoStore](https://github.com/darkxex/ProsperoStore):
- `ps5-native-app-boilerplate` (C++20, `-fno-exceptions -fno-rtti`, `ps5-native-tool`, clean-room `libc.prx`)
- `darkxex/ps5-opengl` v1.0.2 (OpenGL 4.6 Core / GLSL 4.60 via EGL directly over AGC)
- `ps5-homebrew-ui` (frosted-glass 2D renderer, DualSense input & glyphs, native PS5 IME keyboard, 48 kHz audio mixer + MP3/OGG streaming)
- `cgltf` (MIT, zero-exception GLB loader)

## Build (WSL2 / Ubuntu / Linux)

```bash
cd ps5
make release-zip
```

> [!TIP]
> For fastest builds on Windows, copy or sync `ps5/` onto your WSL2 Linux filesystem before running `make release-zip`. The first run downloads the pinned `ps5-opengl` SDK and `ps5-payload-sdk` into `ps5/.deps/` (gitignored) and builds `runtime/libc.prx` automatically. `USE_CCACHE ?= 0` is already set in `GNUmakefile`.

Outputs:
- `dist/PPSA99420/` — ready-to-copy PS5 app folder (`eboot.bin`, `sce_sys/`, `sce_module/libc.prx`, `assets/`)
- `dist/PPSA99420.zip` — archive with every entry stored as mode `0777` (prevents `CE-107750-0`)

## Controls (DualSense)

| Input | Panel Open | Clean Studio View |
| --- | --- | --- |
| `D-Pad` | Navigate / adjust value | Left/Right: Color · Up: Subject · Down: Word |
| `L1` / `R1` | Switch tab (`STUDIO` / `PAINT` / `STARS` / `AUDIO`) | Cycle 12 paint finishes |
| `Left Stick` | Orbit camera | Orbit camera |
| `Right Stick` | Move 3D star cursor | Aim 3D star cursor |
| `L2` / `R2` | Zoom out / in | Zoom out / in |
| `Cross` | Select / open PS5 keyboard | Place 4-point star sparkle (unlimited) |
| `Square` | — | Undo last star |
| `Circle` | Hide panel | +5 random star burst |
| `Triangle` / `Options` | Toggle panel | Toggle panel |
| `Touchpad` | Zen Mode (hide all HUD) | Zen Mode (hide all HUD) |

## Install

Copy `PPSA99420/` to `/data/homebrew/PPSA99420/` on your PS5 (or install `PPSA99420.zip` via your homebrew installer). If you previously installed an older WebView build, delete any leftover `/data/homebrew/GRFX00001/` or old `PPSA99420` tile so only one `GRAPHIX` icon appears.

## License

Licensed under **GPL-3.0-or-later** — see [LICENSE](./LICENSE) and [THIRD_PARTY_NOTICES.md](./THIRD_PARTY_NOTICES.md).
