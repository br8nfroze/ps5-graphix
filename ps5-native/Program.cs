using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Threading;
using SharpProspero.Application;
using SharpProspero.Audio;
using SharpProspero.Graphics;
using SharpProspero.Interop.Audio;
using SharpProspero.Interop.Pad;
using SharpProspero.Platform;
using SharpProspero.Storage;

namespace GraphixApp;

internal sealed class WavBgmPlayer : IDisposable
{
    private const uint SampleRate = 48000;
    private const uint Grain = 1024;

    private readonly string[] _paths =
    [
        "/app0/bgm.wav",
        "/data/homebrew/PPSA99420/bgm.wav",
    ];

    private Thread? _thread;
    private volatile bool _stop;
    private volatile bool _muted;
    private volatile int _volumePct = 45;
    private volatile string _status = "INIT";

    public bool Muted => _muted;
    public int VolumePct => _volumePct;
    public string Status => _status;

    public void Start()
    {
        _stop = false;
        _thread = new Thread(AudioLoop) { IsBackground = true, Name = "GraphixBgm" };
        _thread.Start();
    }

    public void SetMuted(bool muted) => _muted = muted;
    public void ToggleMute() => _muted = !_muted;
    public void SetVolume(int pct) => _volumePct = Math.Clamp(pct, 0, 100);

    private static bool TryFindWavDataChunk(DeviceFileStream fs, out long dataOffset, out long dataLength)
    {
        dataOffset = 44;
        dataLength = Math.Max(0, fs.Length - 44);
        if (fs.Length < 44) return false;

        Span<byte> hdr = stackalloc byte[12];
        fs.Seek(0, SeekOrigin.Begin);
        if (fs.Read(hdr) < 12) return false;
        if (hdr[0] != (byte)'R' || hdr[1] != (byte)'I' || hdr[2] != (byte)'F' || hdr[3] != (byte)'F')
            return false;

        Span<byte> chunk = stackalloc byte[8];
        while (fs.Position + 8 <= fs.Length)
        {
            if (fs.Read(chunk) < 8) break;
            uint size = (uint)(chunk[4] | (chunk[5] << 8) | (chunk[6] << 16) | (chunk[7] << 24));
            if (chunk[0] == (byte)'d' && chunk[1] == (byte)'a' && chunk[2] == (byte)'t' && chunk[3] == (byte)'a')
            {
                dataOffset = fs.Position;
                dataLength = Math.Min((long)size, fs.Length - dataOffset);
                return dataLength > 0;
            }
            long skip = size + (size & 1u);
            if (fs.Position + skip > fs.Length) break;
            fs.Seek(skip, SeekOrigin.Current);
        }
        return false;
    }

    private void AudioLoop()
    {
        AudioOutDevice? device = null;
        DeviceFileStream? fs = null;
        try
        {
            device = AudioOutDevice.OpenStereo(grain: Grain, sampleRate: SampleRate);
            int lastAppliedVol = -1;

            string? foundPath = null;
            foreach (string p in _paths)
            {
                if (FileSystem.Exists(p)) { foundPath = p; break; }
            }

            int blockSamples = device.SamplesPerBlock;
            int blockBytes = blockSamples * 2;
            byte[] raw = new byte[blockBytes];
            short[] pcm = new short[blockSamples];

            if (foundPath is null)
            {
                _status = "NO_BGM";
                while (!_stop) device.Output(pcm);
                return;
            }

            fs = DeviceFileStream.OpenRead(foundPath);
            if (!TryFindWavDataChunk(fs, out long dataOffset, out long dataLength))
            {
                _status = "BAD_WAV";
                return;
            }

            long dataEnd = dataOffset + dataLength;
            fs.Seek(dataOffset, SeekOrigin.Begin);
            _status = "PLAYING";

            while (!_stop)
            {
                int targetVol = _muted ? 0 : (_volumePct * AudioOut.Volume0Db) / 100;
                if (targetVol != lastAppliedVol)
                {
                    device.SetVolume(targetVol);
                    lastAppliedVol = targetVol;
                }

                if (_muted || _volumePct == 0)
                {
                    Array.Clear(pcm, 0, pcm.Length);
                    device.Output(pcm);
                    continue;
                }

                int filled = 0;
                while (filled < blockBytes && !_stop)
                {
                    long remaining = dataEnd - fs.Position;
                    if (remaining <= 0) { fs.Seek(dataOffset, SeekOrigin.Begin); remaining = dataLength; }
                    int want = (int)Math.Min(blockBytes - filled, remaining);
                    int got = fs.Read(raw, filled, want);
                    if (got <= 0) { fs.Seek(dataOffset, SeekOrigin.Begin); break; }
                    filled += got;
                }

                if (filled < blockBytes) Array.Clear(raw, filled, blockBytes - filled);
                Buffer.BlockCopy(raw, 0, pcm, 0, blockBytes);
                device.Output(pcm);
            }
        }
        catch (Exception ex)
        {
            _status = "ERR:" + ex.GetType().Name;
            CrashLogger.LogCrash("WavBgmPlayer", ex);
        }
        finally
        {
            fs?.Dispose();
            device?.Dispose();
        }
    }

