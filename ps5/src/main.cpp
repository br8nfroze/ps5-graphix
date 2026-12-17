// GRAPHIX (PPSA99420) - Native PS5 OpenGL 4.6 Core application entry point.
// Built on ps5-native-app-boilerplate & ps5-opengl (no WebView, single eboot.bin).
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
#include "graphix/scene3d.hpp"
#include "graphix/state.hpp"
#include "graphix/studio_ui.hpp"
#include "platform/ps5/audio_out.hpp"
#include "platform/ps5/display_egl.hpp"
#include "platform/ps5/ime.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"
#include "ui/fonts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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

std::string resolve_app_root()
{
    std::string probe;
    if (hui::save::read_file("/app0/assets/fonts/inter-regular.huifont", &probe, 64))
        return "/app0";
    if (hui::save::read_file("/data/homebrew/PPSA99420/assets/fonts/inter-regular.huifont", &probe, 64))
        return "/data/homebrew/PPSA99420";
    return "/app0";
}

} // namespace

int main()
{
    using namespace hui;
    using namespace graphix;

    sys::log("[GRAPHIX] booting native PS5 OpenGL 4.6 app (PPSA99420)");
    const std::string app_root = resolve_app_root();
    const std::string assets_dir = app_root + "/assets";
    sys::log("[GRAPHIX] app_root=%s", app_root.c_str());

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
    state.reset_stars();
    state.roadster_loaded = scene3d.roadster_ready();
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
    ps5::Ime keyboard;
    bool keyboard_waiting_release = false;
    bool keyboard_active = false;
    bool splash_hidden = false;

    gfx::DrawList bg_list;
    gfx::DrawList hud_list;
    std::vector<audio::CueEvent> cues;
    cues.reserve(16);

    FrameStats frame_stats;
    std::int64_t last_us = sys::monotonic_us();
    std::int64_t stats_us = last_us;
    std::uint64_t frame_num = 0;

    if (state.sfx_enabled)
        sounds.play(mixer, audio::SoundSet::glass, {audio::Cue::welcome, 1.0f, 0.0f, 0.7f});

    while (!state.request_quit)
    {
        const std::int64_t now_us = sys::monotonic_us();
        const float dt = clampf(static_cast<float>(now_us - last_us) * 1e-6f, 0.0005f, 0.05f);
        const double frame_ms = static_cast<double>(now_us - last_us) * 1e-3;
        last_us = now_us;

        if (frame_num > 0)
        {
            frame_stats.add(frame_ms);
            state.fps = lerpf(state.fps, 1.0f / std::max(dt, 0.001f), 0.08f);
        }
        if (now_us - stats_us >= 10'000'000 && frame_stats.count() > 0)
        {
            char line[160];
            frame_stats.format(line, sizeof(line));
            sys::log("[GRAPHIX] %s stars=%zu", line, state.stars.size());
            frame_stats.reset();
            stats_us = now_us;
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
            keyboard_waiting_release = true;
        }
        if (keyboard_waiting_release && !input.is_held(Action::confirm))
        {
            keyboard_waiting_release = false;
            keyboard_active = keyboard.open("GRAPHIX 3D Word", "Enter logo text (max 16)",
                                            state.word, 16, ps5::Ime::Enter::go);
            sys::log("[GRAPHIX] ime open=%d", keyboard_active ? 1 : 0);
        }
        if (keyboard_active)
        {
            const auto st = keyboard.poll();
            if (st == ps5::Ime::State::accepted)
            {
                keyboard_active = false;
                if (!keyboard.text().empty())
                {
                    state.word = keyboard.text().substr(0, 16);
                    state.text_dirty = true;
                    state.show_toast("Word: " + state.word);
                }
            }
            else if (st == ps5::Ime::State::cancelled || st == ps5::Ime::State::failed)
            {
                keyboard_active = false;
            }
        }
        else if (!keyboard_waiting_release)
        {
            cues.clear();
            ui.update(state, input, dt, cues);
            if (state.sfx_enabled)
            {
                for (const auto &ev : cues)
                    sounds.play(mixer, audio::SoundSet::glass, ev);
            }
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
    keyboard.close();
    audio_out.stop();
    pad.close();
    scene3d.release();
    renderer.release();
    display.close();
    sys::quit();
}
