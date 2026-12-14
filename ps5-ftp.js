'use strict';

const net = require('net');

/**
 * Lightweight zero-dependency PS5 FTP client (works with etaHEN FTP on 1337 & ftpsrv on 2121).
 */
class Ps5FtpClient {
  constructor(host, port = 1337, timeoutMs = 8000) {
    this.host = host;
    this.port = port;
    this.timeoutMs = timeoutMs;
    this.socket = null;
    this._buf = '';
    this._waiters = [];
  }

  connect() {
    return new Promise((resolve, reject) => {
      const sock = net.createConnection({ host: this.host, port: this.port });
      this.socket = sock;
      sock.setTimeout(this.timeoutMs);

      const onError = (err) => {
        sock.destroy();
        reject(err);
      };
      const onTimeout = () => {
        sock.destroy();
        reject(new Error(`Timeout connecting to ${this.host}:${this.port}`));
      };

      sock.once('error', onError);
      sock.once('timeout', onTimeout);

      sock.on('data', (chunk) => {
        this._buf += chunk.toString('utf8');
        this._drainResponses();
      });

      sock.once('connect', async () => {
        sock.removeListener('error', onError);
        sock.removeListener('timeout', onTimeout);
        try {
          const banner = await this._readResponse();
          await this.cmd('USER anonymous');
          try { await this.cmd('PASS graphix@ps5'); } catch (_e) {}
          await this.cmd('TYPE I');
          resolve(banner);
        } catch (err) {
          this.close();
          reject(err);
        }
      });
    });
  }

  _drainResponses() {
    while (this._waiters.length > 0) {
      const lines = this._buf.split(/\r?\n/);
      // Keep last incomplete line in buffer
      let consumed = 0;
      let matchedCode = 0;
      let matchedLines = [];
      let done = false;

      for (let i = 0; i < lines.length - 1; i++) {
        const line = lines[i];
        consumed += line.length + (this._buf.startsWith('\r\n', consumed + line.length) ? 2 : 1);
        matchedLines.push(line);
        const m = /^(\d{3})([ -])/.exec(line);
        if (m && m[2] === ' ') {
          matchedCode = parseInt(m[1], 10);
          done = true;
          break;
        }
      }

      if (!done) break;
      this._buf = this._buf.slice(consumed);
      const waiter = this._waiters.shift();
      waiter.resolve({ code: matchedCode, text: matchedLines.join('\n') });
    }
  }

  _readResponse() {
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        reject(new Error('FTP response timeout'));
      }, this.timeoutMs);
      this._waiters.push({
        resolve: (res) => {
          clearTimeout(timer);
          resolve(res);
        }
      });
      this._drainResponses();
    });
  }

  async cmd(command) {
    if (!this.socket || this.socket.destroyed) throw new Error('FTP not connected');
    this.socket.write(command + '\r\n');
    return this._readResponse();
  }

  async _openPasv() {
    const res = await this.cmd('PASV');
    if (res.code !== 227) throw new Error(`PASV failed: ${res.text}`);
    const m = /\((\d+),(\d+),(\d+),(\d+),(\d+),(\d+)\)/.exec(res.text);
    if (!m) throw new Error(`Bad PASV reply: ${res.text}`);
    const port = (parseInt(m[5], 10) << 8) + parseInt(m[6], 10);
    // Always connect back to the PS5 host IP (PS5 sometimes reports 0.0.0.0 in PASV)
    return new Promise((resolve, reject) => {
      const dataSock = net.createConnection({ host: this.host, port });
      dataSock.setTimeout(30000);
      dataSock.once('error', reject);
      dataSock.once('timeout', () => { dataSock.destroy(); reject(new Error('FTP data timeout')); });
      dataSock.once('connect', () => resolve(dataSock));
    });
  }

  async ensureDir(remoteDir) {
    const parts = remoteDir.split('/').filter(Boolean);
    let cur = '';
    for (const p of parts) {
      cur += '/' + p;
      try { await this.cmd(`MKD ${cur}`); } catch (_e) {}
    }
  }

  async uploadBuffer(remotePath, buffer) {
    const dir = remotePath.slice(0, remotePath.lastIndexOf('/'));
    if (dir) await this.ensureDir(dir);
    const dataSock = await this._openPasv();
    const storPromise = this.cmd(`STOR ${remotePath}`);
    const storResp = await storPromise;
    if (storResp.code !== 150 && storResp.code !== 125) {
      dataSock.destroy();
      throw new Error(`STOR ${remotePath} refused: ${storResp.text}`);
    }
    await new Promise((resolve, reject) => {
      dataSock.once('error', reject);
      dataSock.end(buffer, resolve);
    });
    const doneResp = await this._readResponse();
    if (doneResp.code !== 226 && doneResp.code !== 250) {
      throw new Error(`Transfer incomplete: ${doneResp.text}`);
    }
    return buffer.length;
  }

  async downloadBuffer(remotePath) {
    const dataSock = await this._openPasv();
    const chunks = [];
    dataSock.on('data', (c) => chunks.push(c));
    const endPromise = new Promise((resolve, reject) => {
      dataSock.once('end', resolve);
      dataSock.once('error', reject);
    });
    const retrResp = await this.cmd(`RETR ${remotePath}`);
    if (retrResp.code !== 150 && retrResp.code !== 125) {
      dataSock.destroy();
      return null;
    }
    await endPromise;
    await this._readResponse().catch(() => {});
    return Buffer.concat(chunks);
  }

  close() {
    if (this.socket && !this.socket.destroyed) {
      try { this.socket.write('QUIT\r\n'); } catch (_e) {}
      try { this.socket.destroy(); } catch (_e) {}
    }
    this.socket = null;
  }
}

async function connectAuto(host, preferredPort) {
  const ports = preferredPort
    ? [Number(preferredPort)]
    : [1337, 2121];
  let lastErr = null;
  for (const port of ports) {
    const client = new Ps5FtpClient(host, port, 6000);
    try {
      const banner = await client.connect();
      return { client, port, banner: banner.text };
    } catch (err) {
      lastErr = err;
    }
  }
  throw lastErr || new Error(`Could not connect to PS5 FTP on ${host} (tried ports ${ports.join(', ')})`);
}

async function updateLiveShellConfig(client, remoteMp4Path) {
  const cfgPath = '/data/LiveShell/config.txt';
  let text = '';
  try {
    const buf = await client.downloadBuffer(cfgPath);
    if (buf) text = buf.toString('utf8');
  } catch (_e) {}

  const outLines = [];
  let sawVideo = false;
  let sawEnabled = false;
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (!line) continue;
    if (/^video=/i.test(line)) {
      outLines.push(`video=${remoteMp4Path}`);
      sawVideo = true;
    } else if (/^enabled=/i.test(line)) {
      outLines.push('enabled=1');
      sawEnabled = true;
    } else {
      outLines.push(line);
    }
  }
  if (!sawEnabled) outLines.unshift('enabled=1');
  if (!sawVideo) outLines.push(`video=${remoteMp4Path}`);
  await client.uploadBuffer(cfgPath, Buffer.from(outLines.join('\n') + '\n', 'utf8'));
}

module.exports = {
  Ps5FtpClient,
  connectAuto,
  updateLiveShellConfig
};
