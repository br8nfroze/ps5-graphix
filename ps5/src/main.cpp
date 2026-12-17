// GRAPHIX (PPSA99420) - Native PS5 OpenGL 4.6 Core application entry point.
// Built on ps5-native-app-boilerplate & ps5-opengl (no WebView, ProsperoStore stack).
// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio/cues.hpp"
#include "audio/mixer.hpp"
#include "audio/music.hpp"
#include "core/frame_stats.hpp"
#include "core/image.hpp"
#include "core/input.hpp"
#include "core/save_file.hpp"
#include "gfx/draw_list.hpp"
#include "gfx/font.hpp"
#include "gfx/renderer.hpp"
#include "graphix/exporter.hpp"
#include "graphix/font3d.hpp"
#include "graphix/scene3d.hpp"
#include "graphix/state.hpp"
#include "graphix/storage_unlock.hpp"
#include "graphix/studio_ui.hpp"
#include "platform/ps5/audio_out.hpp"
#include "platform/ps5/display_egl.hpp"
#include "platform/ps5/ime.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"
#include "ui/fonts.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace
{

struct LoadedFonts
{
    hui::gfx::Font regular_face;
    hui::gfx::Font semibold_face;
    hui::gfx::Font display_face;
    hui::gfx::Font mono_face;
    hui::ui::Fonts refs;

    bool load(hui::gfx::Renderer &renderer, const std::string &assets_dir)
    {
        auto load_one = [&](const char *name, hui::gfx::Font &face, hui::ui::FontRef &ref) {
            std::string data;
            const std::string path = assets_dir + "/fonts/" + name + ".huifont";
            if (!hui::save::read_file(path, &data, 8u << 20) || !face.load(data))
            {
                hui::sys::log("[GRAPHIX] failed to load font: %s", path.c_str());
                return false;
            }
            ref = {&face, renderer.batch().create_font_texture(face)};
            return ref.texture != 0;
        };

        if (!load_one("inter-regular", regular_face, refs.regular)) return false;
        if (!load_one("inter-semibold", semibold_face, refs.semibold)) return false;
        if (!load_one("montserrat-medium", display_face, refs.display)) return false;
        if (!load_one("dejavu-sans-mono", mono_face, refs.mono)) return false;
        refs.pixel = refs.mono;
        refs.hand = refs.regular;
        return true;
    }
};

enum class ImeTarget
{
    none,
    word,
    export_name,
};

void rescan_custom_fonts(graphix::StudioState &state, const graphix::storage::Roots &roots,
                         bool notify)
{
    const std::string prev_path = state.active_custom_font_path();
    graphix::font3d::clear_cache();

    std::vector<std::string> user_dirs;
    user_dirs.push_back(roots.fonts_dir);
    if (roots.elevated)
        user_dirs.emplace_back("/mnt/usb0/GRAPHIX/fonts");
    if (roots.fonts_dir != "/download0/graphix/fonts")
        user_dirs.emplace_back("/download0/graphix/fonts");

    std::vector<graphix::CustomFontEntry> user_fonts = graphix::font3d::scan_fonts(user_dirs, false);
    const std::vector<std::string> sys_dirs = {
        "/preinst/common/font",
        "/system/common/font2",
        "/system/common/font",
    };
    std::vector<graphix::CustomFontEntry> sys_fonts = graphix::font3d::scan_fonts(sys_dirs, true);

    auto lower_eq = [](const std::string &a, const std::string &b) {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            if (std::tolower(static_cast<unsigned char>(a[i])) !=
                std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        }
        return true;
    };

    const std::size_t user_count = user_fonts.size();
    std::size_t sys_count = 0;
    state.custom_fonts = std::move(user_fonts);
    for (auto &sf : sys_fonts)
    {
        bool dup = false;
        for (const auto &ef : state.custom_fonts)
        {
            if (ef.path == sf.path || lower_eq(ef.name, sf.name))
            {
                dup = true;
                break;
            }
        }
        if (!dup)
        {
            state.custom_fonts.push_back(std::move(sf));
            ++sys_count;
        }
    }

    state.custom_font_index = -1;
    if (!prev_path.empty())
    {
        for (std::size_t i = 0; i < state.custom_fonts.size(); ++i)
        {
            if (state.custom_fonts[i].path == prev_path)
            {
                state.custom_font_index = static_cast<int>(i);
                break;
            }
        }
        state.text_dirty = true;
    }
    else if (notify && user_count > 0)
    {
        // Jump straight to the first (newest-batch) imported custom font when pressing Import/Rescan.
        state.custom_font_index = 0;
        state.text_dirty = true;
    }

    hui::sys::log("[GRAPHIX] fonts scanned: custom=%zu system=%zu total=%zu dir=%s", user_count,
                  sys_count, state.custom_fonts.size(), roots.fonts_dir.c_str());
    if (notify)
    {
        if (state.custom_fonts.empty())
        {
            state.show_toast("Drop .ttf/.otf in " + roots.fonts_dir, 3.2f);
        }
        else
        {
            char msg[96];
            if (user_count > 0 && sys_count > 0)
                std::snprintf(msg, sizeof(msg), "Found %zu custom + %zu PS5 fonts", user_count,
                              sys_count);
            else if (sys_count > 0)
                std::snprintf(msg, sizeof(msg), "Found %zu PS5 system font%s", sys_count,
                              sys_count == 1 ? "" : "s");
            else
                std::snprintf(msg, sizeof(msg), "Found %zu custom font%s", user_count,
                              user_count == 1 ? "" : "s");
            state.show_toast(msg, 2.6f);
        }
    }
}

} // namespace