    public void Dispose()
    {
        _stop = true;
        try { _thread?.Join(400); } catch { }
    }
}

internal sealed class GraphixThreeHostApp : ProsperoApp
{
    private const int AudioApiPort = 3740;
    private const string StudioUrl = "http://127.0.0.1:3740/index.html";

    private static readonly string[] WebRoots =
    [
        "/app0/web",
        "/data/homebrew/PPSA99420/web",
    ];

    private static readonly (string Key, string Label, string Dir)[] FontSources =
    [
        ("sys",  "PS5 System", "/preinst/common/font"),
        ("app",  "App Fonts",  "/data/homebrew/PPSA99420/fonts"),
        ("data", "Data Fonts", "/data/fonts"),
        ("usb",  "USB Fonts",  "/mnt/usb0/fonts"),
    ];

    private readonly WavBgmPlayer _bgm = new();
    private HttpServer? _server;
    private WebBrowser? _browser;
    private bool _browserOpened;
    private string _status = "Launching graphix Three.js studio...";

    protected override void OnLoad()
    {
        _bgm.Start();
        try
        {
            _server = HttpServer.Start(AudioApiPort);
            _server.MaxBodyBytes = 32 * 1024 * 1024;
        }
        catch (Exception ex)
        {
            CrashLogger.LogCrash("HttpServer.Start", ex);
            _server = null;
        }
    }

    protected override void OnFrame(FrameContext context)
    {
        if (_server is not null)
        {
            for (int i = 0; i < 16 && _server.PollOnce(HandleRequest, timeoutMicroseconds: 0); i++) { }
        }

        Surface s = context.Surface;
        s.Clear(Color.FromRgb(0x04, 0x04, 0x07));
        s.DrawTextCentered("graphix", (s.Height / 2) - 48, 5, Color.White);
        s.DrawTextCentered(_status, (s.Height / 2) + 32, 2, Color.FromRgb(0x9C, 0xA3, 0xAF));

        if (!_browserOpened)
        {
            _browserOpened = true;
            try
            {
                _browser = WebBrowser.Open(StudioUrl);
                _status = "Three.js Studio active";
            }
            catch (Exception ex)
            {
                CrashLogger.LogCrash("WebBrowser.Open", ex);
                _status = "WebBrowser error: " + ex.Message + " (Press Options to exit)";
            }
        }
        else if (_browser is not null && _browser.Update() == WebBrowserState.Closed)
        {
            context.RequestExit();
            return;
        }

        if (context.Pressed(ScePadButton.Options))
            context.RequestExit();
    }

