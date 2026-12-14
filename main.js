const fs = require('fs');
const os = require('os');
const path = require('path');
const http = require('http');
const { URL } = require('url');
const { spawn } = require('child_process');
const express = require('express');
const { WebSocketServer, WebSocket } = require('ws');
const { app, BrowserWindow, ipcMain, clipboard, dialog } = require('electron');
const ffmpegStaticPath = require('ffmpeg-static');
const { connectAuto, updateLiveShellConfig } = require('./ps5-ftp');

// Resolve unpacked ffmpeg binary when running inside packaged ASAR archive
const FFMPEG_BIN = ffmpegStaticPath
  ? ffmpegStaticPath.replace('app.asar', 'app.asar.unpacked')
  : null;

const PORT = 3737;
const HOST = '127.0.0.1';

let mainWindow = null;
let httpServer = null;
let wss = null;

// Active streaming video export session
let activeExportSession = null; // { tempWebmPath, writeStream }

// Authoritative server-side state so late-joining OBS overlays sync immediately
const latestState = {
  config: null,
  camera: null,
  customFont: null // { name: string, base64: string } | null
};

// Allow looping background music to start immediately in the Electron studio window
app.commandLine.appendSwitch('autoplay-policy', 'no-user-gesture-required');

// Prevent duplicate instances from fighting over port 3737
const gotSingleInstanceLock = app.requestSingleInstanceLock();
if (!gotSingleInstanceLock) {
  app.quit();
} else {
  app.on('second-instance', () => {
    if (mainWindow) {
      if (mainWindow.isMinimized()) mainWindow.restore();
      mainWindow.focus();
    }
  });
}

function getOverlayCount() {
  if (!wss) return 0;
  let count = 0;
  wss.clients.forEach((client) => {
    if (client.readyState === WebSocket.OPEN && client.clientRole === 'overlay') {
      count++;
    }
  });
  return count;
}

function broadcastOverlayCount() {
  if (!wss) return;
  const payload = JSON.stringify({
    type: 'OVERLAY_COUNT',
    count: getOverlayCount()
  });
  wss.clients.forEach((client) => {
    if (client.readyState === WebSocket.OPEN && client.clientRole === 'controller') {
      client.send(payload);
    }
  });
}

function broadcastToOthers(sender, rawMessage) {
  if (!wss) return;
  wss.clients.forEach((client) => {
    if (client !== sender && client.readyState === WebSocket.OPEN) {
      client.send(rawMessage);
    }
  });
}

