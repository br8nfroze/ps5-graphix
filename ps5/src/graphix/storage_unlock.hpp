// GRAPHIX - PS5 sandbox filesystem unlock & app/storage path resolution.
// Adapted from ProsperoStore (Copyright (C) 2026 BlackBearReloaded).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace graphix::storage
{

struct Roots
{
    bool elevated = false;
    const char *route = "none"; // "existing", "hen", "resident", "helper", "none"
    std::string app_root;       // /app0 or /system_ex/app/PPSA99420
    std::string data_root;      // /data/GRAPHIX (when elevated) or /download0/graphix
    std::string exports_dir;    // default export folder
    std::string fonts_dir;      // default custom fonts folder
    bool liveshell_available = false;
};

// Preloads the PS5 system keyboard module while still inside the sandbox
// (the loader refuses module 0x0096 after escaping), unlocks /data via
// existing -> etaHEN/OnionHEN -> Lapy resident -> packaged lapy.elf,
// and prepares /data/GRAPHIX/{exports,fonts} (or /download0/graphix fallback).
// Must be called once during single-threaded startup before opening EGL.
Roots init() noexcept;

// Returns true if /mnt/usb0 is currently mounted and accessible.
bool usb_mounted() noexcept;

// Ensures every parent directory of a POSIX path exists (0777 on /data, 0755 elsewhere).
bool ensure_dir_tree(const std::string &path) noexcept;

} // namespace graphix::storage
