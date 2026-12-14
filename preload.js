const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('electronAPI', {
  isElectron: true,
  overlayUrl: 'http://localhost:3737/overlay',
  copyToClipboard: (text) => ipcRenderer.invoke('copy-to-clipboard', text),
  // PS5 / Video Loop Exporter IPC
  startVideoExport: () => ipcRenderer.invoke('video-export-start'),
  writeVideoChunk: (arrayBuffer) => ipcRenderer.invoke('video-export-chunk', arrayBuffer),
  finishVideoExport: (options) => ipcRenderer.invoke('video-export-finish', options),
  cancelVideoExport: () => ipcRenderer.invoke('video-export-cancel'),
  onTranscodeProgress: (callback) => {
    const handler = (_event, payload) => callback(payload);
    ipcRenderer.on('video-export-transcode-progress', handler);
    return () => ipcRenderer.removeListener('video-export-transcode-progress', handler);
  },
  // PS5 Wireless Helper IPC
  ps5TestConnection: (opts) => ipcRenderer.invoke('ps5-test', opts),
  ps5PushPreset: (opts) => ipcRenderer.invoke('ps5-push-preset', opts),
  ps5PushMp4Finish: (opts) => ipcRenderer.invoke('ps5-push-mp4-finish', opts),
  ps5PushBgm: (opts) => ipcRenderer.invoke('ps5-push-bgm', opts)
});