    private HttpServerResponse HandleRequest(HttpServerRequest req)
    {
        if (req.Method == "OPTIONS")
        {
            var pre = HttpServerResponse.Text("", status: 204, reason: "No Content");
            pre.Headers["Access-Control-Allow-Origin"] = "*";
            pre.Headers["Access-Control-Allow-Methods"] = "GET, POST, OPTIONS";
            return pre;
        }

        if (req.Path == "/api/bgm") return HandleBgm(req.Query ?? "");
        if (req.Path == "/api/liveshell/list") return HandleLiveShellList();
        if (req.Path == "/api/liveshell/apply") return HandleLiveShellApply(req.Query ?? "");
        if (req.Path == "/api/media/list") return HandleMediaList(req.Query ?? "");
        if (req.Path == "/api/media/file") return HandleMediaFile(req.Query ?? "");
        if (req.Path == "/api/media/save" && req.Method == "POST") return HandleMediaSave(req.Query ?? "", req.Body);
        if (req.Path == "/api/capabilities")
        {
            var caps = HttpServerResponse.Json("{\"version\":4,\"nativeHost\":true,\"fonts\":true,\"dirs\":true,\"media\":true,\"liveshell\":true}");
            caps.Headers["Access-Control-Allow-Origin"] = "*";
            return caps;
        }
        if (req.Path == "/api/fonts") return HandleFontsList();
        if (req.Path.StartsWith("/api/font/", StringComparison.Ordinal)) return HandleFontFile(req.Path[10..]);
        if (req.Path == "/api/dirs") return HandleDirsList(req.Query ?? "");
        if (req.Path == "/api/mkdir" && req.Method == "POST") return HandleMkdir(req.Query ?? "");

        return HandleStaticWebFile(req.Path);
    }

    private HttpServerResponse HandleBgm(string q)
    {
        foreach (string part in q.Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            int eq = part.IndexOf('=');
            if (eq <= 0) continue;
            string k = part[..eq], v = part[(eq + 1)..];
            if (k == "muted") _bgm.SetMuted(v == "1" || v.Equals("true", StringComparison.OrdinalIgnoreCase));
            else if (k == "toggle" && (v == "1" || v.Equals("true", StringComparison.OrdinalIgnoreCase))) _bgm.ToggleMute();
            else if (k == "vol" && int.TryParse(v, out int pct)) _bgm.SetVolume(pct);
        }
        var resp = HttpServerResponse.Json($"{{\"ok\":true,\"native\":true,\"muted\":{(_bgm.Muted ? "true" : "false")},\"vol\":{_bgm.VolumePct},\"status\":\"{_bgm.Status}\"}}");
        resp.Headers["Access-Control-Allow-Origin"] = "*";
        resp.Headers["Cache-Control"] = "no-cache";
        return resp;
    }

    private static string JsonEsc(string s) => s.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\n", "\\n").Replace("\r", "");

    private static string GetQueryParam(string query, string key)
    {
        foreach (string part in query.Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            int eq = part.IndexOf('=');
            if (eq > 0 && part[..eq] == key) return Uri.UnescapeDataString(part[(eq + 1)..]);
        }
        return "";
    }

    private static string ReadTextFile(string path)
    {
        if (!FileSystem.Exists(path)) return "";
        using var fs = DeviceFileStream.OpenRead(path);
        long len = fs.Length;
        if (len <= 0 || len > 256 * 1024) return "";
        byte[] buf = new byte[(int)len];
        int got = 0;
        while (got < buf.Length) { int r = fs.Read(buf, got, buf.Length - got); if (r <= 0) break; got += r; }
        return Encoding.UTF8.GetString(buf, 0, got);
    }

    private static void WriteTextFile(string path, string content)
    {
        byte[] bytes = Encoding.UTF8.GetBytes(content);
        using var fs = DeviceFileStream.Create(path);
        fs.Write(bytes, 0, bytes.Length);
    }

    private static void EnsureDir(string dir)
    {
        if (string.IsNullOrEmpty(dir) || FileSystem.Exists(dir)) return;
        string cur = "";
        foreach (string p in dir.Split('/', StringSplitOptions.RemoveEmptyEntries))
        {
            cur += "/" + p;
            if (!FileSystem.Exists(cur)) { try { FileSystem.CreateDirectory(cur); } catch { } }
        }
    }