function startLocalServer() {
  return new Promise((resolve, reject) => {
    const expressApp = express();
    const publicDir = path.join(__dirname, 'public');

    expressApp.use('/vendor', express.static(path.join(publicDir, 'vendor'), { maxAge: '1d' }));
    expressApp.use('/assets', express.static(path.join(__dirname, 'assets'), { maxAge: '1d' }));
    expressApp.use(express.static(publicDir));

    expressApp.get('/', (_req, res) => {
      res.sendFile(path.join(publicDir, 'index.html'));
    });

    expressApp.get('/overlay', (_req, res) => {
      res.sendFile(path.join(publicDir, 'index.html'));
    });

    expressApp.get('/health', (_req, res) => {
      res.json({
        status: 'ok',
        port: PORT,
        overlaysConnected: getOverlayCount(),
        ffmpegAvailable: Boolean(FFMPEG_BIN && fs.existsSync(FFMPEG_BIN))
      });
    });

    httpServer = http.createServer(expressApp);

    // 50MB maxPayload allows large .ttf/.otf/.woff custom font syncs to OBS
    wss = new WebSocketServer({
      server: httpServer,
      path: '/ws',
      maxPayload: 50 * 1024 * 1024
    });

    wss.on('connection', (ws, req) => {
      let role = 'controller';
      try {
        const parsedUrl = new URL(req.url, `http://localhost:${PORT}`);
        if (parsedUrl.searchParams.get('role') === 'overlay') {
          role = 'overlay';
        }
      } catch (_e) {}

      ws.clientRole = role;

      if (latestState.config || latestState.customFont || latestState.camera) {
        ws.send(JSON.stringify({
          type: 'FULL_SYNC',
          state: latestState
        }));
      }

      if (role === 'overlay') {
        broadcastOverlayCount();
      } else {
        ws.send(JSON.stringify({
          type: 'OVERLAY_COUNT',
          count: getOverlayCount()
        }));
      }

      ws.on('message', (data) => {
        const raw = data.toString();
        let msg;
        try {
          msg = JSON.parse(raw);
        } catch (_e) {
          return;
        }

        if (msg.type === 'STATE_SYNC') {
          if (msg.config) {
            latestState.config = msg.config;
          }
          if (msg.camera) {
            latestState.camera = msg.camera;
          }
          if (msg.resetCamera) {
            latestState.camera = { rotX: 0.08, rotY: 0, distance: 7.2 };
          }
          broadcastToOthers(ws, raw);
        } else if (msg.type === 'CAMERA_SYNC') {
          if (msg.camera) {
            latestState.camera = msg.camera;
          }
          broadcastToOthers(ws, raw);
        } else if (msg.type === 'CUSTOM_FONT_UPLOAD') {
          latestState.customFont = {
            name: msg.name || 'Custom Font',
            base64: msg.base64
          };
          broadcastToOthers(ws, raw);
        } else if (msg.type === 'CUSTOM_FONT_CLEAR') {
          latestState.customFont = null;
          broadcastToOthers(ws, raw);
        } else if (msg.type === 'REQUEST_STATE') {
          ws.send(JSON.stringify({
            type: 'FULL_SYNC',
            state: latestState
          }));
        }
      });

      ws.on('close', () => {
        if (ws.clientRole === 'overlay') {
          broadcastOverlayCount();
        }
      });

      ws.on('error', () => {});
    });

    httpServer.on('error', (err) => {
      reject(err);
    });

    httpServer.listen(PORT, HOST, () => {
      resolve();
    });
  });
}

// ==========================================
// PS5 / VIDEO LOOP EXPORTER (FFMPEG TRANSCODING)
// ==========================================
function cleanupExportSession() {
  if (!activeExportSession) return;
  const { tempWebmPath, writeStream } = activeExportSession;
  activeExportSession = null;
  try {
    if (writeStream && !writeStream.closed) writeStream.end();
  } catch (_e) {}
  try {
    if (tempWebmPath && fs.existsSync(tempWebmPath)) fs.unlinkSync(tempWebmPath);
  } catch (_e) {}
}

function parseFfmpegTimeToSeconds(line) {
  const match = line.match(/time=(\d{2}):(\d{2}):(\d{2})\.(\d{2})/);
  if (!match) return null;
  return (
    parseInt(match[1], 10) * 3600 +
    parseInt(match[2], 10) * 60 +
    parseInt(match[3], 10) +
    parseInt(match[4], 10) / 100
  );
}

function transcodeWebmToPs5Mp4(inputWebm, outputMp4, durationSeconds, onProgress) {
  return new Promise((resolve, reject) => {
    if (!FFMPEG_BIN || !fs.existsSync(FFMPEG_BIN)) {
      return reject(new Error('Bundled FFmpeg binary not found.'));
    }

    const args = [
      '-y',
      '-i', inputWebm,
      '-c:v', 'libx264',
      '-pix_fmt', 'yuv420p',
      '-profile:v', 'high',
      '-preset', 'medium',
      '-crf', '18',
      '-r', '60',
      '-movflags', '+faststart',
      '-an',
      outputMp4
    ];

    const proc = spawn(FFMPEG_BIN, args, { windowsHide: true });
    let stderrTail = '';

    proc.stderr.on('data', (chunk) => {
      const text = chunk.toString();
      stderrTail = (stderrTail + text).slice(-2000);

      if (onProgress && durationSeconds > 0) {
        const secs = parseFfmpegTimeToSeconds(text);
        if (secs !== null) {
          const pct = Math.min(99, Math.max(0, Math.round((secs / durationSeconds) * 100)));
          onProgress(pct);
        }
      }
    });

    proc.on('error', (err) => {
      reject(err);
    });

    proc.on('close', (code) => {
      if (code === 0) {
        if (onProgress) onProgress(100);
        resolve();
      } else {
        reject(new Error(`FFmpeg exited with code ${code}: ${stderrTail.slice(-400)}`));
      }
    });
  });
}

