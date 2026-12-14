# graphix — Standalone Offline PS5 Console App (`GRFX00001`)

A 100% offline 3D Liquid Chrome & Cybersigilism Logo Studio built to run natively on a jailbroken PS5 Home Screen with full **DualSense Controller** navigation.

---

## Folder Structure

```text
ps5-app/
├── eboot.bin                             # Compiled PS5 WebView + offline HTTP server ELF (ps5-payload-sdk v0.50)
├── app0/
│   ├── index.html                        # Standalone offline app + DualSense Gamepad API
│   └── libs/
│       ├── three.min.js                  # Three.js r128
│       ├── FontLoader.js                 # Local Three.js FontLoader module
│       ├── TextGeometry.js               # Local Three.js TextGeometry module
│       ├── opentype.min.js               # OpenType.js 1.3.4 (.ttf/.otf/.woff extrusion)
│       ├── lucide.min.js                 # Offline Lucide icons
│       ├── helvetiker_bold.typeface.json # Built-in 3D typeface
│       ├── helvetiker_bold.typeface.js   # file:// CORS-safe in-memory typeface wrapper
│       ├── tailwind.css                  # Pre-compiled offline Tailwind CSS
│       ├── fonts.css + fonts/*.woff2     # Bundled Inter & Orbitron UI fonts
│       └── icon.png                      # graphix chrome 'G' emblem
├── sce_sys/
│   ├── icon0.png                         # 512×512 PS5 Home Screen icon
│   ├── pic0.png                          # 1920×1080 dark chrome splash screen
│   └── param.json                        # titleId: "GRFX00001", title: "graphix"
├── src/
│   ├── main.c                            # C source for eboot.bin (loopback HTTP server + PS5 WebView)
│   ├── Makefile                          # ps5-payload-sdk Makefile
│   └── build_eboot.sh                    # Reproducible WSL build script
└── README_PS5.md
```

---

## DualSense Controller Map

| Button / Stick | Action |
| :--- | :--- |
| **Left Stick** | Rotate / orbit the 3D chrome logo |
| **Right Stick** | Move the logo's screen position (X / Y) |
| **L2 / R2** | Zoom out / Zoom in |
| **L1 / R1** | Cycle Liquid Chrome finishes (Liquid Silver, Obsidian Chrome, Blood Mercury, Holo Prism, Cyber Amber, Acid Green, Ice Blue, 24K Gold) |
| **D-Pad Left / Right** | Switch typography styles (Y2K Wide, Cybersigilism, Neo-Tribal) — or browse presets when Quick Word Bar is open |
| **Triangle (△)** | Toggle Clean View (hide/show all HUD & overlays) |
| **Square (□)** | Open/close the on-screen PS5 Virtual Word Preset / Quick-Edit Bar |
| **Cross (✕)** | Confirm highlighted preset in the Quick Word Bar |
| **Circle (○)** | Close Quick Word Bar / exit Clean View |
| **Options (≡)** | Toggle the Control Panel |
| **R3 (Right Stick Click)** | Reset camera angle & center logo position |

---

## Method 1: Install via PS5 Payload SDK WebView Wrapper / ShadowMountPlus (`/data/homebrew/`)

This is the fastest way to launch `graphix` directly from your PS5 Home Screen using a PS5 WebView homebrew launcher (such as **ShadowMountPlus**, **Itemzflow**, or a PS5 Payload SDK WebView wrapper).

1. **Prepare the folder on USB or via FTP**:
   - Connect to your jailbroken PS5 (with **etaHEN** + FTP enabled) using FileZilla/WinSCP, **or** copy `ps5-app/` to an **exFAT** USB drive.
   - Create the target directory on your PS5 internal storage:
     ```text
     /data/homebrew/graphix/
     ```
2. **Copy the contents of `ps5-app/`** into `/data/homebrew/graphix/` so the layout on the PS5 is:
   ```text
   /data/homebrew/graphix/eboot.bin
   /data/homebrew/graphix/app0/index.html
   /data/homebrew/graphix/app0/libs/...
   /data/homebrew/graphix/sce_sys/icon0.png
   /data/homebrew/graphix/sce_sys/pic0.png
   /data/homebrew/graphix/sce_sys/param.json
   ```
3. **Set executable permission on `eboot.bin` (if using FTP)**:
   - Run `SITE CHMOD 755 /data/homebrew/graphix/eboot.bin` in FileZilla/WinSCP so the PS5 can execute it.
   - When launched, `eboot.bin` automatically starts an embedded 100% offline loopback HTTP server on `http://127.0.0.1:3738` serving `app0/` and opens it in the PS5's native WebKit WebView via `sceSystemServiceLaunchWebBrowser`.
4. **Mount onto the PS5 Home Screen with ShadowMountPlus**:
   - Launch **ShadowMountPlus** (or **Itemzflow** → *Add Homebrew App*) on your PS5.
   - Point it to `/data/homebrew/graphix/`.
   - It automatically reads `sce_sys/param.json` (`GRFX00001` / `graphix`), `sce_sys/icon0.png`, and `sce_sys/pic0.png`.
   - Return to the PS5 Home Screen and launch **graphix**!

---

## Method 2: Pack as a PS4 FPKG (`orbis-pub-cmd`) & Install on PS5 via USB

Because jailbroken PS5s (via etaHEN) natively install and run PS4 FPKGs with WebView wrappers, you can also pack `ps5-app/` into a single `.pkg` file.

### Prerequisites
- **orbis-pub-cmd** (Fake PKG Tools)
- A PS4 WebView launcher `eboot.bin` (configured to load `/app0/index.html`) placed inside `ps5-app/` alongside `app0/` and `sce_sys/`
- `sce_sys/param.sfo` generated from `param.json` (`TITLE_ID = GRFX00001`, `TITLE = graphix`, `CONTENT_ID = IV0000-GRFX00001_00-GRAPHIXSTUDIO001`, `CATEGORY = gd`)

### Step-by-Step Build Commands (Windows PowerShell / CMD)

1. **Create the `.gp4` project file** (using `gengp4_patch` or `orbis-pub-gen`):
   ```powershell
   # Generate graphix.gp4 pointing to your prepared ps5-app folder
   orbis-pub-cmd gp4_proj_create --volume_type pkg_ps4_app --content_id IV0000-GRFX00001_00-GRAPHIXSTUDIO001 --passcode 00000000000000000000000000000000 graphix.gp4
   ```
   Or open **orbis-pub-gen.exe** (GUI):
   - **File → New Project → Application Package**
   - Drag `eboot.bin`, `app0/`, and `sce_sys/` into **Image0**
   - Under **Command → Project Settings → Package**, set Content ID to `IV0000-GRFX00001_00-GRAPHIXSTUDIO001` and Passcode to 32 zeros (`00000000000000000000000000000000`)
   - Save as `graphix.gp4`.

2. **Build the `.pkg` with `orbis-pub-cmd`**:
   ```powershell
   orbis-pub-cmd img_create --oformat pkg graphix.gp4 graphix_GRFX00001.pkg
   ```

3. **Install onto your PS5 via USB**:
   - Format a USB drive as **exFAT** and copy `graphix_GRFX00001.pkg` to the root of the USB drive.
   - Plug the USB drive into your jailbroken PS5 (with **etaHEN** active).
   - Open **Settings → Debug Settings → Game → Package Installer** (or **Itemzflow → Install PKG**).
   - Select `graphix_GRFX00001.pkg` to install.
   - Launch **graphix** directly from your PS5 Home Screen!
