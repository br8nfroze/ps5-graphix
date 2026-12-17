// GRAPHIX - Shared studio state, presets, export config, custom fonts, and finishes.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "graphix/math3d.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace graphix
{

enum class SubjectMode : int
{
    text = 0,
    cuban = 1,
    butterfly = 2,
    heart = 3,
    bow = 4,
    count = 5,
};
constexpr int kSubjectCount = static_cast<int>(SubjectMode::count);

enum class ChainDiamonds : int
{
    plain = 0,
    iced = 1,
    dancing = 2,
    count = 3,
};
constexpr int kChainDiamondCount = static_cast<int>(ChainDiamonds::count);

enum class FontStyle : int
{
    y2k = 0,
    cybersigilism = 1,
    neotribal = 2,
};

enum class SpinMode : int
{
    turntable = 0,
    wobble = 1,
    tumble = 2,
};

enum class BgMode : int
{
    oled = 0,
    cybergrid = 1,
    chroma = 2,
};

enum class MenuTab : int
{
    studio = 0,
    paint = 1,
    stars = 2,
    exporter = 3,
    audio = 4,
    count = 5,
};

enum class ExportFormat : int
{
    png = 0,
    jpg = 1,
    bmp = 2,
    tga = 3,
    gif = 4,
    mp4 = 5,
    count = 6,
};

enum class ExportBg : int
{
    match = 0,
    oled = 1,
    cybergrid = 2,
    chroma = 3,
    transparent = 4,
    count = 5,
};

enum class ExportDest : int
{
    graphix = 0,   // /data/GRAPHIX/exports (or /download0 fallback)
    liveshell = 1, // /data/LiveShell/video
    usb = 2,       // /mnt/usb0/GRAPHIX
    sandbox = 3,   // /download0/graphix/exports
    count = 4,
};

struct CustomFontEntry
{
    std::string name;       // display name (SFNT full name or filename stem)
    std::string path;       // full path to .ttf / .otf
    bool is_system = false; // true when sourced from PS5 internal system fonts
};

struct FinishDef
{
    const char *name;
    float default_roughness;
    float metalness;
    float clearcoat;
    float env_intensity;
};

struct ColorPresetDef
{
    const char *name;
    std::uint32_t hex;
    Vec3 color;
    Vec3 rim1;
    Vec3 rim2;
};

struct StarSparkle
{
    Vec3 pos;
    float scale = 1.0f;
    float phase = 0.0f;
};

constexpr int kFinishCount = 12;
constexpr FinishDef kFinishes[kFinishCount] = {
    {"Chrome",           0.04f, 1.00f, 0.45f, 2.20f},
    {"Solid Gloss",      0.14f, 0.06f, 1.00f, 1.40f},
    {"Metallic",         0.20f, 0.80f, 0.92f, 1.90f},
    {"Pearlescent",      0.16f, 0.40f, 1.00f, 1.85f},
    {"Chameleon",        0.14f, 0.88f, 1.00f, 2.10f},
    {"Candy",            0.11f, 0.68f, 1.00f, 2.05f},
    {"Satin / Frozen",   0.38f, 0.62f, 0.16f, 1.20f},
    {"Matte / Flat",     0.86f, 0.04f, 0.00f, 0.45f},
    {"Metal Flake",      0.22f, 0.88f, 1.00f, 2.05f},
    {"Oil Slick / Holo", 0.06f, 0.98f, 1.00f, 2.30f},
    {"Brushed Metal",    0.26f, 0.92f, 0.22f, 1.80f},
    {"Carbon Fiber",     0.24f, 0.35f, 1.00f, 1.60f},
};

constexpr int kColorPresetCount = 12;
constexpr ColorPresetDef kColorPresets[kColorPresetCount] = {
    {"Silver",      0xf4f7ff, {0.96f, 0.97f, 1.00f}, {0.65f, 0.71f, 0.99f}, {0.22f, 0.74f, 0.97f}},
    {"Obsidian",    0x3f3f48, {0.25f, 0.25f, 0.29f}, {0.51f, 0.55f, 0.97f}, {0.96f, 0.25f, 0.37f}},
    {"Blood Red",   0xf4243d, {0.96f, 0.14f, 0.24f}, {1.00f, 0.08f, 0.22f}, {0.65f, 0.04f, 0.10f}},
    {"Holo Prism",  0xf0d1ff, {0.94f, 0.82f, 1.00f}, {0.96f, 0.25f, 0.45f}, {0.13f, 0.83f, 0.93f}},
    {"Cyber Amber", 0xff9e2e, {1.00f, 0.62f, 0.18f}, {1.00f, 0.35f, 0.00f}, {0.98f, 0.80f, 0.08f}},
    {"Acid Green",  0xadfa3d, {0.68f, 0.98f, 0.24f}, {0.52f, 0.80f, 0.09f}, {0.06f, 0.73f, 0.51f}},
    {"Ice Blue",    0x7ad9ff, {0.48f, 0.85f, 1.00f}, {0.06f, 0.65f, 0.91f}, {0.39f, 0.40f, 0.95f}},
    {"24K Gold",    0xffd152, {1.00f, 0.82f, 0.32f}, {0.96f, 0.62f, 0.04f}, {0.98f, 0.44f, 0.52f}},
    {"Rose Gold",   0xf4a89e, {0.96f, 0.66f, 0.62f}, {1.00f, 0.72f, 0.68f}, {0.98f, 0.84f, 0.70f}},
    {"Baby Pink",   0xffb3da, {1.00f, 0.70f, 0.85f}, {1.00f, 0.76f, 0.92f}, {0.88f, 0.78f, 1.00f}},
    {"Hot Pink",    0xff2d95, {1.00f, 0.18f, 0.58f}, {1.00f, 0.24f, 0.72f}, {0.96f, 0.55f, 0.98f}},
    {"Lavender",    0xc9a3ff, {0.79f, 0.64f, 1.00f}, {0.82f, 0.66f, 1.00f}, {0.62f, 0.86f, 1.00f}},
};

constexpr const char *kWordPresets[] = {
    "GRAPHIX", "PS5", "STUDIO", "CHROME", "CYBER", "SIGIL", "VOID", "PROSPERO",
};
constexpr int kWordPresetCount = static_cast<int>(sizeof(kWordPresets) / sizeof(kWordPresets[0]));

constexpr const char *kSubjectNames[kSubjectCount] = {
    "3D Text", "Cuban Chain", "Butterfly", "Puffy Heart", "Ribbon Bow",
};
constexpr const char *kChainDiamondNames[kChainDiamondCount] = {
    "Plain", "Iced", "Dancing",
};
constexpr const char *kFontStyleNames[3] = {"Wide", "Cybersigilism", "Neo-Tribal"};
constexpr const char *kSpinModeNames[3] = {"Y-Turntable", "Wobble", "3D Tumble"};
constexpr const char *kBgModeNames[3] = {"OLED Black", "Cyber Grid", "Chroma Green"};
constexpr const char *kTabNames[5] = {"STUDIO", "PAINT", "STARS", "EXPORT", "AUDIO"};

constexpr const char *kExportFormatNames[6] = {
    "PNG", "JPG", "BMP", "TGA", "GIF Loop", "MP4 Loop",
};
constexpr const char *kExportFormatExts[6] = {
    ".png", ".jpg", ".bmp", ".tga", ".gif", ".mp4",
};
constexpr const char *kExportBgNames[5] = {
    "Match Studio", "OLED Black", "Cyber Grid", "Chroma Green", "Transparent",
};
constexpr const char *kExportDestNames[4] = {
    "GRAPHIX", "LiveShell", "USB Drive", "Sandbox",
};
constexpr int kExportDurations[3] = {2, 4, 6};

inline bool export_is_animated(ExportFormat fmt)
{
    return fmt == ExportFormat::gif || fmt == ExportFormat::mp4;
}

inline bool export_supports_alpha(ExportFormat fmt)
{
    return fmt == ExportFormat::png || fmt == ExportFormat::tga;
}

struct ExportResDef
{
    const char *label;
    int width;
    int height;
};

inline int export_res_count(ExportFormat fmt)
{
    return export_is_animated(fmt) ? 3 : 4;
}

inline ExportResDef export_res_def(ExportFormat fmt, int index)
{
    static constexpr ExportResDef kStill[4] = {
        {"1080p", 1920, 1080},
        {"1440p", 2560, 1440},
        {"4K UHD", 3840, 2160},
        {"1080x1080", 1080, 1080},
    };
    static constexpr ExportResDef kGif[3] = {
        {"480p", 854, 480},
        {"720p", 1280, 720},
        {"540x540", 540, 540},
    };
    static constexpr ExportResDef kMp4[3] = {
        {"720p", 1280, 720},
        {"1080p", 1920, 1080},
        {"720x720", 720, 720},
    };
    if (fmt == ExportFormat::gif)
        return kGif[(index % 3 + 3) % 3];
    if (fmt == ExportFormat::mp4)
        return kMp4[(index % 3 + 3) % 3];
    return kStill[(index % 4 + 4) % 4];
}

inline int export_fps_value(ExportFormat fmt, int index)
{
    if (fmt == ExportFormat::gif)
        return (index & 1) ? 24 : 15;
    return (index & 1) ? 30 : 24;
}

struct StudioState
{
    SubjectMode subject = SubjectMode::text;
    ChainDiamonds chain_diamonds = ChainDiamonds::iced;
    std::string word = "GRAPHIX";
    int word_preset = 0;
    FontStyle font_style = FontStyle::y2k;
    int custom_font_index = -1; // -1 = built-in font_style; >= 0 = index into custom_fonts
    std::vector<CustomFontEntry> custom_fonts;
    bool text_dirty = true;

    int finish_index = 0;
    int color_preset = 0; // -1 = custom RGB
    Vec3 paint_color = kColorPresets[0].color;
    Vec3 rim1 = kColorPresets[0].rim1;
    Vec3 rim2 = kColorPresets[0].rim2;
    float roughness = kFinishes[0].default_roughness;

    SpinMode spin_mode = SpinMode::turntable;
    float spin_speed = 1.15f;
    float extrude_depth = 0.48f;
    float scale = 1.0f;
    float cam_distance = 8.8f;
    Vec2 orbit = {0.12f, -0.35f};
    bool object_unlocked = false;
    Vec2 object_offset = {0.0f, 0.0f};
    BgMode bg_mode = BgMode::oled;

    bool show_rings = true;
    bool show_wings = false;
    bool show_stars = true;
    bool show_dust = true;
    bool star_cursor_enabled = true;
    Vec3 cursor_pos = {0.0f, 0.0f, 0.35f};
    float star_size = 1.0f;
    std::vector<StarSparkle> stars;

    // Export configuration & runtime status
    ExportFormat export_format = ExportFormat::png;
    int export_res_index = 0;
    ExportBg export_bg = ExportBg::match;
    int export_duration_index = 1; // 4s default
    int export_fps_index = 0;      // 15 fps GIF / 24 fps MP4
    ExportDest export_dest = ExportDest::graphix;
    std::string export_filename; // empty = auto-generate
    bool storage_elevated = false;
    std::string storage_route = "none";
    bool liveshell_available = false;
    bool usb_available = false;
    std::string default_exports_dir = "/download0/graphix/exports";
    std::string default_fonts_dir = "/download0/graphix/fonts";

    bool export_active = false;
    int export_frame = 0;
    int export_total_frames = 0;
    std::string export_status_text;
    std::string last_export_path;
    std::string last_export_error;

    bool bgm_muted = false;
    float bgm_volume = 0.65f;
    bool sfx_enabled = true;
    bool haptics_enabled = true;
    bool show_fps = true;
    bool bgm_available = false;

    bool panel_open = true;
    bool zen_mode = false; // Touchpad: hides all HUD including hints for pure recording
    MenuTab active_tab = MenuTab::studio;
    int focus_row = 0;
    float panel_anim = 1.0f; // 0 = hidden, 1 = visible

    float elapsed = 0.0f;
    float spin_y = 0.0f;
    float spin_x = 0.0f;
    float spin_z = 0.0f;
    float wheel_angle = 0.0f;
    float fps = 60.0f;

    std::string toast_text;
    float toast_timer = 0.0f;

    bool request_ime = false;
    bool request_export_name_ime = false;
    bool request_rescan_fonts = false;
    bool request_export_start = false;
    bool request_export_cancel = false;
    bool request_quit = false;
    bool lightbar_dirty = true;
    bool rumble_pulse = false;

    std::uint32_t rng_state = 0x9e3779b9u;

    float rand01()
    {
        rng_state ^= rng_state << 13;
        rng_state ^= rng_state >> 17;
        rng_state ^= rng_state << 5;
        return static_cast<float>(rng_state & 0x00ffffffu) / static_cast<float>(0x01000000u);
    }

    void show_toast(const std::string &msg, float seconds = 2.4f)
    {
        toast_text = msg;
        toast_timer = seconds;
    }

    std::string active_font_label() const
    {
        if (custom_font_index >= 0 &&
            static_cast<std::size_t>(custom_font_index) < custom_fonts.size())
            return custom_fonts[static_cast<std::size_t>(custom_font_index)].name;
        return kFontStyleNames[static_cast<int>(font_style)];
    }

    std::string active_custom_font_path() const
    {
        if (custom_font_index >= 0 &&
            static_cast<std::size_t>(custom_font_index) < custom_fonts.size())
            return custom_fonts[static_cast<std::size_t>(custom_font_index)].path;
        return {};
    }

    bool active_font_is_system() const
    {
        if (custom_font_index >= 0 &&
            static_cast<std::size_t>(custom_font_index) < custom_fonts.size())
            return custom_fonts[static_cast<std::size_t>(custom_font_index)].is_system;
        return false;
    }

    std::string export_dest_path() const
    {
        switch (export_dest)
        {
        case ExportDest::graphix:   return default_exports_dir;
        case ExportDest::liveshell: return "/data/LiveShell/video";
        case ExportDest::usb:       return "/mnt/usb0/GRAPHIX";
        case ExportDest::sandbox:   return "/download0/graphix/exports";
        default:                    return default_exports_dir;
        }
    }

    void reset_stars()
    {
        stars = {
            {{-2.85f,  1.05f,  0.45f}, 1.15f, 0.0f},
            {{ 2.95f, -0.95f,  0.45f}, 1.05f, 1.3f},
            {{ 2.35f,  1.25f, -0.35f}, 0.75f, 2.6f},
            {{-2.45f, -1.15f, -0.35f}, 0.80f, 3.9f},
            {{ 0.00f,  1.48f,  0.30f}, 0.65f, 5.2f},
        };
    }

    void add_random_stars(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            const float a = rand01() * kTau;
            const float rx = 1.35f + rand01() * 2.55f;
            const float ry = 0.65f + rand01() * 1.45f;
            const float z = (rand01() - 0.5f) * 1.5f;
            const float sc = clampf(star_size * (0.55f + rand01() * 0.9f), 0.25f, 2.5f);
            stars.push_back({{std::cos(a) * rx, std::sin(a) * ry, z}, sc, rand01() * kTau});
        }
        show_stars = true;
    }

    void set_finish(int idx)
    {
        finish_index = (idx % kFinishCount + kFinishCount) % kFinishCount;
        roughness = kFinishes[finish_index].default_roughness;
    }

    void set_color_preset(int idx)
    {
        color_preset = (idx % kColorPresetCount + kColorPresetCount) % kColorPresetCount;
        paint_color = kColorPresets[color_preset].color;
        rim1 = kColorPresets[color_preset].rim1;
        rim2 = kColorPresets[color_preset].rim2;
        lightbar_dirty = true;
    }

    void reset_camera()
    {
        orbit = {0.12f, -0.35f};
        object_offset = {0.0f, 0.0f};
        cam_distance = 8.8f;
        spin_x = 0.0f;
        spin_z = 0.0f;
    }
};

} // namespace graphix
