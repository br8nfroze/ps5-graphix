<div align="center">

<img src="./assets/icon.png" alt="ps5-graphix chrome sigil" width="128" />

# ✦ 𝑷𝑺𝟓-𝑮𝑹𝑨𝑷𝑯𝑰𝑿 ✦

**3D Y2K Liquid-Chrome Logo Studio & OBS Overlay for PS5 & Desktop**

<p>
  <a href="https://github.com/br8nfroze/ps5-graphix/releases"><img src="https://img.shields.io/github/v/release/br8nfroze/ps5-graphix?style=for-the-badge&color=818cf8&labelColor=09090d&label=LATEST%20RELEASE" alt="Latest Release" /></a>
  <img src="https://img.shields.io/badge/PS5-HOMEBREW-e4e4e7?style=for-the-badge&logo=playstation5&logoColor=white&labelColor=09090d" alt="PS5 Homebrew" />
  <img src="https://img.shields.io/badge/THREE.JS-3D%20CHROME-a5b4fc?style=for-the-badge&logo=threedotjs&logoColor=white&labelColor=09090d" alt="Three.js" />
  <img src="https://img.shields.io/badge/OBS-TRANSPARENT%20OVERLAY-6366f1?style=for-the-badge&logo=obsstudio&logoColor=white&labelColor=09090d" alt="OBS Overlay" />
  <img src="https://img.shields.io/badge/AESTHETIC-Y2K%20%2F%20CYBERSIGILISM-d4d4d8?style=for-the-badge&labelColor=09090d" alt="Y2K / Cybersigilism" />
</p>

**[✦ Live Landing & Downloads (GitHub Pages)](https://br8nfroze.github.io/ps5-graphix/)** &nbsp;·&nbsp; **[✦ Releases](https://github.com/br8nfroze/ps5-graphix/releases)** &nbsp;·&nbsp; **[✦ Report Issue](https://github.com/br8nfroze/ps5-graphix/issues)**

</div>

<p align="center">• ─── ✦ ─── •</p>

## ✦ Core Features

| Module | Capabilities |
| :--- | :--- |
| **3D Y2K Liquid-Chrome Engine** | Real-time Three.js extruded & beveled 3D typography with studio softbox reflections, Cybersigilism / Y2K Wide / Neo-Tribal presets, orbital rings, and multiple liquid-metal finishes (`Liquid Silver`, `Obsidian Chrome`, `Blood Mercury`, `Holo Prism`, `Cyber Gold`). |
| **Custom Font Uploader** | Drop any local `.ttf`, `.otf`, or `.woff` font (or browse PS5 system fonts on console) to extrude custom 3D chrome wordmarks 100% offline. |
| **Popout Remote & Live X/Y Sync** | Real-time WebSocket control server (`localhost:3737`) syncing text, chrome finish, X/Y screen position, rotation, zoom, and custom fonts live without exposing any HUD. |
| **Transparent OBS Browser Source** | Dedicated Clean View (`/overlay`) with transparent background for seamless 1080p/4K stream overlays in OBS Studio. |
| **PS5 & Desktop Native Support** | Standalone Windows Electron portable `.exe` with **PS5 Wireless Helper** (1-click 1080p/4K H.264 `.mp4` LiveShell wallpaper push via FTP), plus native PS5 homebrew bundle (`PPSA99420`) with DualSense controls, wallpaper upscaler, and looping BGM. |

<p align="center">• ─── ✦ ─── •</p>

## ✦ Quick Start

### 1. PS5 Homebrew / Web Host Usage

1. Ensure your jailbroken PS5 is running FTP (`etaHEN` on port `1337` or `ftpsrv` on port `2121`) and `LiveShell` (for animated Home Screen wallpapers).
2. **Fastest workflow (via Desktop Helper):**
   - Launch **ps5-graphix** on Windows, enter your PS5 LAN IP in the **PS5 Wireless Helper** panel, and click **Test**.
   - Design your 3D chrome logo and click **Render & Push LiveShell MP4 to PS5** — it encodes a PS5-ready 1080p/4K H.264 `.mp4`, uploads to `/data/LiveShell/video/`, and sets it active in `/data/LiveShell/config.txt`.
3. **On-Console App (`ps5-native/` & `ps5-app/`):**
   - Deploy the built `PPSA99420` folder to `/data/homebrew/PPSA99420/` and register via your homebrew manager, or host `ps5-app/app0/` locally and open via the PS5 browser.
   - **DualSense Controls:** `L-Stick` Orbit · `R-Stick` Move X/Y · `L2/R2` Zoom · `L1/R1` Chrome Finish · `D-Pad L/R` Type Style · `△` Clean View · `□` Word Bar · `Options` Control Panel.

---

### 2. OBS Studio Browser Source

1. Launch the **ps5-graphix** desktop app (starts the offline overlay server at `http://localhost:3737`).
2. In **OBS Studio**, add a new **Browser Source**:
   - **URL:** `http://localhost:3737/overlay`
   - **Width:** `1920` · **Height:** `1080`
   - **Custom CSS:**
     ```css
     body { background-color: rgba(0, 0, 0, 0) !important; margin: 0 auto; overflow: hidden; }
     ```
3. Every change you make in the **ps5-graphix** control window (text, chrome finish, X/Y screen position, custom font, spin speed) syncs live to OBS in real time with zero UI visible on stream.

---

### 3. Desktop App (Windows / macOS)

- **Download Prebuilt Binary:** Grab the latest portable `.exe` / `.dmg` from **[GitHub Releases](https://github.com/br8nfroze/ps5-graphix/releases)**.
- **Run from Source:**
  ```bash
  git clone https://github.com/br8nfroze/ps5-graphix.git
  cd ps5-graphix
  npm install
  npm start
  ```
- **Build Portable Windows `.exe`:**
  ```bash
  npm run build
  ```

<p align="center">• ─── ✦ ─── •</p>

## ✦ Live Web & Showcase

- **Landing Page & Direct Release Downloads:** [https://br8nfroze.github.io/ps5-graphix/](https://br8nfroze.github.io/ps5-graphix/)
- **Configuration Template:** Copy [config.example.json](./config.example.json) or [.env.example](./.env.example) for local overrides.

<div align="center">
  <br />
  <sub>✦ crafted by <a href="https://github.com/br8nfroze">br8nfroze</a> · 100% offline-first · Y2K liquid-chrome studio ✦</sub>
</div>
