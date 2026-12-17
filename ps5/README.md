# GRAPHIX — Native PS5 App (`PPSA99420`)

Native C++20 / OpenGL 4.6 Core (GLSL 4.60) PlayStation 5 build of **GRAPHIX** — **no WebView**, built on the same open-source stack as [ProsperoStore](https://github.com/darkxex/ProsperoStore):
- `ps5-native-app-boilerplate` (C++20, `-fno-exceptions -fno-rtti`, `ps5-native-tool`, clean-room `libc.prx`)
- `darkxex/ps5-opengl` v1.0.2 (OpenGL 4.6 Core / GLSL 4.60 via EGL directly over AGC)
- `ps5-homebrew-ui` (frosted-glass 2D renderer, DualSense input & glyphs, native PS5 IME keyboard, 48 kHz audio mixer + MP3/OGG streaming)
- `PS5-Lapy-JB-Daemon` (`lapy.elf`, exact-title one-shot helper locked to `PPSA99420`, auto-sent by `eboot.bin` to `elfldr` on `127.0.0.1:9021` to unlock `/data` and `/mnt/usb0`, with `etaHEN`/`OnionHEN` tried first and `/download0` fallback)
- `cgltf` (MIT, GLB loader), `stb_image_write` / `stb_truetype` (MIT / Public Domain), `gif-h` (Unlicense), `minih264` & `minimp4` (CC0-1.0)

## Features (v2.1)
- **Multi-format native `EXPORT` tab** (clean centered off-screen renders, zero HUD, live progress modal, cancel with `Circle`):
  - **Stills:** `PNG`, `JPG`, `BMP`, `TGA` (`1080p`, `1440p`, `4K UHD`, `1080×1080` square), with optional true **Transparent** alpha for `PNG` and `TGA`.
  - **Seamless `360°` Loops:** Animated `GIF` (`480p`, `720p`, `540×540`; `2/4/6s`; `15/24 fps`) and `H.264 MP4` (`720p`, `1080p`, `720×720`; `2/4/6s`; `24/30 fps`, `yuv420p`).
  - **Save locations:** `/data/GRAPHIX/exports`, `/data/LiveShell/video`, `/mnt/usb0/GRAPHIX` (when USB is attached), or `/download0/graphix/exports` fallback.
- **PS5 System & Custom 3D Fonts (`.ttf` & `.otf`):** Automatically scans the console's own internal system fonts at runtime (`/preinst/common/font`, `/system/common/font2` — none are bundled in the repo or release) alongside any custom `.ttf`/`.otf` fonts dropped into `/data/GRAPHIX/fonts/` or `/mnt/usb0/GRAPHIX/fonts/`. Reads real SFNT font names and extrudes outlines in 3D with hole cutouts (`A`, `B`, `O`, `R`, `8`, etc.) and crease-aware smooth side normals alongside the 3 built-in styles (`Wide`, `Cybersigilism`, `Neo-Tribal`).
- **3D Models & Finishes:** `3D Text`, procedural C++ **`Cuban Chain`** (44 diamond-cut interlocking links, live custom-text medallion, and `Chain Diamonds` toggle: `Plain` / `Iced` / `Dancing`), animated **`Butterfly`** (veined wings with VVS diamond trim), **`Puffy Heart`**, and **`Ribbon Bow`** (with diamond knot brooch). Includes 12 automotive/metallic paint finishes, 12 color presets (including `Rose Gold`, `Baby Pink`, `Hot Pink`, and `Lavender`) + custom RGB + DualSense light bar sync, unlimited 3D 4-point star sparkles, and looping MP3 BGM.

## Build (WSL2 / Ubuntu / Linux)

```bash
cd ps5
make release-zip
```

> [!TIP]
> For fastest builds on Windows, copy or sync `ps5/` onto your WSL2 Linux filesystem before running `make release-zip`. The first run downloads the pinned `ps5-opengl` SDK, `ps5-payload-sdk`, and Lapy helper inputs into `ps5/.deps/` (gitignored) and builds `runtime/libc.prx` and `lapy.elf` automatically. `USE_CCACHE ?= 0` is already set in `GNUmakefile`.

Outputs:
- `dist/PPSA99420/` — ready-to-copy PS5 app folder (`eboot.bin`, `lapy.elf`, `lapy-manifest.json`, `licenses/`, `sce_sys/`, `sce_module/libc.prx`, `assets/`)
- `dist/PPSA99420.zip` — archive with every entry stored as mode `0777` (prevents `CE-107750-0`)

## Controls (DualSense)

| Input | Panel Open | Clean Studio View |
| --- | --- | --- |
| `D-Pad` | Navigate / adjust value | Left/Right: Color · Up: Subject · Down: Word |
| `L1` / `R1` | Switch tab (`STUDIO` / `PAINT` / `STARS` / `EXPORT` / `AUDIO`) | Cycle 12 paint finishes |
| `Left Stick` | Orbit camera (or move X/Y when unlocked) | Orbit camera (or move X/Y when unlocked) |
| `L3` | Toggle **Unlock Position** (free X/Y placement) | Toggle **Unlock Position** (free X/Y placement) |
| `R3` | Recenter object (while unlocked) | Recenter object (while unlocked) |
| `Right Stick` | Move 3D star cursor | Aim 3D star cursor |
| `L2` / `R2` | Zoom out / in | Zoom out / in |
| `Cross` | Select / open PS5 keyboard / export | Place 4-point star sparkle (unlimited) |
| `Square` | — | Undo last star |
| `Circle` | Hide panel (or cancel active export) | +5 random star burst |
| `Triangle` / `Options` | Toggle panel | Toggle panel |
| `Touchpad` | Zen Mode (hide all HUD) | Zen Mode (hide all HUD) |

## Install

Copy `PPSA99420/` to `/data/homebrew/PPSA99420/` on your PS5 (or install `PPSA99420.zip` via your homebrew installer). You do **not** need to add `lapy.elf` to any autoloader—`eboot.bin` sends it automatically on launch when needed. When capturing over an HDMI capture card, disable **Enable HDCP** (`Settings → System → HDMI`) after launching your jailbreak.

## License

Licensed under **GPL-3.0-or-later** — see [LICENSE](./LICENSE) and [THIRD_PARTY_NOTICES.md](./THIRD_PARTY_NOTICES.md).