int main()
{
    using namespace hui;
    using namespace graphix;

    sys::log("[GRAPHIX] booting native PS5 OpenGL 4.6 app (PPSA99420 v2.1)");

    // Preload system keyboard inside sandbox, unlock /data (existing -> HEN -> Lapy), resolve paths.
    const storage::Roots roots = storage::init();
    const std::string assets_dir = roots.app_root + "/assets";

    // Open 1080p60 fullscreen EGL + OpenGL 4.6 Core context (TV scales cleanly to 4K).
    ps5::Display display;
    if (!display.open(1920, 1080))
    {
        sys::log("[GRAPHIX] display.open failed");
        sys::quit();
    }

    gfx::Renderer renderer;
    LoadedFonts fonts;
    if (!renderer.init() || !fonts.load(renderer, assets_dir))
    {
        sys::log("[GRAPHIX] renderer or font init failed");
        display.close();
        sys::quit();
    }

    // Load brand icon texture (512x512 PNG)
    std::uint32_t icon_texture = 0;
    {
        std::string encoded;
        Image img;
        if (save::read_file(assets_dir + "/images/icon.png", &encoded, 2u << 20) &&
            decode_png(encoded, img))
        {
            icon_texture = renderer.batch().create_texture(img.width, img.height, img.rgba.data());
        }
    }

    // Initialize 3D PBR scene + load Blender Tesla Roadster GLB
    Scene3D scene3d;
    if (!scene3d.init(display.width(), display.height(), assets_dir))
    {
        sys::log("[GRAPHIX] Scene3D init failed");
        renderer.release();
        display.close();
        sys::quit();
    }

    StudioState state;
    state.storage_elevated = roots.elevated;
    state.storage_route = roots.route;
    state.liveshell_available = roots.liveshell_available;
    state.usb_available = roots.elevated && storage::usb_mounted();
    state.default_exports_dir = roots.exports_dir;
    state.default_fonts_dir = roots.fonts_dir;
    state.reset_stars();
    state.roadster_loaded = scene3d.roadster_ready();
    rescan_custom_fonts(state, roots, false);
    scene3d.rebuild_text(state);
    state.text_dirty = false;

    // DualSense controller
    ps5::Pad pad;
    if (!pad.open())
        sys::log("[GRAPHIX] controller not initially available");
    InputTracker tracker;
    std::array<PadSample, 64> samples{};

    // Native 48 kHz audio mixer + UI cues + looping MP3 BGM
    audio::Mixer mixer;
    audio::SoundBank sounds;
    const auto bank_stats = sounds.load(assets_dir + "/audio/sfx");
    sys::log("[GRAPHIX] sfx files=%d rejected=%d", bank_stats.files, bank_stats.rejected);

    audio::MusicPlayer music;
    const auto seed = static_cast<std::uint64_t>(sys::monotonic_us());
    const int songs = music.init(mixer, assets_dir + "/audio/music", seed, "bgm.mp3");
    state.bgm_available = (songs > 0);
    sys::log("[GRAPHIX] bgm songs=%d", songs);
    float applied_music_gain = state.bgm_available ? state.bgm_volume : 0.0f;
    bool applied_sfx_enabled = state.sfx_enabled;
    mixer.set_bus_gain(audio::Bus::music, applied_music_gain);
    mixer.set_bus_gain(audio::Bus::ui, applied_sfx_enabled ? 0.85f : 0.0f);
    mixer.set_bus_gain(audio::Bus::sfx, applied_sfx_enabled ? 0.85f : 0.0f);
    if (state.bgm_available)
        music.pump(0.0f);

    ps5::AudioOut audio_out;
    audio_out.start(mixer);

    StudioUI ui;
    Exporter exporter;
    bool export_defer_step = false;
    ps5::Ime keyboard;
    ImeTarget keyboard_waiting = ImeTarget::none;
    ImeTarget keyboard_active = ImeTarget::none;
    bool splash_hidden = false;

    gfx::DrawList bg_list;
    gfx::DrawList hud_list;
    std::vector<audio::CueEvent> cues;
    cues.reserve(16);

    FrameStats frame_stats;
    std::int64_t last_us = sys::monotonic_us();
    std::int64_t stats_us = last_us;
    std::int64_t usb_check_us = last_us;
    std::uint64_t frame_num = 0;

    if (state.sfx_enabled)
        sounds.play(mixer, audio::SoundSet::glass, {audio::Cue::welcome, 1.0f, 0.0f, 0.7f});

    while (!state.request_quit)
    {
        const std::int64_t now_us = sys::monotonic_us();
        const float dt = clampf(static_cast<float>(now_us - last_us) * 1e-6f, 0.0005f, 0.05f);
        const double frame_ms = static_cast<double>(now_us - last_us) * 1e-3;
        last_us = now_us;

        if (frame_num > 0 && !exporter.active())
        {
            frame_stats.add(frame_ms);
            state.fps = lerpf(state.fps, 1.0f / std::max(dt, 0.001f), 0.08f);
        }
        if (now_us - stats_us >= 10'000'000 && frame_stats.count() > 0)
        {
            char line[160];
            frame_stats.format(line, sizeof(line));
            sys::log("[GRAPHIX] %s stars=%zu fonts=%zu", line, state.stars.size(),
                     state.custom_fonts.size());
            frame_stats.reset();
            stats_us = now_us;
        }
        if (roots.elevated && state.active_tab == MenuTab::exporter &&
            now_us - usb_check_us >= 2'000'000)
        {
            state.usb_available = storage::usb_mounted();
            usb_check_us = now_us;
        }

        const std::size_t n = pad.read(samples);
        const InputFrame input =
            tracker.update(std::span<const PadSample>(samples.data(), n),
                           static_cast<std::uint64_t>(now_us));
        pad.tick(dt);

        // Open native PS5 system keyboard cleanly once Cross is released
        if (state.request_ime)
        {
            state.request_ime = false;
            keyboard_waiting = ImeTarget::word;
        }
        if (state.request_export_name_ime)
        {
            state.request_export_name_ime = false;
            keyboard_waiting = ImeTarget::export_name;
        }
        if (keyboard_waiting != ImeTarget::none && !input.is_held(Action::confirm))
        {
            const ImeTarget target = keyboard_waiting;
            keyboard_waiting = ImeTarget::none;
            bool opened = false;
            if (target == ImeTarget::word)
                opened = keyboard.open("GRAPHIX 3D Word", "Enter logo text (max 16)",
                                       state.word, 16, ps5::Ime::Enter::go);
            else
                opened = keyboard.open("Export Filename", "Leave blank for auto name",
                                       state.export_filename, 40, ps5::Ime::Enter::go);
            if (opened)
                keyboard_active = target;
            sys::log("[GRAPHIX] ime target=%d open=%d", static_cast<int>(target), opened ? 1 : 0);
        }
        if (keyboard_active != ImeTarget::none)
        {
            const auto st = keyboard.poll();
            if (st == ps5::Ime::State::accepted)
            {
                if (keyboard_active == ImeTarget::word && !keyboard.text().empty())
                {
                    state.word = keyboard.text().substr(0, 16);
                    state.text_dirty = true;
                    state.show_toast("Word: " + state.word);
                }
                else if (keyboard_active == ImeTarget::export_name)
                {
                    state.export_filename = keyboard.text().substr(0, 40);
                    state.show_toast(state.export_filename.empty()
                                         ? "Filename: Auto"
                                         : ("Filename: " + state.export_filename));
                }
                keyboard_active = ImeTarget::none;
            }
            else if (st == ps5::Ime::State::cancelled || st == ps5::Ime::State::failed)
            {
                keyboard_active = ImeTarget::none;
            }
        }
        else if (keyboard_waiting == ImeTarget::none)
        {
            cues.clear();
            ui.update(state, input, dt, cues);
            if (state.sfx_enabled)
            {
                for (const auto &ev : cues)
                    sounds.play(mixer, audio::SoundSet::glass, ev);
            }
        }

        if (state.request_rescan_fonts)
        {
            state.request_rescan_fonts = false;
            rescan_custom_fonts(state, roots, true);
        }

        if (state.request_export_cancel)
        {
            state.request_export_cancel = false;
            exporter.cancel(state);
        }

        if (state.request_export_start)
        {
            state.request_export_start = false;
            if (exporter.start(scene3d, state))
                export_defer_step = true; // show modal for 1 frame before first encode step
            else if (state.sfx_enabled)
                sounds.play(mixer, audio::SoundSet::glass, {audio::Cue::error, 1.0f, 0.0f, 0.9f});
        }

        if (state.text_dirty)
        {
            scene3d.rebuild_text(state);
            state.text_dirty = false;
        }

        if (state.lightbar_dirty)
        {
            state.lightbar_dirty = false;
            pad.set_light_bar(static_cast<std::uint8_t>(std::round(state.paint_color.x * 255.0f)),
                              static_cast<std::uint8_t>(std::round(state.paint_color.y * 255.0f)),
                              static_cast<std::uint8_t>(std::round(state.paint_color.z * 255.0f)));
        }

        if (state.rumble_pulse)
        {
            state.rumble_pulse = false;
            if (state.haptics_enabled)
                pad.rumble(0.28f, 0.045f);
        }

        // Audio bus gains & streaming decode pump
        const float target_music_gain =
            (state.bgm_available && !state.bgm_muted) ? state.bgm_volume : 0.0f;
        if (std::fabs(target_music_gain - applied_music_gain) > 0.0005f)
        {
            applied_music_gain = target_music_gain;
            mixer.set_bus_gain(audio::Bus::music, applied_music_gain);
        }
        if (state.sfx_enabled != applied_sfx_enabled)
        {
            applied_sfx_enabled = state.sfx_enabled;
            const float sg = applied_sfx_enabled ? 0.85f : 0.0f;
            mixer.set_bus_gain(audio::Bus::ui, sg);
            mixer.set_bus_gain(audio::Bus::sfx, sg);
        }
        if (state.bgm_available)
            music.pump(dt);

        // Advance active export by one frame per tick so audio & progress stay responsive
        if (exporter.active())
        {
            if (export_defer_step)
            {
                export_defer_step = false;
            }
            else
            {
                const ExportStepResult r = exporter.step(scene3d, state);
                if (r == ExportStepResult::finished)
                {
                    if (state.sfx_enabled)
                        sounds.play(mixer, audio::SoundSet::glass,
                                    {audio::Cue::spawn, 1.15f, 0.0f, 0.9f});
                    state.rumble_pulse = true;
                }
                else if (r == ExportStepResult::failed)
                {
                    if (state.sfx_enabled)
                        sounds.play(mixer, audio::SoundSet::glass,
                                    {audio::Cue::error, 1.0f, 0.0f, 0.9f});
                }
            }
        }

        // 1. Render 3D PBR scene into off-screen FBO with 24-bit depth
        scene3d.render(state);

        // 2. Composite 3D frame -> real-time frosted glass blur -> crisp HUI studio overlay
        bg_list.clear();
        bg_list.image(scene3d.color_texture(),
                      {0.0f, 0.0f, gfx::kVirtualWidth, gfx::kVirtualHeight},
                      gfx::kCanvasUv, gfx::Color{1.0f, 1.0f, 1.0f, 1.0f});

        hud_list.clear();
        ui.draw(hud_list, state, fonts.refs, renderer.glass_texture(), icon_texture);

        renderer.begin();
        renderer.draw(bg_list);
        renderer.glass();
        renderer.draw(hud_list);
        renderer.present(0, display.width(), display.height());

        if (!display.swap())
        {
            sys::log("[GRAPHIX] display.swap failed at frame=%llu",
                     static_cast<unsigned long long>(frame_num));
            break;
        }
        if (!splash_hidden)
        {
            splash_hidden = true;
            sys::hide_splash_screen();
            sys::log("[GRAPHIX] first frame presented, splash hidden");
        }
        ++frame_num;
    }

    sys::log("[GRAPHIX] shutting down cleanly");
    exporter.cancel(state);
    keyboard.close();
    audio_out.stop();
    pad.close();
    scene3d.release();
    renderer.release();
    display.close();
    sys::quit();
}
