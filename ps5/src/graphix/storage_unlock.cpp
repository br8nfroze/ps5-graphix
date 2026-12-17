// GRAPHIX - PS5 sandbox filesystem unlock & app/storage path resolution.
// Adapted from ProsperoStore's unlock.cpp & app_folder.cpp (BlackBearReloaded).
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graphix/storage_unlock.hpp"

#include "platform/ps5/system.hpp"

#ifndef GRAPHIX_HOST_BUILD
#include "platform/ps5/ime_abi.hpp"
#include "../../examples/sandbox-elevation/elevation.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#endif

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>

namespace graphix::storage
{

bool ensure_dir_tree(const std::string &path) noexcept
{
    if (path.empty())
        return false;
    std::string cur;
    cur.reserve(path.size());
    std::size_t i = 0;
    if (path[0] == '/')
    {
        cur.push_back('/');
        i = 1;
    }
    const mode_t mode = (path.rfind("/data/", 0) == 0 || path == "/data") ? 0777 : 0755;
    while (i < path.size())
    {
        const std::size_t slash = path.find('/', i);
        const std::string part =
            (slash == std::string::npos) ? path.substr(i) : path.substr(i, slash - i);
        if (!part.empty())
        {
            if (cur.size() > 1 && cur.back() != '/')
                cur.push_back('/');
            cur += part;
            if (::mkdir(cur.c_str(), mode) != 0 && errno != EEXIST)
            {
                struct stat st{};
                if (::stat(cur.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
                    return false;
            }
        }
        if (slash == std::string::npos)
            break;
        i = slash + 1;
    }
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool usb_mounted() noexcept
{
#ifdef GRAPHIX_HOST_BUILD
    return false;
#else
    struct stat st{};
    if (::stat("/mnt/usb0", &st) != 0 || !S_ISDIR(st.st_mode))
        return false;
    // Distinguish an actual mounted USB drive from an empty stub directory or unreadable mount.
    return ::access("/mnt/usb0", R_OK | X_OK) == 0 && ::access("/mnt/usb0", W_OK) == 0;
#endif
}

#ifndef GRAPHIX_HOST_BUILD
namespace
{

constexpr char kMarkerPath[] = "/download0/graphix_unlock_attempt";
constexpr char kRouteDir[] = "/data/GRAPHIX/cache";
constexpr char kRoutePath[] = "/data/GRAPHIX/cache/unlock-route";
constexpr std::array<const char *, 2> kHenRequests = {
    "/download0/etahen_jailbreak",
    "/download0/onionhen_jailbreak",
};
constexpr useconds_t kPollUs = 16667;

enum class Route
{
    none,
    hen,
    lapy,
};

struct HijackerCommand
{
    int magic; // 0xDEADBEEF
    int cmd;   // 5: jailbreak
    int pid;
    int ret; // -1337 until answered
    char msg1[0x500];
    char msg2[0x500];
};

bool data_ready(pid_t pid) noexcept
{
    DIR *folder = ::opendir("/data");
    if (!folder)
        return false;
    (void)::closedir(folder);
    std::array<char, 80> path{};
    std::snprintf(path.data(), path.size(), "/data/.graphix_probe_%ld", static_cast<long>(pid));
    (void)::unlink(path.data());
    const int fd = ::open(path.data(), O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return false;
    constexpr std::array<char, 4> token{'G', 'R', 'X', '\n'};
    std::array<char, 4> actual{};
    const bool ok = ::write(fd, token.data(), token.size()) == static_cast<ssize_t>(token.size()) &&
                    ::lseek(fd, 0, SEEK_SET) == 0 &&
                    ::read(fd, actual.data(), actual.size()) == static_cast<ssize_t>(actual.size()) &&
                    actual == token;
    (void)::close(fd);
    (void)::unlink(path.data());
    return ok;
}

bool wait_for_data(pid_t pid, unsigned polls) noexcept
{
    for (unsigned p = 0; p < polls; ++p)
    {
        (void)::usleep(kPollUs);
        if (data_ready(pid))
            return true;
    }
    return false;
}

bool publish_pid(const char *path, pid_t pid) noexcept
{
    std::array<char, 80> staged{};
    std::array<char, 32> body{};
    std::snprintf(staged.data(), staged.size(), "%s.tmp", path);
    const int len =
        std::snprintf(body.data(), body.size(), "{\"PID\":%ld}\n", static_cast<long>(pid));
    (void)::unlink(staged.data());
    (void)::unlink(path);
    const int fd = ::open(staged.data(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0)
        return false;
    (void)::fchmod(fd, 0666);
    const bool written =
        len > 0 && ::write(fd, body.data(), static_cast<std::size_t>(len)) == len && ::fsync(fd) == 0;
    (void)::close(fd);
    if (!written || ::rename(staged.data(), path) != 0)
    {
        (void)::unlink(staged.data());
        return false;
    }
    return true;
}

bool ask_etahen_server(pid_t pid) noexcept
{
    const int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return false;
    const timeval limit{2, 0};
    (void)::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    (void)::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    sockaddr_in addr{};
    addr.sin_len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9028);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool sent = false;
    if (::connect(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0)
    {
        static HijackerCommand cmd;
        std::memset(&cmd, 0, sizeof(cmd));
        cmd.magic = static_cast<int>(0xDEADBEEF);
        cmd.cmd = 5;
        cmd.pid = static_cast<int>(pid);
        cmd.ret = -1337;
        sent = ::send(sock, &cmd, sizeof(cmd), 0) == static_cast<ssize_t>(sizeof(cmd));
        std::size_t got = 0;
        while (sent && got < sizeof(cmd))
        {
            const ssize_t n =
                ::recv(sock, reinterpret_cast<char *>(&cmd) + got, sizeof(cmd) - got, 0);
            if (n <= 0)
                break;
            got += static_cast<std::size_t>(n);
        }
    }
    (void)::close(sock);
    return sent;
}

bool ask_hen(pid_t pid, bool full) noexcept
{
    if (::access(kMarkerPath, F_OK) == 0)
    {
        if (full)
            (void)::unlink(kMarkerPath);
        return false;
    }
    {
        const int fd = ::open(kMarkerPath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0)
        {
            (void)::fsync(fd);
            (void)::close(fd);
        }
    }
    (void)::seteuid(::geteuid());
    int published = 0;
    for (const char *p : kHenRequests)
        published += publish_pid(p, pid) ? 1 : 0;
    bool granted = false;
    if (published > 0)
    {
        granted = wait_for_data(pid, full ? 90 : 18);
        for (const char *p : kHenRequests)
            (void)::unlink(p);
        if (full && !granted && ask_etahen_server(pid) && wait_for_data(pid, 60))
            granted = true;
    }
    (void)::unlink(kMarkerPath);
    return granted;
}

Route read_route() noexcept
{
    std::array<char, 16> word{};
    const int fd = ::open(kRoutePath, O_RDONLY);
    if (fd < 0)
        return Route::none;
    (void)::read(fd, word.data(), word.size() - 1);
    (void)::close(fd);
    if (std::strncmp(word.data(), "lapy", 4) == 0)
        return Route::lapy;
    return std::strncmp(word.data(), "hen", 3) == 0 ? Route::hen : Route::none;
}

void write_route(Route route) noexcept
{
    if (route == Route::none)
    {
        (void)::unlink(kRoutePath);
        return;
    }
    if (read_route() == route)
        return;
    ensure_dir_tree(kRouteDir);
    const int fd = ::open(kRoutePath, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    const char *word = (route == Route::lapy) ? "lapy\n" : "hen\n";
    (void)::write(fd, word, std::strlen(word));
    (void)::close(fd);
}

std::string find_app_root() noexcept
{
    for (const char *cand : {
             "/app0",
             "/system_ex/app/PPSA99420",
             "/mnt/sandbox/PPSA99420_000/app0",
             "/data/homebrew/PPSA99420",
         })
    {
        struct stat st{};
        if (::stat((std::string(cand) + "/eboot.bin").c_str(), &st) == 0 && S_ISREG(st.st_mode))
            return std::string(cand);
    }
    return "/app0";
}

} // namespace
#endif

Roots init() noexcept
{
    Roots out{};
#ifdef GRAPHIX_HOST_BUILD
    out.elevated = true;
    out.route = "host";
    out.app_root = ".";
    out.data_root = "/tmp/graphix_data";
    out.exports_dir = out.data_root + "/exports";
    out.fonts_dir = out.data_root + "/fonts";
    ensure_dir_tree(out.exports_dir);
    ensure_dir_tree(out.fonts_dir);
    return out;
#else
    const std::int64_t t0 = hui::sys::monotonic_us();
    // Preload system keyboard while still inside the sandbox (loader refuses 0x0096 after escape).
    const int dlg_rc = sceCommonDialogInitialize();
    const int ime_rc = sceSysmoduleLoadModule(0x0096);
    hui::sys::log("[GRAPHIX] preload ime dialog=0x%08x module=0x%08x",
                  static_cast<unsigned>(dlg_rc), static_cast<unsigned>(ime_rc));

    const pid_t pid = ::getpid();
    if (data_ready(pid))
    {
        out.elevated = true;
        out.route = "existing";
    }
    else
    {
        const bool lapy_first = (read_route() == Route::lapy);
        bool lapy_tried = false;
        auto try_lapy = [&]() {
            lapy_tried = true;
            const auto st = elevation::request(elevation::Capability::filesystem);
            if (st == elevation::Status::ok)
            {
                out.elevated = true;
                out.route = elevation::path();
                write_route(Route::lapy);
            }
            else
            {
                hui::sys::log("[GRAPHIX] lapy status=%u step=%s code=%d",
                              static_cast<unsigned>(st), elevation::step(), elevation::step_code());
            }
        };

        if (lapy_first)
        {
            if (ask_hen(pid, false))
            {
                out.elevated = true;
                out.route = "hen";
                write_route(Route::hen);
            }
            else
            {
                try_lapy();
            }
        }
        if (!out.elevated && ask_hen(pid, true))
        {
            out.elevated = true;
            out.route = "hen";
            write_route(Route::hen);
        }
        if (!out.elevated && !lapy_tried)
            try_lapy();
        if (!out.elevated)
            write_route(Route::none);
    }

    const long long elapsed_ms = static_cast<long long>((hui::sys::monotonic_us() - t0) / 1000);
    hui::sys::log("[GRAPHIX] storage unlock elevated=%d route=%s at_ms=%lld",
                  out.elevated ? 1 : 0, out.route, elapsed_ms);

    out.app_root = find_app_root();
    if (out.elevated)
    {
        out.data_root = "/data/GRAPHIX";
        out.exports_dir = "/data/GRAPHIX/exports";
        out.fonts_dir = "/data/GRAPHIX/fonts";
        ensure_dir_tree(out.exports_dir);
        ensure_dir_tree(out.fonts_dir);
        struct stat ls_st{};
        out.liveshell_available =
            (::stat("/data/LiveShell", &ls_st) == 0 && S_ISDIR(ls_st.st_mode));
        if (out.liveshell_available)
            ensure_dir_tree("/data/LiveShell/video");
    }
    else
    {
        out.data_root = "/download0/graphix";
        out.exports_dir = "/download0/graphix/exports";
        out.fonts_dir = "/download0/graphix/fonts";
        ensure_dir_tree(out.exports_dir);
        ensure_dir_tree(out.fonts_dir);
    }
    hui::sys::log("[GRAPHIX] app_root=%s data_root=%s liveshell=%d",
                  out.app_root.c_str(), out.data_root.c_str(), out.liveshell_available ? 1 : 0);
    return out;
#endif
}

} // namespace graphix::storage