    private static string GetStaticMime(string path)
    {
        if (path.EndsWith(".html", StringComparison.OrdinalIgnoreCase)) return "text/html; charset=utf-8";
        if (path.EndsWith(".js", StringComparison.OrdinalIgnoreCase)) return "application/javascript; charset=utf-8";
        if (path.EndsWith(".css", StringComparison.OrdinalIgnoreCase)) return "text/css; charset=utf-8";
        if (path.EndsWith(".json", StringComparison.OrdinalIgnoreCase)) return "application/json; charset=utf-8";
        if (path.EndsWith(".svg", StringComparison.OrdinalIgnoreCase)) return "image/svg+xml";
        if (path.EndsWith(".png", StringComparison.OrdinalIgnoreCase)) return "image/png";
        if (path.EndsWith(".jpg", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".jpeg", StringComparison.OrdinalIgnoreCase)) return "image/jpeg";
        if (path.EndsWith(".webp", StringComparison.OrdinalIgnoreCase)) return "image/webp";
        if (path.EndsWith(".gif", StringComparison.OrdinalIgnoreCase)) return "image/gif";
        if (path.EndsWith(".bmp", StringComparison.OrdinalIgnoreCase)) return "image/bmp";
        if (path.EndsWith(".ttf", StringComparison.OrdinalIgnoreCase)) return "font/ttf";
        if (path.EndsWith(".otf", StringComparison.OrdinalIgnoreCase)) return "font/otf";
        if (path.EndsWith(".woff", StringComparison.OrdinalIgnoreCase)) return "font/woff";
        if (path.EndsWith(".woff2", StringComparison.OrdinalIgnoreCase)) return "font/woff2";
        if (path.EndsWith(".mp3", StringComparison.OrdinalIgnoreCase)) return "audio/mpeg";
        return "application/octet-stream";
    }

    private static HttpServerResponse HandleStaticWebFile(string reqPath)
    {
        string rel = string.IsNullOrEmpty(reqPath) || reqPath == "/" ? "/index.html" : reqPath;
        if (rel.Contains("..")) return HttpServerResponse.NotFound("Invalid path");
        foreach (string root in WebRoots)
        {
            string full = root + rel;
            if (!FileSystem.Exists(full)) continue;
            try
            {
                using var fs = DeviceFileStream.OpenRead(full);
                long len = fs.Length;
                if (len < 0 || len > 32 * 1024 * 1024) continue;
                byte[] data = new byte[(int)len];
                int got = 0;
                while (got < data.Length) { int r = fs.Read(data, got, data.Length - got); if (r <= 0) break; got += r; }
                var resp = HttpServerResponse.Bytes(data, GetStaticMime(full));
                resp.Headers["Access-Control-Allow-Origin"] = "*";
                resp.Headers["Cache-Control"] = rel.StartsWith("/libs/", StringComparison.Ordinal) ? "max-age=3600" : "no-cache";
                return resp;
            }
            catch { }
        }
        var nf = HttpServerResponse.NotFound("Not Found");
        nf.Headers["Access-Control-Allow-Origin"] = "*";
        return nf;
    }