ipcMain.handle('copy-to-clipboard', (_event, text) => {
  clipboard.writeText(String(text));
  return true;
});

ipcMain.handle('video-export-start', () => {
  cleanupExportSession();
  const tempWebmPath = path.join(os.tmpdir(), `y2k-chrome-loop-${Date.now()}.webm`);
  const writeStream = fs.createWriteStream(tempWebmPath);
  activeExportSession = { tempWebmPath, writeStream };
  return { ok: true };
});

ipcMain.handle('video-export-chunk', (_event, chunkData) => {
  if (!activeExportSession || !activeExportSession.writeStream) {
    return { ok: false, error: 'No active export session' };
  }
  const buf = Buffer.from(chunkData);
  return new Promise((resolve, reject) => {
    activeExportSession.writeStream.write(buf, (err) => {
      if (err) reject(err);
      else resolve({ ok: true });
    });
  });
});

ipcMain.handle('video-export-cancel', () => {
  cleanupExportSession();
  return { ok: true };
});

ipcMain.handle('video-export-finish', async (event, options = {}) => {
  if (!activeExportSession) {
    return { ok: false, error: 'No active export session' };
  }

  const { tempWebmPath, writeStream } = activeExportSession;
  activeExportSession = null;

  // Flush and close temp WebM file
  await new Promise((resolve, reject) => {
    writeStream.end(() => resolve());
    writeStream.on('error', reject);
  });

  const safeSlug = String(options.defaultName || 'graphix-loop')
    .replace(/[^a-zA-Z0-9_-]/g, '_')
    .slice(0, 48) || 'graphix-loop';
  const durationSeconds = Number(options.durationSeconds) || 6;

  try {
    const saveResult = await dialog.showSaveDialog(mainWindow, {
      title: 'Save graphix PS5 / Video Loop (.mp4)',
      defaultPath: path.join(app.getPath('videos'), `${safeSlug}.mp4`),
      filters: [
        { name: 'MP4 Video (PS5 / H.264)', extensions: ['mp4'] }
      ]
    });

    if (saveResult.canceled || !saveResult.filePath) {
      return { ok: true, canceled: true };
    }

    const outputMp4 = saveResult.filePath.toLowerCase().endsWith('.mp4')
      ? saveResult.filePath
      : `${saveResult.filePath}.mp4`;

    await transcodeWebmToPs5Mp4(tempWebmPath, outputMp4, durationSeconds, (pct) => {
      if (event.sender && !event.sender.isDestroyed()) {
        event.sender.send('video-export-transcode-progress', { percent: pct });
      }
    });

    const stats = fs.statSync(outputMp4);
    return {
      ok: true,
      canceled: false,
      filePath: outputMp4,
      sizeBytes: stats.size
    };
  } catch (err) {
    return {
      ok: false,
      error: err.message || 'Failed to transcode video'
    };
  } finally {
    try {
      if (fs.existsSync(tempWebmPath)) fs.unlinkSync(tempWebmPath);
    } catch (_e) {}
  }
});

// =========================================================================
// PS5 WIRELESS HELPER IPC (FTP 1337 / 2121 -> LiveShell, Preset, Font, BGM)
// =========================================================================
function transcodeAudioFile(inputPath, outputPath, extraArgs) {
  return new Promise((resolve, reject) => {
    if (!FFMPEG_BIN || !fs.existsSync(FFMPEG_BIN)) {
      return reject(new Error('Bundled FFmpeg binary not found'));
    }
    const args = ['-y', '-i', inputPath, ...extraArgs, outputPath];
    const proc = spawn(FFMPEG_BIN, args, { windowsHide: true });
    let errText = '';
    proc.stderr.on('data', (c) => { errText += c.toString(); });
    proc.on('error', reject);
    proc.on('close', (code) => {
      if (code === 0) resolve();
      else reject(new Error(`FFmpeg audio error (${code}): ${errText.slice(-300)}`));
    });
  });
}

