using System;
using System.Text;
using SharpProspero.Storage;

namespace GraphixApp;

internal static class CrashLogger
{
    public const string LogDir = "/data/homebrew/PPSA99420/logs";
    private static readonly object Sync = new();

    public static void EnsureLogDir()
    {
        try
        {
            string[] parts = LogDir.Split('/', StringSplitOptions.RemoveEmptyEntries);
            string cur = "";
            foreach (string p in parts)
            {
                cur += "/" + p;
                if (!FileSystem.Exists(cur))
                {
                    try { FileSystem.CreateDirectory(cur); } catch { }
                }
            }
        }
        catch { }
    }

    public static void WriteLog(string filename, string content)
    {
        lock (Sync)
        {
            try
            {
                EnsureLogDir();
                string full = LogDir + "/" + filename;
                byte[] bytes = Encoding.UTF8.GetBytes(content);
                using var fs = DeviceFileStream.Create(full);
                fs.Write(bytes, 0, bytes.Length);
            }
            catch { }
        }
    }

    public static void AppendRuntime(string line)
    {
        lock (Sync)
        {
            try
            {
                EnsureLogDir();
                string full = LogDir + "/runtime.log";
                string entry = $"[{DateTime.UtcNow:HH:mm:ss}] {line}\n";
                byte[] bytes = Encoding.UTF8.GetBytes(entry);
                using var fs = DeviceFileStream.OpenAppend(full);
                fs.Write(bytes, 0, bytes.Length);
            }
            catch { }
        }
    }

    public static void LogCrash(string context, Exception ex)
    {
        string text =
            $"=== GRAPHIX CRASH REPORT ===\n" +
            $"Context: {context}\n" +
            $"Type:    {ex.GetType().FullName}\n" +
            $"Message: {ex.Message}\n" +
            $"Stack:\n{ex.StackTrace}\n";
        WriteLog("crash.log", text);
        AppendRuntime($"CRASH [{context}]: {ex.GetType().Name}: {ex.Message}");
    }
}