    private static HttpServerResponse HandleLiveShellList()
    {
        try
        {
            const string dir = "/data/LiveShell/video";
            string active = "";
            foreach (string line in ReadTextFile("/data/LiveShell/config.txt").Split('\n'))
            {
                string t = line.Trim();
                if (t.StartsWith("video=", StringComparison.OrdinalIgnoreCase)) active = t[6..].Trim();
            }
            var sb = new StringBuilder(1024);
            sb.Append("{\"ok\":true,\"active\":\"").Append(JsonEsc(active)).Append("\",\"files\":[");
            bool first = true;
            if (FileSystem.Exists(dir))
            {
                var entries = new List<DirectoryEntry>(FileSystem.EnumerateDirectory(dir));
                entries.Sort((a, b) => string.CompareOrdinal(a.Name, b.Name));
                foreach (DirectoryEntry e in entries)
                {
                    if (e.IsDirectory || !e.Name.EndsWith(".mp4", StringComparison.OrdinalIgnoreCase)) continue;
                    string full = dir + "/" + e.Name;
                    long sz = 0;
                    try { using var fs = DeviceFileStream.OpenRead(full); sz = fs.Length; } catch { }
                    if (!first) sb.Append(',');
                    first = false;
                    sb.Append("{\"name\":\"").Append(JsonEsc(e.Name)).Append("\",\"path\":\"").Append(JsonEsc(full)).Append("\",\"bytes\":").Append(sz).Append('}');
                }
            }
            sb.Append("]}");
            var resp = HttpServerResponse.Json(sb.ToString());
            resp.Headers["Access-Control-Allow-Origin"] = "*";
            return resp;
        }
        catch (Exception ex) { return HttpServerResponse.Json($"{{\"ok\":false,\"error\":\"{JsonEsc(ex.Message)}\"}}", 500); }
    }

    private static HttpServerResponse HandleLiveShellApply(string query)
    {
        try
        {
            string target = GetQueryParam(query, "path");
            if (string.IsNullOrWhiteSpace(target) || !target.StartsWith("/data/LiveShell/", StringComparison.Ordinal) || !FileSystem.Exists(target))
                return HttpServerResponse.Json("{\"ok\":false,\"error\":\"Invalid LiveShell MP4\"}", 400);

            const string cfgPath = "/data/LiveShell/config.txt";
            var outLines = new List<string>();
            bool sawVideo = false, sawEnabled = false;
            foreach (string raw in ReadTextFile(cfgPath).Split('\n'))
            {
                string line = raw.TrimEnd('\r');
                if (string.IsNullOrEmpty(line)) continue;
                if (line.StartsWith("video=", StringComparison.OrdinalIgnoreCase)) { outLines.Add("video=" + target); sawVideo = true; }
                else if (line.StartsWith("enabled=", StringComparison.OrdinalIgnoreCase)) { outLines.Add("enabled=1"); sawEnabled = true; }
                else outLines.Add(line);
            }
            if (!sawEnabled) outLines.Insert(0, "enabled=1");
            if (!sawVideo) outLines.Add("video=" + target);
            WriteTextFile(cfgPath, string.Join("\n", outLines) + "\n");
            var resp = HttpServerResponse.Json($"{{\"ok\":true,\"active\":\"{JsonEsc(target)}\"}}");
            resp.Headers["Access-Control-Allow-Origin"] = "*";
            return resp;
        }
        catch (Exception ex) { return HttpServerResponse.Json($"{{\"ok\":false,\"error\":\"{JsonEsc(ex.Message)}\"}}", 500); }
    }