ipcMain.handle('ps5-test', async (_event, opts = {}) => {
  const ip = String(opts.ip || '').trim();
  const port = opts.port ? Number(opts.port) : 0;
  if (!ip) return { ok: false, error: 'Enter your PS5 IP address first' };
  let conn = null;
  try {
    conn = await connectAuto(ip, port || null);
    return { ok: true, ip, port: conn.port, banner: conn.banner };
  } catch (err) {
    return { ok: false, error: err.message || 'Could not reach PS5 FTP (check etaHEN FTP on 1337 or ftpsrv on 2121)' };
  } finally {
    if (conn && conn.client) conn.client.close();
  }
});

ipcMain.handle('ps5-push-preset', async (_event, opts = {}) => {
  const ip = String(opts.ip || '').trim();
  const port = opts.port ? Number(opts.port) : 0;
  if (!ip) return { ok: false, error: 'Enter your PS5 IP address first' };
  let conn = null;
  try {
    conn = await connectAuto(ip, port || null);
    const presetBuf = Buffer.from(JSON.stringify(opts.preset || {}, null, 2), 'utf8');
    const uploaded = [];

    for (const dest of ['/data/homebrew/PPSA99420/web/preset.json', '/data/homebrew/GRFX00001/app0/preset.json']) {
      try {
        await conn.client.uploadBuffer(dest, presetBuf);
        uploaded.push(dest);
      } catch (_e) {}
    }

    if (opts.customFont && opts.customFont.base64) {
      const safeName = String(opts.customFont.name || 'custom_font.ttf').replace(/[^a-zA-Z0-9._-]/g, '_');
      const fontBuf = Buffer.from(opts.customFont.base64, 'base64');
      await conn.client.uploadBuffer(`/data/fonts/${safeName}`, fontBuf);
      uploaded.push(`/data/fonts/${safeName}`);
    }

    return { ok: true, port: conn.port, uploaded };
  } catch (err) {
    return { ok: false, error: err.message || 'Failed to push preset to PS5' };
  } finally {
    if (conn && conn.client) conn.client.close();
  }
});

ipcMain.handle('ps5-push-mp4-finish', async (event, opts = {}) => {
  if (!activeExportSession) {
    return { ok: false, error: 'No active video export session.' };
  }
  const ip = String(opts.ip || '').trim();
  const port = opts.port ? Number(opts.port) : 0;
  if (!ip) {
    cleanupExportSession();
    return { ok: false, error: 'Enter your PS5 IP address first' };
  }

  const { tempWebmPath, writeStream } = activeExportSession;
  activeExportSession = null;
  await new Promise((resolve) => writeStream.end(resolve));

  const safeSlug = String(opts.filename || 'graphix_wallpaper')
    .replace(/\.mp4$/i, '')
    .replace(/[^a-z0-9_-]+/gi, '_')
    .replace(/^_+|_+$/g, '')
    .slice(0, 48) || 'graphix_wallpaper';
  const durationSeconds = Number(opts.durationSeconds) || 6;
  const tempMp4Path = path.join(os.tmpdir(), `${safeSlug}-${Date.now()}.mp4`);
  const remoteMp4Path = `/data/LiveShell/video/${safeSlug}.mp4`;
  let conn = null;

  try {
    await transcodeWebmToPs5Mp4(tempWebmPath, tempMp4Path, durationSeconds, (pct) => {
      if (event.sender && !event.sender.isDestroyed()) {
        event.sender.send('video-export-transcode-progress', { percent: Math.min(85, Math.round(pct * 0.85)) });
      }
    });

    if (event.sender && !event.sender.isDestroyed()) {
      event.sender.send('video-export-transcode-progress', { percent: 90 });
    }

    const mp4Buf = fs.readFileSync(tempMp4Path);
    conn = await connectAuto(ip, port || null);
    await conn.client.uploadBuffer(remoteMp4Path, mp4Buf);

    let applied = false;
    if (opts.autoApplyLiveShell !== false) {
      await updateLiveShellConfig(conn.client, remoteMp4Path);
      applied = true;
    }

    if (event.sender && !event.sender.isDestroyed()) {
      event.sender.send('video-export-transcode-progress', { percent: 100 });
    }

    return {
      ok: true,
      port: conn.port,
      remotePath: remoteMp4Path,
      sizeBytes: mp4Buf.length,
      appliedLiveShell: applied
    };
  } catch (err) {
    return { ok: false, error: err.message || 'Failed to push MP4 to PS5' };
  } finally {
    if (conn && conn.client) conn.client.close();
    try { if (fs.existsSync(tempWebmPath)) fs.unlinkSync(tempWebmPath); } catch (_e) {}
    try { if (fs.existsSync(tempMp4Path)) fs.unlinkSync(tempMp4Path); } catch (_e) {}
  }
});

