<div align="center">

<img src="./assets/icon.png" alt="GRAPHIX" width="128" />

# ✦ 𝑮𝑹𝑨𝑷𝑯𝑰𝑿 ✦

**3D Studio & OBS Overlay for PS5 & Desktop**

<p>
  <a href="https://github.com/br8nfroze/ps5-graphix/releases"><img src="https://img.shields.io/github/v/release/br8nfroze/ps5-graphix?style=for-the-badge&color=818cf8&labelColor=09090d&label=RELEASE" alt="Latest Release" /></a>
  <img src="https://img.shields.io/badge/PS5-HOMEBREW-e4e4e7?style=for-the-badge&logo=playstation5&logoColor=white&labelColor=09090d" alt="PS5 Homebrew" />
  <img src="https://img.shields.io/badge/OPENGL-4.6-d4d4d8?style=for-the-badge&labelColor=09090d" alt="OpenGL 4.6" />
  <img src="https://img.shields.io/badge/C%2B%2B20-NATIVE-a5b4fc?style=for-the-badge&labelColor=09090d" alt="C++20 Native" />
  <img src="https://img.shields.io/badge/OBS-OVERLAY-6366f1?style=for-the-badge&logo=obsstudio&logoColor=white&labelColor=09090d" alt="OBS Overlay" />
</p>

**[✦ Landing](https://br8nfroze.github.io/ps5-graphix/)** &nbsp;·&nbsp; **[✦ Latest Release](https://github.com/br8nfroze/ps5-graphix/releases/latest)** &nbsp;·&nbsp; **[✦ PS5 Docs](./ps5/README.md)** &nbsp;·&nbsp; **[✦ Issues](https://github.com/br8nfroze/ps5-graphix/issues)**

</div>

<p align="center">• ─── ✦ ─── •</p>

## ✦ Features

| Module | Details |
| :--- | :--- |
| **Native PS5 App (`PPSA99420`)** | Native C++20 / OpenGL 4.6 Core (GLSL 4.60) at 60 FPS — **no WebView**, frosted-glass DualSense UI, Zen Mode (`Touchpad`), haptics, DualSense light bar sync, and looping 48 kHz BGM. |
| **3D Subjects & Finishes** | `3D Text`, **`Cuban Chain`** (44 diamond-cut interlocking links, live custom-text medallion, `Chain Diamonds`: `Plain` / `Iced` / `Dancing`), animated **`Butterfly`**, **`Puffy Heart`**, and **`Ribbon Bow`**. 12 paint finishes, 12 color presets (including `Rose Gold`, `Baby Pink`, `Hot Pink`, `Lavender`) + custom RGB, orbital rings, and unlimited 4-point star sparkles. |
| **PS5 System & Custom Fonts** | Reads the console's own internal fonts at runtime (none bundled) alongside any `.ttf` / `.otf` dropped into `/data/GRAPHIX/fonts/` or `/mnt/usb0/GRAPHIX/fonts/`, plus 3 built-in styles (`Wide`, `Cybersigilism`, `Neo-Tribal`). |
| **Free Canvas Placement (`L3`)** | Press `L3` (or toggle **Unlock Position** in `STUDIO`) to glide the object anywhere on the X/Y canvas with the Left Stick while it spins in place. Press `R3` while unlocked to recenter; preserved in Clean View, Zen Mode, and exports. |
| **Native `EXPORT` Tab** | Save clean, HUD-free **PNG / JPG / BMP / TGA** stills (up to 4K UHD, optional transparent alpha on PNG/TGA) and seamless `360°` **GIF** & **1080p H.264 MP4** loops to `/data/GRAPHIX/exports`, `/data/LiveShell/video`, USB, or sandbox fallback. |
| **Desktop & OBS Companion** | Portable Windows `.exe` and macOS `.dmg` (Electron + Three.js) with an offline transparent OBS Browser Source (`localhost:3737/overlay`) and wireless PS5 LiveShell FTP helper. |

<p align="center">• ─── ✦ ─── •</p>

## ✦ Quick Start

### 1. PS5 (`PPSA99420`)

1. Download **`PPSA99420.zip`** from **[Latest Release](https://github.com/br8nfroze/ps5-graphix/releases/latest)** (every entry is stored as mode `0777`).
2. Extract and copy the `PPSA99420/` folder to `/data/homebrew/PPSA99420/` on your PS5 (or install the zip via your homebrew installer). `lapy.elf` is launched automatically by `eboot.bin` when needed — do not add it to an autoloader.
3. Optional: drop extra `.ttf` / `.otf` fonts into `/data/GRAPHIX/fonts/` and select **Import .TTF / .OTF** to rescan.
4. *(Capture cards)* Disable **Enable HDCP** (`Settings → System → HDMI`) after launching your jailbreak.
   - **DualSense:** `D-Pad` Navigate · `L1/R1` Tab (or Finish in Clean View) · `L-Stick` Orbit (or Move X/Y when unlocked) · `L3` Unlock Position · `R3` Recenter (unlocked) · `R-Stick` Aim Star · `L2/R2` Zoom · `✕` Select / Place Star · `△` Toggle Panel · `Touchpad` Zen Mode.
   - Full build & control docs: [ps5/README.md](./ps5/README.md).

---

### 2. OBS Studio

1. Open **GRAPHIX** (starts `http://localhost:3737`).
2. Add a **Browser Source** in OBS:
   - **URL:** `http://localhost:3737/overlay`
   - **Size:** `1920 × 1080`
   - **Custom CSS:**
     ```css
     body { background-color: rgba(0, 0, 0, 0) !important; margin: 0 auto; overflow: hidden; }
     ```

---

### 3. Desktop

- **Prebuilt:** Download from **[Releases](https://github.com/br8nfroze/ps5-graphix/releases)**.
- **From Source:**
  ```bash
  git clone https://github.com/br8nfroze/ps5-graphix.git
  cd ps5-graphix
  npm install
  npm start
  ```
- **Build Portable `.exe`:**
  ```bash
  npm run build
  ```

<p align="center">• ─── ✦ ─── •</p>

<div align="center">
  <sub>✦ <a href="https://github.com/br8nfroze">br8nfroze</a> · <a href="https://br8nfroze.github.io/ps5-graphix/">br8nfroze.github.io/ps5-graphix</a> ✦</sub>
</div>