    private static HttpServerResponse HandleMediaList(string query)
    {
        try
        {
            string customDir = GetQueryParam(query, "dir").Trim();
            string[] dirs = string.IsNullOrEmpty(customDir)
                ? ["/data/wallpapers", "/data/images", "/mnt/usb0", "/mnt/usb0/wallpapers", "/mnt/usb0/images", "/data/homebrew/PPSA99420/sce_sys"]
                : [customDir];
            var sb = new StringBuilder(2048);
            sb.Append("{\"ok\":true,\"files\":[");
            bool first = true;
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (string dir in dirs)
            {
                if (!FileSystem.Exists(dir)) continue;
                try
                {
                    var entries = new List<DirectoryEntry>(FileSystem.EnumerateDirectory(dir));
                    entries.Sort((a, b) => string.CompareOrdinal(a.Name, b.Name));
                    foreach (DirectoryEntry e in entries)
                    {
                        if (e.IsDirectory) continue;
                        string n = e.Name;
                        if (!n.EndsWith(".png", StringComparison.OrdinalIgnoreCase) && !n.EndsWith(".jpg", StringComparison.OrdinalIgnoreCase) &&
                            !n.EndsWith(".jpeg", StringComparison.OrdinalIgnoreCase) && !n.EndsWith(".webp", StringComparison.OrdinalIgnoreCase) &&
                            !n.EndsWith(".bmp", StringComparison.OrdinalIgnoreCase) && !n.EndsWith(".gif", StringComparison.OrdinalIgnoreCase)) continue;
                        string full = dir.TrimEnd('/') + "/" + n;
                        if (!seen.Add(full)) continue;
                        long sz = 0;
                        try { using var fs = DeviceFileStream.OpenRead(full); sz = fs.Length; } catch { }
                        if (!first) sb.Append(',');
                        first = false;
                        sb.Append("{\"name\":\"").Append(JsonEsc(n)).Append("\",\"path\":\"").Append(JsonEsc(full)).Append("\",\"bytes\":").Append(sz).Append('}');
                    }
                }
                catch { }
            }
            sb.Append("]}");
            var resp = HttpServerResponse.Json(sb.ToString());
            resp.Headers["Access-Control-Allow-Origin"] = "*";
            return resp;
        }
        catch (Exception ex) { return HttpServerResponse.Json($"{{\"ok\":false,\"error\":\"{JsonEsc(ex.Message)}\"}}", 500); }
    }

    private static HttpServerResponse HandleMediaFile(string query)
    {
        string path = GetQueryParam(query, "path");
        if (string.IsNullOrEmpty(path) || path.Contains("..") || !FileSystem.Exists(path))
            return HttpServerResponse.NotFound("Not found");
        using var fs = DeviceFileStream.OpenRead(path);
        long len = fs.Length;
        if (len <= 0 || len > 32 * 1024 * 1024) return HttpServerResponse.NotFound("Too large");
        byte[] data = new byte[(int)len];
        int got = 0;
        while (got < data.Length) { int r = fs.Read(data, got, data.Length - got); if (r <= 0) break; got += r; }
        var resp = HttpServerResponse.Bytes(data, GetStaticMime(path));
        resp.Headers["Access-Control-Allow-Origin"] = "*";
        return resp;
    }

    private static HttpServerResponse HandleMediaSave(string query, byte[] body)
    {
        string dir = GetQueryParam(query, "dir").Trim();
        string name = GetQueryParam(query, "name").Trim();
        if (string.IsNullOrEmpty(dir)) dir = "/data/wallpapers";
        if (string.IsNullOrEmpty(name) || name.Contains('/') || name.Contains("..") || body is null || body.Length == 0)
            return HttpServerResponse.Json("{\"ok\":false,\"error\":\"Invalid save\"}", 400);
        EnsureDir(dir);
        string full = dir.TrimEnd('/') + "/" + name;
        using (var fs = DeviceFileStream.Create(full)) fs.Write(body, 0, body.Length);
        var resp = HttpServerResponse.Json($"{{\"ok\":true,\"path\":\"{JsonEsc(full)}\",\"bytes\":{body.Length}}}");
        resp.Headers["Access-Control-Allow-Origin"] = "*";
        return resp;
    }

    private static HttpServerResponse HandleFontsList()
    {
        var sb = new StringBuilder(4096);
        sb.Append("{\"ok\":true,\"fonts\":[");
        bool first = true;
        foreach (var src in FontSources)
        {
            if (!FileSystem.Exists(src.Dir)) continue;
            try
            {
                var entries = new List<DirectoryEntry>(FileSystem.EnumerateDirectory(src.Dir));
                entries.Sort((a, b) => string.CompareOrdinal(a.Name, b.Name));
                foreach (DirectoryEntry e in entries)
                {
                    if (e.IsDirectory) continue;
                    if (!e.Name.EndsWith(".ttf", StringComparison.OrdinalIgnoreCase) && !e.Name.EndsWith(".otf", StringComparison.OrdinalIgnoreCase) && !e.Name.EndsWith(".woff", StringComparison.OrdinalIgnoreCase)) continue;
                    if (!first) sb.Append(',');
                    first = false;
                    sb.Append("{\"name\":\"").Append(JsonEsc(e.Name)).Append("\",\"source\":\"").Append(src.Key).Append("\",\"sourceLabel\":\"").Append(src.Label).Append("\",\"url\":\"/api/font/").Append(src.Key).Append('/').Append(Uri.EscapeDataString(e.Name)).Append("\"}");
                }
            }
            catch { }
        }
        sb.Append("]}");
        var resp = HttpServerResponse.Json(sb.ToString());
        resp.Headers["Access-Control-Allow-Origin"] = "*";
        return resp;
    }