ipcMain.handle('ps5-push-bgm', async (_event, opts = {}) => {
  const ip = String(opts.ip || '').trim();
  const port = opts.port ? Number(opts.port) : 0;
  if (!ip) return { ok: false, error: 'Enter your PS5 IP address first' };

  const pick = await dialog.showOpenDialog(mainWindow, {
    title: 'Choose Custom BGM Track for PS5 graphix',
    properties: ['openFile'],
    filters: [{ name: 'Audio Files', extensions: ['mp3', 'wav', 'flac', 'm4a', 'ogg'] }]
  });
  if (pick.canceled || !pick.filePaths || !pick.filePaths[0]) {
    return { ok: true, canceled: true };
  }

  const srcAudio = pick.filePaths[0];
  const tmpWav = path.join(os.tmpdir(), `graphix-bgm-${Date.now()}.wav`);
  const tmpMp3 = path.join(os.tmpdir(), `graphix-bgm-${Date.now()}.mp3`);
  let conn = null;

  try {
    await transcodeAudioFile(srcAudio, tmpWav, ['-ar', '48000', '-ac', '2', '-c:a', 'pcm_s16le']);
    await transcodeAudioFile(srcAudio, tmpMp3, ['-ar', '48000', '-ac', '2', '-b:a', '192k']);

    conn = await connectAuto(ip, port || null);
    const wavBuf = fs.readFileSync(tmpWav);
    const mp3Buf = fs.readFileSync(tmpMp3);

    const targets = [];
    try { await conn.client.uploadBuffer('/data/homebrew/PPSA99420/bgm.wav', wavBuf); targets.push('/data/homebrew/PPSA99420/bgm.wav'); } catch (_e) {}
    try { await conn.client.uploadBuffer('/data/homebrew/GRFX00001/app0/libs/bgm.mp3', mp3Buf); targets.push('/data/homebrew/GRFX00001/app0/libs/bgm.mp3'); } catch (_e) {}

    return { ok: true, port: conn.port, fileName: path.basename(srcAudio), targets };
  } catch (err) {
    return { ok: false, error: err.message || 'Failed to push BGM to PS5' };
  } finally {
    if (conn && conn.client) conn.client.close();
    try { if (fs.existsSync(tmpWav)) fs.unlinkSync(tmpWav); } catch (_e) {}
    try { if (fs.existsSync(tmpMp3)) fs.unlinkSync(tmpMp3); } catch (_e) {}
  }
});

function createMainWindow() {
  const windowIcon = path.join(
    __dirname,
    'assets',
    process.platform === 'win32' ? 'icon.ico' : 'icon.png'
  );

  mainWindow = new BrowserWindow({
    width: 1360,
    height: 860,
    minWidth: 960,
    minHeight: 640,
    title: 'graphix',
    icon: windowIcon,
    backgroundColor: '#000000',
    autoHideMenuBar: true,
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false
    }
  });

  mainWindow.loadURL(`http://localhost:${PORT}/`);

  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

app.whenReady().then(async () => {
  try {
    await startLocalServer();
    createMainWindow();
  } catch (err) {
    dialog.showErrorBox(
      'OBS Overlay Server Error',
      `Could not start the local OBS overlay server on port ${PORT}.\n\nMake sure no other app is using port ${PORT}.\n\nDetails: ${err.message}`
    );
    app.quit();
  }

  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) {
      createMainWindow();
    }
  });
});

app.on('window-all-closed', () => {
  cleanupExportSession();
  if (wss) {
    try { wss.close(); } catch (_e) {}
  }
  if (httpServer) {
    try { httpServer.close(); } catch (_e) {}
  }
  if (process.platform !== 'darwin') {
    app.quit();
  }
});