    private static HttpServerResponse HandleFontFile(string tail)
    {
        int slash = tail.IndexOf('/');
        if (slash <= 0 || slash >= tail.Length - 1) return HttpServerResponse.NotFound("Invalid");
        string srcKey = tail[..slash], fileName = Uri.UnescapeDataString(tail[(slash + 1)..]);
        if (fileName.Contains("..") || fileName.Contains('/')) return HttpServerResponse.NotFound("Invalid");
        foreach (var src in FontSources)
        {
            if (!src.Key.Equals(srcKey, StringComparison.OrdinalIgnoreCase)) continue;
            string full = src.Dir + "/" + fileName;
            if (!FileSystem.Exists(full)) break;
            using var fs = DeviceFileStream.OpenRead(full);
            byte[] data = new byte[(int)fs.Length];
            int got = 0;
            while (got < data.Length) { int r = fs.Read(data, got, data.Length - got); if (r <= 0) break; got += r; }
            var resp = HttpServerResponse.Bytes(data, GetStaticMime(full));
            resp.Headers["Access-Control-Allow-Origin"] = "*";
            return resp;
        }
        return HttpServerResponse.NotFound("Not found");
    }

    private static HttpServerResponse HandleDirsList(string query)
    {
        string dir = GetQueryParam(query, "path").Trim();
        if (string.IsNullOrEmpty(dir) || dir.Contains("..")) dir = "/data";
        var sb = new StringBuilder(2048);
        sb.Append("{\"ok\":true,\"path\":\"").Append(JsonEsc(dir)).Append("\",\"dirs\":[");
        bool first = true;
        if (FileSystem.Exists(dir))
        {
            var entries = new List<DirectoryEntry>(FileSystem.EnumerateDirectory(dir));
            entries.Sort((a, b) => string.CompareOrdinal(a.Name, b.Name));
            foreach (DirectoryEntry e in entries)
            {
                if (!e.IsDirectory || e.Name == "." || e.Name == "..") continue;
                if (!first) sb.Append(',');
                first = false;
                sb.Append('"').Append(JsonEsc(e.Name)).Append('"');
            }
        }
        sb.Append("]}");
        var resp = HttpServerResponse.Json(sb.ToString());
        resp.Headers["Access-Control-Allow-Origin"] = "*";
        return resp;
    }

    private static HttpServerResponse HandleMkdir(string query)
    {
        string dir = GetQueryParam(query, "path").Trim();
        if (string.IsNullOrEmpty(dir) || !dir.StartsWith("/", StringComparison.Ordinal) || dir.Contains(".."))
            return HttpServerResponse.Json("{\"ok\":false}", 400);
        EnsureDir(dir);
        var resp = HttpServerResponse.Json($"{{\"ok\":true,\"path\":\"{JsonEsc(dir)}\"}}");
        resp.Headers["Access-Control-Allow-Origin"] = "*";
        return resp;
    }

    protected override void OnUnload()
    {
        _browser?.Dispose();
        _server?.Dispose();
        _bgm.Dispose();
    }
}

internal static class Program
{
    private static void Main()
    {
        try
        {
            using var app = new GraphixThreeHostApp();
            app.Run();
        }
        catch (Exception ex)
        {
            CrashLogger.LogCrash("Program.Main", ex);
        }
        ProcessExit.Exit();
    }
}
