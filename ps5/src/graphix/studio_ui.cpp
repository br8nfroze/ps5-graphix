// GRAPHIX - Native frosted-glass studio UI (built on ps5-homebrew-ui / HUI).
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graphix/studio_ui.hpp"

#include "ui/glyphs.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace graphix
{

namespace
{

using hui::Action;
using hui::Direction;
using hui::audio::Cue;
using hui::audio::CueEvent;
using hui::gfx::Align;
using hui::gfx::Color;
using hui::gfx::DrawList;
using hui::gfx::Rect;
using hui::ui::Button;
using hui::ui::Fonts;
using hui::ui::GlyphStyle;
using hui::ui::Hint;
using hui::ui::HintLayout;

inline void emit(std::vector<CueEvent> &cues, Cue cue, float pitch = 1.0f, float pan = 0.25f)
{
    cues.push_back({cue, pitch, pan, 0.9f, hui::audio::SoundSet::glass});
}

inline Color accent_from_state(const StudioState &s, float alpha = 1.0f)
{
    return {clampf(s.rim1.x * 0.85f + 0.15f, 0.2f, 1.0f),
            clampf(s.rim1.y * 0.85f + 0.15f, 0.2f, 1.0f),
            clampf(s.rim1.z * 0.85f + 0.15f, 0.2f, 1.0f), alpha};
}

inline Color rgb_color(Vec3 c, float alpha = 1.0f)
{
    return {clampf(c.x, 0.0f, 1.0f), clampf(c.y, 0.0f, 1.0f), clampf(c.z, 0.0f, 1.0f), alpha};
}

// Draws a standard interactive row background + label.
void draw_row_shell(DrawList &list, const Fonts &fonts, const Rect &r, const char *label,
                    bool focused, Color accent, bool danger = false)
{
    if (focused)
    {
        const Color fill = danger ? Color{0.55f, 0.10f, 0.16f, 0.42f}
                                  : Color{1.0f, 1.0f, 1.0f, 0.14f};
        const Color edge = danger ? Color{1.0f, 0.35f, 0.42f, 0.85f} : accent.with_alpha(0.85f);
        list.glow(r, 12.0f, 8.0f, edge.with_alpha(0.18f));
        list.bordered_rect(r, 12.0f, fill, 1.5f, edge);
    }
    else
    {
        const Color fill = danger ? Color{0.40f, 0.08f, 0.12f, 0.18f}
                                  : Color{1.0f, 1.0f, 1.0f, 0.035f};
        list.bordered_rect(r, 12.0f, fill, 1.0f, Color{1.0f, 1.0f, 1.0f, 0.06f});
    }
    const Color ink = focused ? Color{1.0f, 1.0f, 1.0f, 1.0f}
                              : (danger ? Color{1.0f, 0.65f, 0.68f, 0.92f}
                                        : Color{0.82f, 0.84f, 0.90f, 0.92f});
    hui::ui::text(list, focused ? fonts.semibold : fonts.regular, label, r.x + 16.0f,
                  r.cy() + 7.0f, 20.0f, ink);
}

void draw_stepper_row(DrawList &list, const Fonts &fonts, const Rect &r, const char *label,
                      const char *value, bool focused, Color accent)
{
    draw_row_shell(list, fonts, r, label, focused, accent);
    const Color vcol = focused ? Color{1.0f, 1.0f, 1.0f, 1.0f} : accent.with_alpha(0.92f);
    char buf[96];
    std::snprintf(buf, sizeof(buf), focused ? "<  %s  >" : "%s", value);
    hui::ui::text(list, fonts.semibold, buf, r.x + r.w - 16.0f, r.cy() + 7.0f, 19.0f, vcol,
                  Align::right);
}

void draw_toggle_row(DrawList &list, const Fonts &fonts, const Rect &r, const char *label,
                     bool on, const char *extra, bool focused, Color accent)
{
    draw_row_shell(list, fonts, r, label, focused, accent);
    if (extra && extra[0])
    {
        hui::ui::text(list, fonts.mono, extra, r.x + r.w - 78.0f, r.cy() + 6.0f, 16.0f,
                      Color{0.68f, 0.72f, 0.82f, 0.9f}, Align::right);
    }
    const Rect pill = {r.x + r.w - 64.0f, r.cy() - 13.0f, 48.0f, 26.0f};
    list.bordered_rect(pill, 13.0f,
                       on ? accent.with_alpha(0.85f) : Color{1.0f, 1.0f, 1.0f, 0.12f}, 1.0f,
                       Color{1.0f, 1.0f, 1.0f, on ? 0.45f : 0.18f});
    const float kx = on ? (pill.x + pill.w - 13.0f) : (pill.x + 13.0f);
    list.circle(kx, pill.cy(), 9.0f, Color{1.0f, 1.0f, 1.0f, 0.98f});
}

void draw_slider_row(DrawList &list, const Fonts &fonts, const Rect &r, const char *label,
                     float norm, const char *val_text, bool focused, Color bar_color, Color accent)
{
    draw_row_shell(list, fonts, r, label, focused, accent);
    hui::ui::text(list, fonts.mono, val_text, r.x + r.w - 16.0f, r.cy() - 2.0f, 16.0f,
                  focused ? Color{1.0f, 1.0f, 1.0f, 1.0f} : Color{0.72f, 0.76f, 0.85f, 0.9f},
                  Align::right);
    const Rect track = {r.x + 16.0f, r.y + r.h - 14.0f, r.w - 32.0f, 6.0f};
    list.rounded_rect(track, 3.0f, Color{1.0f, 1.0f, 1.0f, 0.14f});
    const float t = clampf(norm, 0.0f, 1.0f);
    if (t > 0.005f)
        list.rounded_rect({track.x, track.y, track.w * t, track.h}, 3.0f, bar_color);
    if (focused)
        list.circle(track.x + track.w * t, track.cy(), 7.0f, Color{1.0f, 1.0f, 1.0f, 1.0f});
}

void draw_button_row(DrawList &list, const Fonts &fonts, const Rect &r, const char *label,
                     const char *badge, bool focused, Color accent, bool danger = false)
{
    draw_row_shell(list, fonts, r, label, focused, accent, danger);
    if (badge && badge[0])
    {
        const float bw = fonts.semibold.measure(badge, 16.0f) + 22.0f;
        const Rect pill = {r.x + r.w - bw - 14.0f, r.cy() - 14.0f, bw, 28.0f};
        list.bordered_rect(pill, 14.0f,
                           focused ? Color{1.0f, 1.0f, 1.0f, 0.22f} : Color{1.0f, 1.0f, 1.0f, 0.08f},
                           1.0f, Color{1.0f, 1.0f, 1.0f, 0.25f});
        hui::ui::text(list, fonts.semibold, badge, pill.cx(), pill.cy() + 5.5f, 16.0f,
                      Color{0.96f, 0.97f, 1.0f, 0.98f}, Align::center);
    }
}

} // namespace

int StudioUI::row_count_for_tab(MenuTab tab)
{
    switch (tab)
    {
    case MenuTab::studio:   return 12;
    case MenuTab::paint:    return 8;
    case MenuTab::stars:    return 12;
    case MenuTab::exporter: return 8;
    case MenuTab::audio:    return 7;
    default:                return 0;
    }
}

void StudioUI::adjust_row(StudioState &s, int dir, std::vector<CueEvent> &cues)
{
    if (dir == 0)
        return;
    const float fd = static_cast<float>(dir);

    if (s.active_tab == MenuTab::studio)
    {
        const bool is_cuban = (s.subject == SubjectMode::cuban);
        if (is_cuban && s.focus_row == 1)
        {
            s.chain_diamonds = static_cast<ChainDiamonds>(
                (static_cast<int>(s.chain_diamonds) + dir + kChainDiamondCount) %
                kChainDiamondCount);
            const char *cd_toast[kChainDiamondCount] = {"Chain: Plain", "Chain: Iced",
                                                        "Chain: Dancing Diamonds"};
            s.show_toast(cd_toast[static_cast<int>(s.chain_diamonds)]);
            emit(cues, Cue::select);
            return;
        }
        const int logical = (is_cuban && s.focus_row > 1) ? (s.focus_row - 1) : s.focus_row;
        switch (logical)
        {
        case 0:
            s.subject = static_cast<SubjectMode>((static_cast<int>(s.subject) + dir + kSubjectCount) %
                                                 kSubjectCount);
            s.show_toast(std::string("Subject: ") + kSubjectNames[static_cast<int>(s.subject)]);
            emit(cues, Cue::select);
            break;
        case 2:
            s.word_preset = (s.word_preset + dir + kWordPresetCount) % kWordPresetCount;
            s.word = kWordPresets[s.word_preset];
            s.text_dirty = true;
            emit(cues, Cue::slider);
            break;
        case 3:
        {
            const int custom_count = static_cast<int>(s.custom_fonts.size());
            const int total = 3 + custom_count;
            const int cur = (s.custom_font_index >= 0) ? (3 + s.custom_font_index)
                                                       : static_cast<int>(s.font_style);
            const int next = (cur + dir + total) % total;
            if (next < 3)
            {
                s.custom_font_index = -1;
                s.font_style = static_cast<FontStyle>(next);
            }
            else
            {
                s.custom_font_index = next - 3;
            }
            s.text_dirty = true;
            s.show_toast("Font: " + s.active_font_label() +
                         (s.active_font_is_system() ? " (PS5)" : ""));
            emit(cues, Cue::select);
            break;
        }
        case 5:
            s.spin_mode = static_cast<SpinMode>((static_cast<int>(s.spin_mode) + dir + 3) % 3);
            emit(cues, Cue::select);
            break;
        case 6:
            s.spin_speed = clampf(std::round((s.spin_speed + fd * 0.2f) * 10.0f) / 10.0f, -4.0f, 4.0f);
            emit(cues, Cue::slider, 0.9f + (s.spin_speed + 4.0f) * 0.04f);
            break;
        case 7:
            s.extrude_depth = clampf(s.extrude_depth + fd * 0.05f, 0.15f, 1.20f);
            s.text_dirty = true;
            emit(cues, Cue::slider);
            break;
        case 8:
            s.scale = clampf(s.scale + fd * 0.05f, 0.40f, 1.80f);
            emit(cues, Cue::slider);
            break;
        case 9:
            s.bg_mode = static_cast<BgMode>((static_cast<int>(s.bg_mode) + dir + 3) % 3);
            emit(cues, Cue::select);
            break;
        case 10:
            s.object_unlocked = !s.object_unlocked;
            s.show_toast(s.object_unlocked ? "Unlocked: Left Stick moves  \xC2\xB7  R3 centers"
                                           : "Locked: Left Stick orbits");
            emit(cues, Cue::toggle);
            break;
        default:
            break;
        }
    }
    else if (s.active_tab == MenuTab::paint)
    {
        switch (s.focus_row)
        {
        case 0:
            s.set_finish(s.finish_index + dir);
            s.show_toast(std::string("Finish: ") + kFinishes[s.finish_index].name);
            emit(cues, Cue::select);
            break;
        case 1:
            s.set_color_preset((s.color_preset < 0 ? 0 : s.color_preset) + dir);
            s.show_toast(std::string("Color: ") + kColorPresets[s.color_preset].name);
            emit(cues, Cue::select);
            break;
        case 2:
            s.roughness = clampf(s.roughness - fd * 0.04f, 0.02f, 0.96f); // right = glossier
            emit(cues, Cue::slider, 0.85f + (1.0f - s.roughness) * 0.4f);
            break;
        case 3:
            s.paint_color.x = clampf(s.paint_color.x + fd * 0.05f, 0.0f, 1.0f);
            s.color_preset = -1;
            s.rim1 = s.paint_color;
            s.lightbar_dirty = true;
            emit(cues, Cue::slider);
            break;
        case 4:
            s.paint_color.y = clampf(s.paint_color.y + fd * 0.05f, 0.0f, 1.0f);
            s.color_preset = -1;
            s.rim1 = s.paint_color;
            s.lightbar_dirty = true;
            emit(cues, Cue::slider);
            break;
        case 5:
            s.paint_color.z = clampf(s.paint_color.z + fd * 0.05f, 0.0f, 1.0f);
            s.color_preset = -1;
            s.rim1 = s.paint_color;
            s.lightbar_dirty = true;
            emit(cues, Cue::slider);
            break;
        default:
            break;
        }
    }
    else if (s.active_tab == MenuTab::stars)
    {
        switch (s.focus_row)
        {
        case 0: s.show_stars = !s.show_stars; emit(cues, Cue::toggle); break;
        case 1: s.show_rings = !s.show_rings; emit(cues, Cue::toggle); break;
        case 2: s.show_wings = !s.show_wings; emit(cues, Cue::toggle); break;
        case 3: s.show_dust = !s.show_dust; emit(cues, Cue::toggle); break;
        case 4: s.star_cursor_enabled = !s.star_cursor_enabled; emit(cues, Cue::toggle); break;
        case 5:
            s.star_size = clampf(s.star_size + fd * 0.08f, 0.25f, 2.50f);
            emit(cues, Cue::slider);
            break;
        case 6:
            s.cursor_pos.z = clampf(s.cursor_pos.z + fd * 0.10f, -1.50f, 1.50f);
            emit(cues, Cue::slider);
            break;
        default:
            break;
        }
    }
    else if (s.active_tab == MenuTab::exporter)
    {
        switch (s.focus_row)
        {
        case 0:
        {
            const int n = static_cast<int>(ExportFormat::count);
            s.export_format =
                static_cast<ExportFormat>((static_cast<int>(s.export_format) + dir + n) % n);
            s.export_res_index = 0;
            s.show_toast(std::string("Format: ") +
                         kExportFormatNames[static_cast<int>(s.export_format)]);
            emit(cues, Cue::select);
            break;
        }
        case 1:
        {
            const int rc = export_res_count(s.export_format);
            s.export_res_index = (s.export_res_index + dir + rc) % rc;
            emit(cues, Cue::select);
            break;
        }
        case 2:
        {
            const int bc = static_cast<int>(ExportBg::count);
            s.export_bg = static_cast<ExportBg>((static_cast<int>(s.export_bg) + dir + bc) % bc);
            emit(cues, Cue::select);
            break;
        }
        case 3:
            if (export_is_animated(s.export_format))
            {
                s.export_duration_index = (s.export_duration_index + dir + 3) % 3;
                emit(cues, Cue::select);
            }
            break;
        case 4:
            if (export_is_animated(s.export_format))
            {
                s.export_fps_index = (s.export_fps_index + dir + 2) % 2;
                emit(cues, Cue::select);
            }
            break;
        case 5:
        {
            const int dc = static_cast<int>(ExportDest::count);
            s.export_dest =
                static_cast<ExportDest>((static_cast<int>(s.export_dest) + dir + dc) % dc);
            emit(cues, Cue::select);
            break;
        }
        default:
            break;
        }
    }
    else if (s.active_tab == MenuTab::audio)
    {
        switch (s.focus_row)
        {
        case 0: s.bgm_muted = !s.bgm_muted; emit(cues, Cue::toggle); break;
        case 1:
            s.bgm_volume = clampf(s.bgm_volume + fd * 0.05f, 0.0f, 1.0f);
            s.bgm_muted = false;
            emit(cues, Cue::slider, 0.85f + s.bgm_volume * 0.4f);
            break;
        case 2: s.sfx_enabled = !s.sfx_enabled; emit(cues, Cue::toggle); break;
        case 3: s.haptics_enabled = !s.haptics_enabled; emit(cues, Cue::toggle); break;
        case 4: s.show_fps = !s.show_fps; emit(cues, Cue::toggle); break;
        default:
            break;
        }
    }
}

void StudioUI::activate_row(StudioState &s, std::vector<CueEvent> &cues)
{
    if (s.active_tab == MenuTab::studio)
    {
        const bool is_cuban = (s.subject == SubjectMode::cuban);
        if (is_cuban && s.focus_row == 1)
        {
            adjust_row(s, 1, cues);
            return;
        }
        const int logical = (is_cuban && s.focus_row > 1) ? (s.focus_row - 1) : s.focus_row;
        if (logical == 1)
        {
            s.request_ime = true;
            emit(cues, Cue::modal_open);
            return;
        }
        if (logical == 4)
        {
            s.request_rescan_fonts = true;
            emit(cues, Cue::select);
            return;
        }
        if (logical == 11)
        {
            s.reset_camera();
            s.show_toast("Camera & position reset");
            emit(cues, Cue::select);
            return;
        }
        adjust_row(s, 1, cues);
    }
    else if (s.active_tab == MenuTab::paint)
    {
        if (s.focus_row == 7)
        {
            s.set_finish(0);
            s.set_color_preset(0);
            s.show_toast("Reset to Silver Chrome");
            emit(cues, Cue::select);
            return;
        }
        adjust_row(s, 1, cues);
    }
    else if (s.active_tab == MenuTab::stars)
    {
        switch (s.focus_row)
        {
        case 0: case 1: case 2: case 3: case 4:
            adjust_row(s, 1, cues);
            break;
        case 7:
            s.stars.push_back({s.cursor_pos, s.star_size, s.rand01() * kTau});
            s.show_stars = true;
            s.rumble_pulse = true;
            emit(cues, Cue::place, 1.05f, 0.0f);
            break;
        case 8:
            s.add_random_stars(5);
            s.show_toast("+5 star sparkles added");
            s.rumble_pulse = true;
            emit(cues, Cue::spawn, 1.1f, 0.0f);
            break;
        case 9:
            if (!s.stars.empty())
            {
                s.stars.pop_back();
                emit(cues, Cue::undo, 0.95f, 0.0f);
            }
            else
            {
                emit(cues, Cue::error);
            }
            break;
        case 10:
            s.reset_stars();
            s.show_stars = true;
            s.show_toast("Reset to 5 default stars");
            emit(cues, Cue::select);
            break;
        case 11:
            s.stars.clear();
            s.show_toast("Cleared all stars");
            emit(cues, Cue::erase);
            break;
        default:
            break;
        }
    }
    else if (s.active_tab == MenuTab::exporter)
    {
        if (s.focus_row == 6)
        {
            s.request_export_name_ime = true;
            emit(cues, Cue::modal_open);
            return;
        }
        if (s.focus_row == 7)
        {
            s.request_export_start = true;
            emit(cues, Cue::modal_open);
            return;
        }
        adjust_row(s, 1, cues);
    }
    else if (s.active_tab == MenuTab::audio)
    {
        if (s.focus_row == 5)
        {
            s.panel_open = false;
            emit(cues, Cue::modal_close);
            return;
        }
        if (s.focus_row == 6)
        {
            s.request_quit = true;
            emit(cues, Cue::back);
            return;
        }
        adjust_row(s, 1, cues);
    }
}

void StudioUI::update(StudioState &s, const hui::InputFrame &input, float dt,
                      std::vector<CueEvent> &cues)
{
    if (s.toast_timer > 0.0f)
        s.toast_timer = std::max(0.0f, s.toast_timer - dt);

    // While an export is running, lock controls except Circle to cancel cleanly.
    if (s.export_active)
    {
        if (input.is_pressed(Action::back))
        {
            s.request_export_cancel = true;
            emit(cues, Cue::back);
        }
        return;
    }

    s.elapsed += dt;
    s.spin_y += dt * s.spin_speed;
    if (s.spin_mode == SpinMode::tumble)
    {
        s.spin_x += dt * s.spin_speed * 0.50f;
        s.spin_z += dt * s.spin_speed * 0.25f;
    }
    s.wheel_angle += dt * s.spin_speed * 1.6f;

    // Toggle sidebar with Triangle or Options
    if (input.is_pressed(Action::north) || input.is_pressed(Action::menu))
    {
        if (s.zen_mode)
        {
            s.zen_mode = false;
            s.panel_open = true;
        }
        else
        {
            s.panel_open = !s.panel_open;
        }
        emit(cues, s.panel_open ? Cue::open : Cue::modal_close);
    }

    // Touchpad toggles pure Zen mode (zero HUD for clean screenshots/capture card)
    if (input.is_pressed(Action::touch))
    {
        s.zen_mode = !s.zen_mode;
        if (s.zen_mode)
            s.panel_open = false;
        emit(cues, Cue::toggle);
    }

    // L3 toggles free X/Y canvas placement; R3 recenters only while unlocked
    if (input.is_pressed(Action::l3))
    {
        s.object_unlocked = !s.object_unlocked;
        s.show_toast(s.object_unlocked ? "Unlocked: Left Stick moves  \xC2\xB7  R3 centers"
                                       : "Locked: Left Stick orbits");
        emit(cues, Cue::toggle);
    }
    if (s.object_unlocked && input.is_pressed(Action::r3))
    {
        s.object_offset = {0.0f, 0.0f};
        s.show_toast("Position centered");
        emit(cues, Cue::select);
    }

    // Smooth panel slide animation
    const float target_anim = (s.panel_open && !s.zen_mode) ? 1.0f : 0.0f;
    s.panel_anim = lerpf(s.panel_anim, target_anim, clampf(dt * 12.0f, 0.0f, 1.0f));

    // Left Stick: move freely on canvas when unlocked, otherwise orbit camera
    if (s.object_unlocked)
    {
        const float move_scale = s.cam_distance / 8.8f;
        const float max_y = std::max(3.2f, s.cam_distance * 0.38f);
        const float max_x = std::max(5.8f, max_y * 1.78f);
        s.object_offset.x =
            clampf(s.object_offset.x + input.stick_x * dt * 4.4f * move_scale, -max_x, max_x);
        s.object_offset.y =
            clampf(s.object_offset.y - input.stick_y * dt * 4.0f * move_scale, -max_y, max_y);
    }
    else
    {
        s.orbit.y += input.stick_x * dt * 1.9f;
        s.orbit.x = clampf(s.orbit.x + input.stick_y * dt * 1.35f, -0.85f, 0.85f);
    }

    s.cursor_pos.x = clampf(s.cursor_pos.x + input.stick2_x * dt * 3.8f, -5.0f, 5.0f);
    s.cursor_pos.y = clampf(s.cursor_pos.y - input.stick2_y * dt * 2.9f, -3.0f, 3.0f);

    s.cam_distance = clampf(s.cam_distance + (input.trigger_l - input.trigger_r) * dt * 4.2f, 3.4f, 13.5f);

    if (s.panel_open && !s.zen_mode)
    {
        // Switch tabs with L1 / R1
        constexpr int kTabs = static_cast<int>(MenuTab::count);
        if (input.is_pressed(Action::page_next))
        {
            s.active_tab = static_cast<MenuTab>((static_cast<int>(s.active_tab) + 1) % kTabs);
            s.focus_row = 0;
            emit(cues, Cue::tab, 1.05f);
        }
        if (input.is_pressed(Action::page_prev))
        {
            s.active_tab =
                static_cast<MenuTab>((static_cast<int>(s.active_tab) + kTabs - 1) % kTabs);
            s.focus_row = 0;
            emit(cues, Cue::tab, 0.95f);
        }

        // D-pad navigates & adjusts panel (keep Left Stick free to orbit 3D model smoothly!)
        if (!input.nav_from_stick)
        {
            const int rows = (s.active_tab == MenuTab::studio && s.subject == SubjectMode::cuban)
                                 ? 13
                                 : row_count_for_tab(s.active_tab);
            if (s.focus_row >= rows)
                s.focus_row = rows - 1;
            if (input.nav == Direction::down)
            {
                s.focus_row = (s.focus_row + 1) % rows;
                emit(cues, Cue::focus, 1.02f - static_cast<float>(s.focus_row) * 0.015f);
            }
            else if (input.nav == Direction::up)
            {
                s.focus_row = (s.focus_row - 1 + rows) % rows;
                emit(cues, Cue::focus, 1.02f - static_cast<float>(s.focus_row) * 0.015f);
            }
            else if (input.nav == Direction::right)
            {
                adjust_row(s, 1, cues);
            }
            else if (input.nav == Direction::left)
            {
                adjust_row(s, -1, cues);
            }
        }

        if (input.is_pressed(Action::confirm))
            activate_row(s, cues);
        if (input.is_pressed(Action::back))
        {
            s.panel_open = false;
            emit(cues, Cue::modal_close);
        }
    }
    else
    {
        // Clean View / Zen Mode direct creative studio controls
        if (input.is_pressed(Action::page_next))
        {
            s.set_finish(s.finish_index + 1);
            s.show_toast(std::string("Finish: ") + kFinishes[s.finish_index].name);
            emit(cues, Cue::tab, 1.06f, 0.0f);
        }
        if (input.is_pressed(Action::page_prev))
        {
            s.set_finish(s.finish_index - 1);
            s.show_toast(std::string("Finish: ") + kFinishes[s.finish_index].name);
            emit(cues, Cue::tab, 0.94f, 0.0f);
        }
        if (!input.nav_from_stick && !input.nav_repeat)
        {
            if (input.nav == Direction::right)
            {
                s.set_color_preset((s.color_preset < 0 ? 0 : s.color_preset) + 1);
                s.show_toast(std::string("Color: ") + kColorPresets[s.color_preset].name);
                emit(cues, Cue::select, 1.0f, 0.0f);
            }
            else if (input.nav == Direction::left)
            {
                s.set_color_preset((s.color_preset < 0 ? 0 : s.color_preset) - 1);
                s.show_toast(std::string("Color: ") + kColorPresets[s.color_preset].name);
                emit(cues, Cue::select, 1.0f, 0.0f);
            }
            else if (input.nav == Direction::up)
            {
                s.subject = static_cast<SubjectMode>((static_cast<int>(s.subject) + 1) % kSubjectCount);
                s.show_toast(std::string("Subject: ") + kSubjectNames[static_cast<int>(s.subject)]);
                emit(cues, Cue::select, 1.0f, 0.0f);
            }
            else if (input.nav == Direction::down)
            {
                s.word_preset = (s.word_preset + 1) % kWordPresetCount;
                s.word = kWordPresets[s.word_preset];
                s.text_dirty = true;
                s.show_toast("Word: " + s.word);
                emit(cues, Cue::select, 1.0f, 0.0f);
            }
        }
        // Cross drops a 3D 4-point star sparkle right at the cursor (unlimited!)
        if (input.is_pressed(Action::confirm))
        {
            s.stars.push_back({s.cursor_pos, s.star_size, s.rand01() * kTau});
            s.show_stars = true;
            s.rumble_pulse = true;
            emit(cues, Cue::place, 0.96f + s.rand01() * 0.14f, clampf(s.cursor_pos.x * 0.18f, -0.8f, 0.8f));
        }
        // Square removes last star
        if (input.is_pressed(Action::west) && !s.stars.empty())
        {
            s.stars.pop_back();
            emit(cues, Cue::undo, 0.92f, 0.0f);
        }
        // Circle adds a +5 burst
        if (input.is_pressed(Action::back))
        {
            s.add_random_stars(5);
            s.rumble_pulse = true;
            s.show_toast("+5 star sparkles");
            emit(cues, Cue::spawn, 1.12f, 0.0f);
        }
    }
}

void StudioUI::draw(DrawList &list, const StudioState &s, const Fonts &fonts,
                    std::uint32_t glass_texture, std::uint32_t icon_texture) const
{
    const Color accent = accent_from_state(s);

    if (s.zen_mode && !s.export_active)
        return;

    if (!s.zen_mode)
    {

    // ---------------------------------------------------------------------
    // 1. Top-Left Brand & Status Pill
    // ---------------------------------------------------------------------
    {
        char meta[160];
        std::snprintf(meta, sizeof(meta), "%s  \xC2\xB7  %s  \xC2\xB7  %zu stars%s",
                      kSubjectNames[static_cast<int>(s.subject)],
                      kFinishes[s.finish_index].name, s.stars.size(),
                      s.object_unlocked ? "  \xC2\xB7  Unlocked" : "");
        char fps_buf[24];
        std::snprintf(fps_buf, sizeof(fps_buf), "%.0f FPS", s.fps);

        const float brand_w = fonts.display.measure("GRAPHIX", 22.0f, 4.5f);
        const float meta_w = fonts.regular.measure(meta, 18.0f);
        const float fps_w = s.show_fps ? (fonts.mono.measure(fps_buf, 17.0f) + 34.0f) : 0.0f;
        const float pill_w = 24.0f + (icon_texture ? 44.0f : 0.0f) + brand_w + 28.0f + meta_w + fps_w + 22.0f;
        const Rect pill = {44.0f, 36.0f, pill_w, 58.0f};

        list.shadow(pill, 29.0f, 22.0f, Color{0.0f, 0.0f, 0.0f, 0.45f});
        list.glass(glass_texture, pill, 29.0f, Color{0.06f, 0.07f, 0.11f, 0.68f});
        list.bordered_rect(pill, 29.0f, Color{0.04f, 0.05f, 0.08f, 0.30f}, 1.5f,
                           s.object_unlocked ? accent.with_alpha(0.65f)
                                             : Color{1.0f, 1.0f, 1.0f, 0.18f});

        float cx = pill.x + 20.0f;
        if (icon_texture != 0)
        {
            list.image(icon_texture, {cx, pill.cy() - 16.0f, 32.0f, 32.0f}, hui::gfx::kFullUv,
                       Color{1, 1, 1, 1}, 8.0f);
            cx += 44.0f;
        }
        hui::ui::text(list, fonts.display, "GRAPHIX", cx, pill.cy() + 7.5f, 22.0f,
                      Color{1.0f, 1.0f, 1.0f, 0.98f}, Align::left, 4.5f);
        cx += brand_w + 14.0f;
        list.rounded_rect({cx, pill.cy() - 12.0f, 1.5f, 24.0f}, 1.0f, Color{1, 1, 1, 0.18f});
        cx += 14.0f;
        hui::ui::text(list, fonts.regular, meta, cx, pill.cy() + 6.5f, 18.0f,
                      Color{0.80f, 0.83f, 0.90f, 0.92f});
        if (s.show_fps)
        {
            cx += meta_w + 14.0f;
            list.rounded_rect({cx, pill.cy() - 12.0f, 1.5f, 24.0f}, 1.0f, Color{1, 1, 1, 0.18f});
            cx += 14.0f;
            hui::ui::text(list, fonts.mono, fps_buf, cx, pill.cy() + 6.0f, 17.0f,
                          accent.with_alpha(0.95f));
        }
    }

    // ---------------------------------------------------------------------
    // 2. Top-Center Toast Notification
    // ---------------------------------------------------------------------
    if (s.toast_timer > 0.0f && !s.toast_text.empty())
    {
        const float alpha = clampf(s.toast_timer * 2.5f, 0.0f, 1.0f);
        const float tw = fonts.semibold.measure(s.toast_text, 20.0f) + 52.0f;
        const Rect tr = {960.0f - tw * 0.5f, 112.0f, tw, 46.0f};
        list.push_opacity(alpha);
        list.shadow(tr, 23.0f, 18.0f, Color{0, 0, 0, 0.5f});
        list.glass(glass_texture, tr, 23.0f, Color{0.08f, 0.09f, 0.15f, 0.80f});
        list.bordered_rect(tr, 23.0f, Color{0.05f, 0.06f, 0.10f, 0.35f}, 1.5f,
                           accent.with_alpha(0.75f));
        hui::ui::text(list, fonts.semibold, s.toast_text, tr.cx(), tr.cy() + 7.0f, 20.0f,
                      Color{1, 1, 1, 1}, Align::center);
        list.pop_opacity();
    }

    // ---------------------------------------------------------------------
    // 3. Right-Side Frosted Glass Studio Panel
    // ---------------------------------------------------------------------
    if (s.panel_anim > 0.01f)
    {
        const float slide_x = (1.0f - s.panel_anim) * 580.0f;
        const Rect panel = {1356.0f + slide_x, 36.0f, 520.0f, 906.0f};

        list.push_opacity(clampf(s.panel_anim * 1.15f, 0.0f, 1.0f));
        list.shadow(panel, 28.0f, 36.0f, Color{0.0f, 0.0f, 0.0f, 0.60f});
        list.glass(glass_texture, panel, 28.0f, Color{0.06f, 0.07f, 0.11f, 0.78f});
        list.bordered_rect(panel, 28.0f, Color{0.03f, 0.04f, 0.07f, 0.42f}, 1.5f,
                           Color{1.0f, 1.0f, 1.0f, 0.18f});

        // Header line
        hui::ui::text(list, fonts.display, "STUDIO", panel.x + 26.0f, panel.y + 42.0f,
                      20.0f, Color{1, 1, 1, 0.96f}, Align::left, 4.0f);
        hui::ui::text(list, fonts.mono, "PPSA99420 \xC2\xB7 GL4.6", panel.x + panel.w - 26.0f,
                      panel.y + 41.0f, 15.0f, Color{0.62f, 0.66f, 0.76f, 0.85f}, Align::right);

        // 5-Tab Bar (STUDIO | PAINT | STARS | EXPORT | AUDIO)
        const Rect tab_bar = {panel.x + 20.0f, panel.y + 62.0f, panel.w - 40.0f, 44.0f};
        list.bordered_rect(tab_bar, 14.0f, Color{0.0f, 0.0f, 0.0f, 0.35f}, 1.0f,
                           Color{1.0f, 1.0f, 1.0f, 0.10f});
        constexpr int kTabs = static_cast<int>(MenuTab::count);
        const float tab_w = (tab_bar.w - 8.0f) / static_cast<float>(kTabs);
        for (int i = 0; i < kTabs; ++i)
        {
            const bool active = (static_cast<int>(s.active_tab) == i);
            const Rect tr = {tab_bar.x + 4.0f + tab_w * static_cast<float>(i), tab_bar.y + 4.0f,
                             tab_w, tab_bar.h - 8.0f};
            if (active)
            {
                list.rounded_rect(tr, 10.0f, Color{1.0f, 1.0f, 1.0f, 0.96f});
                hui::ui::text(list, fonts.semibold, kTabNames[i], tr.cx(), tr.cy() + 5.0f, 14.5f,
                              Color{0.04f, 0.04f, 0.07f, 1.0f}, Align::center, 0.7f);
            }
            else
            {
                hui::ui::text(list, fonts.semibold, kTabNames[i], tr.cx(), tr.cy() + 5.0f, 14.5f,
                              Color{0.72f, 0.75f, 0.84f, 0.88f}, Align::center, 0.7f);
            }
        }

        const float rx = panel.x + 22.0f;
        const float rw = panel.w - 44.0f;
        float ry = tab_bar.y + tab_bar.h + 18.0f;
        char buf[64];

        if (s.active_tab == MenuTab::studio)
        {
            const bool is_cuban = (s.subject == SubjectMode::cuban);
            const float rh = is_cuban ? 48.0f : 52.0f;
            const float gap = is_cuban ? 6.0f : 7.0f;
            const int rows = is_cuban ? 13 : 12;
            const int frow = std::clamp(s.focus_row, 0, rows - 1);
            int ri = 0;
            bool foc = false;
            auto next_row = [&]() -> Rect {
                foc = (frow == ri++);
                const Rect r = {rx, ry, rw, rh};
                ry += rh + gap;
                return r;
            };
            Rect rr = next_row();
            draw_stepper_row(list, fonts, rr, "3D Subject",
                             kSubjectNames[static_cast<int>(s.subject)], foc, accent);
            if (is_cuban)
            {
                rr = next_row();
                draw_stepper_row(list, fonts, rr, "Chain Diamonds",
                                 kChainDiamondNames[static_cast<int>(s.chain_diamonds)], foc,
                                 accent);
            }
            rr = next_row();
            draw_button_row(list, fonts, rr, "Custom Word",
                            s.word.empty() ? "Type..." : s.word.c_str(), foc, accent);
            rr = next_row();
            draw_stepper_row(list, fonts, rr, "Word Preset", kWordPresets[s.word_preset], foc,
                             accent);
            const std::string font_lbl = s.active_font_label();
            const char *font_row_title = "Font Style";
            if (s.custom_font_index >= 0)
                font_row_title = s.active_font_is_system() ? "System Font" : "Custom Font";
            rr = next_row();
            draw_stepper_row(list, fonts, rr, font_row_title, font_lbl.c_str(), foc, accent);
            std::size_t n_custom = 0, n_sys = 0;
            for (const auto &cf : s.custom_fonts)
                ++(cf.is_system ? n_sys : n_custom);
            char fbadge[32];
            if (n_custom > 0 && n_sys > 0)
                std::snprintf(fbadge, sizeof(fbadge), "%zu + %zu sys", n_custom, n_sys);
            else if (n_sys > 0)
                std::snprintf(fbadge, sizeof(fbadge), "%zu sys", n_sys);
            else if (n_custom > 0)
                std::snprintf(fbadge, sizeof(fbadge), "%zu loaded", n_custom);
            else
                std::snprintf(fbadge, sizeof(fbadge), "Rescan");
            rr = next_row();
            draw_button_row(list, fonts, rr, "Import .TTF / .OTF", fbadge, foc, accent);
            rr = next_row();
            draw_stepper_row(list, fonts, rr, "Spin Axis",
                             kSpinModeNames[static_cast<int>(s.spin_mode)], foc, accent);
            std::snprintf(buf, sizeof(buf), "%.1fx", s.spin_speed);
            rr = next_row();
            draw_slider_row(list, fonts, rr, "Spin Speed", (s.spin_speed + 4.0f) / 8.0f, buf, foc,
                            accent, accent);
            std::snprintf(buf, sizeof(buf), "%.2f", s.extrude_depth);
            rr = next_row();
            draw_slider_row(list, fonts, rr, "3D Depth", (s.extrude_depth - 0.15f) / 1.05f, buf,
                            foc, accent, accent);
            std::snprintf(buf, sizeof(buf), "%.2fx", s.scale);
            rr = next_row();
            draw_slider_row(list, fonts, rr, "Scale", (s.scale - 0.40f) / 1.40f, buf, foc, accent,
                            accent);
            rr = next_row();
            draw_stepper_row(list, fonts, rr, "Background",
                             kBgModeNames[static_cast<int>(s.bg_mode)], foc, accent);
            rr = next_row();
            draw_toggle_row(list, fonts, rr, "Unlock Position", s.object_unlocked,
                            s.object_unlocked ? "L3 \xC2\xB7 Free" : "L3", foc, accent);
            rr = next_row();
            draw_button_row(list, fonts, rr, "Reset Camera & Pos", "Reset", foc, accent);
        }
        else if (s.active_tab == MenuTab::paint)
        {
            constexpr float rh = 58.0f;
            constexpr float gap = 10.0f;
            auto row = [&]() -> Rect {
                const Rect r = {rx, ry, rw, rh};
                ry += rh + gap;
                return r;
            };
            draw_stepper_row(list, fonts, row(), "Paint Finish", kFinishes[s.finish_index].name,
                             s.focus_row == 0, accent);

            // Live 3x4 visual chip grid of all 12 automotive paint finishes
            constexpr int cols = 3;
            const float cw = (rw - 12.0f) / 3.0f;
            const float ch = 30.0f;
            for (int i = 0; i < kFinishCount; ++i)
            {
                const int c = i % cols;
                const int r = i / cols;
                const Rect chip = {rx + c * (cw + 6.0f), ry + r * (ch + 6.0f), cw, ch};
                const bool sel = (i == s.finish_index);
                list.bordered_rect(chip, 8.0f,
                                   sel ? accent.with_alpha(0.32f) : Color{1, 1, 1, 0.04f},
                                   sel ? 1.5f : 1.0f,
                                   sel ? Color{1, 1, 1, 0.90f} : Color{1, 1, 1, 0.08f});
                hui::ui::text(list, sel ? fonts.semibold : fonts.regular, kFinishes[i].name,
                              chip.cx(), chip.cy() + 4.5f, 13.5f,
                              sel ? Color{1, 1, 1, 1} : Color{0.72f, 0.75f, 0.84f, 0.86f},
                              Align::center);
            }
            ry += 4 * (ch + 6.0f) + 6.0f;

            draw_stepper_row(list, fonts, row(), "Color Preset",
                             s.color_preset >= 0 ? kColorPresets[s.color_preset].name : "Custom RGB",
                             s.focus_row == 1, accent);

            // Evenly spaced circular color swatch dots (12 presets)
            const float pad_x = 18.0f;
            const float sw_step = (rw - pad_x * 2.0f) /
                                  static_cast<float>(std::max(kColorPresetCount - 1, 1));
            for (int i = 0; i < kColorPresetCount; ++i)
            {
                const float sx = rx + pad_x + static_cast<float>(i) * sw_step;
                const float sy = ry + 14.0f;
                if (i == s.color_preset)
                    list.ring(sx, sy, 13.5f, 2.0f, Color{1, 1, 1, 0.95f});
                list.circle(sx, sy, 10.0f, Color::rgb(kColorPresets[i].hex));
            }
            ry += 38.0f;

            const float polish = 1.0f - s.roughness;
            std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::round(polish * 100.0f)));
            draw_slider_row(list, fonts, row(), "Polish / Gloss", polish, buf, s.focus_row == 2,
                            accent, accent);
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::round(s.paint_color.x * 255.0f)));
            draw_slider_row(list, fonts, row(), "Custom Red", s.paint_color.x, buf, s.focus_row == 3,
                            Color{0.96f, 0.25f, 0.35f, 1.0f}, accent);
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::round(s.paint_color.y * 255.0f)));
            draw_slider_row(list, fonts, row(), "Custom Green", s.paint_color.y, buf, s.focus_row == 4,
                            Color{0.25f, 0.92f, 0.50f, 1.0f}, accent);
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::round(s.paint_color.z * 255.0f)));
            draw_slider_row(list, fonts, row(), "Custom Blue", s.paint_color.z, buf, s.focus_row == 5,
                            Color{0.28f, 0.65f, 1.00f, 1.0f}, accent);

            const Rect sw_row = row();
            std::snprintf(buf, sizeof(buf), "#%02X%02X%02X",
                          static_cast<int>(std::round(s.paint_color.x * 255.0f)),
                          static_cast<int>(std::round(s.paint_color.y * 255.0f)),
                          static_cast<int>(std::round(s.paint_color.z * 255.0f)));
            draw_row_shell(list, fonts, sw_row, "Active Paint + Light Bar", s.focus_row == 6, accent);
            list.circle(sw_row.x + sw_row.w - 118.0f, sw_row.cy(), 11.0f, rgb_color(s.paint_color));
            list.ring(sw_row.x + sw_row.w - 118.0f, sw_row.cy(), 12.0f, 1.2f, Color{1, 1, 1, 0.5f});
            hui::ui::text(list, fonts.mono, buf, sw_row.x + sw_row.w - 16.0f, sw_row.cy() + 6.0f,
                          17.0f, Color{0.92f, 0.94f, 1.0f, 0.95f}, Align::right);

            draw_button_row(list, fonts, row(), "Reset Silver Chrome", "Default", s.focus_row == 7,
                            accent);
        }
        else if (s.active_tab == MenuTab::stars)
        {
            constexpr float rh = 52.0f;
            constexpr float gap = 7.0f;
            auto row = [&]() -> Rect {
                const Rect r = {rx, ry, rw, rh};
                ry += rh + gap;
                return r;
            };
            std::snprintf(buf, sizeof(buf), "%zu placed", s.stars.size());
            draw_toggle_row(list, fonts, row(), "4-Point Star Sparkles", s.show_stars, buf,
                            s.focus_row == 0, accent);
            draw_toggle_row(list, fonts, row(), "Orbital Swoosh Rings", s.show_rings, nullptr,
                            s.focus_row == 1, accent);
            draw_toggle_row(list, fonts, row(), "Cybersigilism Wings", s.show_wings, nullptr,
                            s.focus_row == 2, accent);
            draw_toggle_row(list, fonts, row(), "Ambient Starfield Dust", s.show_dust, nullptr,
                            s.focus_row == 3, accent);
            draw_toggle_row(list, fonts, row(), "3D Placement Cursor", s.star_cursor_enabled, nullptr,
                            s.focus_row == 4, accent);
            std::snprintf(buf, sizeof(buf), "%.2fx", s.star_size);
            draw_slider_row(list, fonts, row(), "Star Size", (s.star_size - 0.25f) / 2.25f, buf,
                            s.focus_row == 5, accent, accent);
            std::snprintf(buf, sizeof(buf), "%+.2f", s.cursor_pos.z);
            draw_slider_row(list, fonts, row(), "Cursor Depth (Z)", (s.cursor_pos.z + 1.50f) / 3.0f,
                            buf, s.focus_row == 6, accent, accent);
            draw_button_row(list, fonts, row(), "Drop Star at Cursor", "+1", s.focus_row == 7, accent);
            draw_button_row(list, fonts, row(), "Random Star Burst", "+5", s.focus_row == 8, accent);
            draw_button_row(list, fonts, row(), "Undo Last Star", "Undo", s.focus_row == 9, accent);
            draw_button_row(list, fonts, row(), "Restore Default Stars", "Reset 5", s.focus_row == 10,
                            accent);
            draw_button_row(list, fonts, row(), "Clear All Stars", "Clear", s.focus_row == 11,
                            accent, true);
        }
        else if (s.active_tab == MenuTab::exporter)
        {
            constexpr float rh = 54.0f;
            constexpr float gap = 8.0f;
            auto row = [&]() -> Rect {
                const Rect r = {rx, ry, rw, rh};
                ry += rh + gap;
                return r;
            };
            const int fi = static_cast<int>(s.export_format);
            const bool anim = export_is_animated(s.export_format);
            draw_stepper_row(list, fonts, row(), "Format", kExportFormatNames[fi],
                             s.focus_row == 0, accent);

            // 6-format visual chip strip
            static constexpr const char *kShortFmt[6] = {"PNG", "JPG", "BMP", "TGA", "GIF", "MP4"};
            const float cw = (rw - 25.0f) / 6.0f;
            for (int i = 0; i < 6; ++i)
            {
                const Rect chip = {rx + i * (cw + 5.0f), ry, cw, 30.0f};
                const bool sel = (i == fi);
                list.bordered_rect(chip, 8.0f,
                                   sel ? accent.with_alpha(0.36f) : Color{1, 1, 1, 0.04f},
                                   sel ? 1.5f : 1.0f,
                                   sel ? Color{1, 1, 1, 0.92f} : Color{1, 1, 1, 0.08f});
                hui::ui::text(list, sel ? fonts.semibold : fonts.regular, kShortFmt[i], chip.cx(),
                              chip.cy() + 4.5f, 14.0f,
                              sel ? Color{1, 1, 1, 1} : Color{0.72f, 0.75f, 0.84f, 0.86f},
                              Align::center);
            }
            ry += 38.0f;

            const ExportResDef res = export_res_def(s.export_format, s.export_res_index);
            std::snprintf(buf, sizeof(buf), "%s", res.label);
            draw_stepper_row(list, fonts, row(), "Resolution", buf, s.focus_row == 1, accent);

            const char *bg_lbl = kExportBgNames[static_cast<int>(s.export_bg)];
            std::string bg_val = bg_lbl;
            if (s.export_bg == ExportBg::transparent && !export_supports_alpha(s.export_format))
                bg_val = "OLED (no alpha)";
            draw_stepper_row(list, fonts, row(), "Background", bg_val.c_str(), s.focus_row == 2,
                             accent);

            if (anim)
                std::snprintf(buf, sizeof(buf), "%ds (360\xC2\xB0)",
                              kExportDurations[s.export_duration_index]);
            else
                std::snprintf(buf, sizeof(buf), "Still frame");
            draw_stepper_row(list, fonts, row(), "Loop Duration", buf, s.focus_row == 3, accent);

            if (anim)
                std::snprintf(buf, sizeof(buf), "%d fps",
                              export_fps_value(s.export_format, s.export_fps_index));
            else
                std::snprintf(buf, sizeof(buf), "1 frame");
            draw_stepper_row(list, fonts, row(), "Frame Rate", buf, s.focus_row == 4, accent);

            std::string dest_lbl = kExportDestNames[static_cast<int>(s.export_dest)];
            if (s.export_dest == ExportDest::usb && !s.usb_available)
                dest_lbl = "USB (none)";
            else if (s.export_dest == ExportDest::liveshell && !s.storage_elevated)
                dest_lbl = "LiveShell (locked)";
            draw_stepper_row(list, fonts, row(), "Save To", dest_lbl.c_str(), s.focus_row == 5,
                             accent);

            std::string fn_badge = s.export_filename.empty() ? "Auto" : s.export_filename;
            if (fn_badge.size() > 16)
                fn_badge = fn_badge.substr(0, 15) + "...";
            draw_button_row(list, fonts, row(), "Filename", fn_badge.c_str(), s.focus_row == 6,
                            accent);

            std::snprintf(buf, sizeof(buf), "%s %s", anim ? "Render" : "Save", kShortFmt[fi]);
            draw_button_row(list, fonts, row(), "Export Clean Frame / Loop", buf, s.focus_row == 7,
                            accent);

            // Compact destination & status card
            const Rect info = {rx, ry + 6.0f, rw, 158.0f};
            list.bordered_rect(info, 16.0f, Color{1, 1, 1, 0.03f}, 1.0f, Color{1, 1, 1, 0.08f});
            std::string dest_path = s.export_dest_path();
            if (dest_path.size() > 38)
                dest_path = dest_path.substr(0, 37) + "...";
            hui::ui::text(list, fonts.mono, dest_path.c_str(), info.x + 16.0f, info.y + 30.0f,
                          14.5f, Color{0.96f, 0.97f, 1.0f, 0.94f});

            std::snprintf(buf, sizeof(buf), "Storage: %s (%s)",
                          s.storage_elevated ? "Unlocked" : "Sandbox", s.storage_route.c_str());
            hui::ui::text(list, fonts.regular, buf, info.x + 16.0f, info.y + 56.0f, 15.0f,
                          s.storage_elevated ? Color{0.48f, 0.94f, 0.66f, 0.95f}
                                             : Color{1.0f, 0.78f, 0.42f, 0.95f});

            std::string fhint = "Fonts: " + s.default_fonts_dir;
            if (fhint.size() > 42)
                fhint = fhint.substr(0, 41) + "...";
            hui::ui::text(list, fonts.mono, fhint.c_str(), info.x + 16.0f, info.y + 82.0f, 13.5f,
                          Color{0.68f, 0.72f, 0.82f, 0.88f});
            hui::ui::text(list, fonts.regular,
                          "HUD is hidden automatically during export.", info.x + 16.0f,
                          info.y + 106.0f, 14.0f, Color{0.64f, 0.68f, 0.78f, 0.82f});

            if (!s.last_export_error.empty())
            {
                std::string em = s.last_export_error;
                if (em.size() > 54) em.resize(54);
                hui::ui::text(list, fonts.semibold, em.c_str(), info.x + 16.0f, info.y + 136.0f,
                              13.5f, Color{1.0f, 0.48f, 0.52f, 0.96f});
            }
            else if (!s.export_status_text.empty())
            {
                std::string sm = s.export_status_text;
                if (sm.size() > 54) sm.resize(54);
                hui::ui::text(list, fonts.semibold, sm.c_str(), info.x + 16.0f, info.y + 136.0f,
                              13.5f, accent.with_alpha(0.95f));
            }
            else
            {
                hui::ui::text(list, fonts.regular,
                              "PNG/TGA support true Transparent alpha.", info.x + 16.0f,
                              info.y + 136.0f, 14.0f, Color{0.68f, 0.72f, 0.82f, 0.82f});
            }
        }
        else if (s.active_tab == MenuTab::audio)
        {
            constexpr float rh = 62.0f;
            constexpr float gap = 12.0f;
            auto row = [&]() -> Rect {
                const Rect r = {rx, ry, rw, rh};
                ry += rh + gap;
                return r;
            };
            const char *bgm_lbl = !s.bgm_available ? "No track" : (s.bgm_muted ? "Muted" : "Looping");
            draw_toggle_row(list, fonts, row(), "Background Music", !s.bgm_muted && s.bgm_available,
                            bgm_lbl, s.focus_row == 0, accent);
            std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(std::round(s.bgm_volume * 100.0f)));
            draw_slider_row(list, fonts, row(), "BGM Volume", s.bgm_volume, buf, s.focus_row == 1,
                            accent, accent);
            draw_toggle_row(list, fonts, row(), "UI Sound Effects", s.sfx_enabled, nullptr,
                            s.focus_row == 2, accent);
            draw_toggle_row(list, fonts, row(), "DualSense Haptics", s.haptics_enabled, nullptr,
                            s.focus_row == 3, accent);
            draw_toggle_row(list, fonts, row(), "Show FPS Counter", s.show_fps, nullptr,
                            s.focus_row == 4, accent);
            draw_button_row(list, fonts, row(), "Enter Clean Studio View", "Hide HUD",
                            s.focus_row == 5, accent);
            draw_button_row(list, fonts, row(), "Exit GRAPHIX", "Close App", s.focus_row == 6,
                            accent, true);

            // Footer summary card
            const Rect info = {rx, ry + 16.0f, rw, 154.0f};
            list.bordered_rect(info, 16.0f, Color{1, 1, 1, 0.03f}, 1.0f, Color{1, 1, 1, 0.08f});
            hui::ui::text(list, fonts.semibold, "GRAPHIX  v2.1  (Native PS5)", info.x + 18.0f,
                          info.y + 34.0f, 18.0f, Color{1, 1, 1, 0.94f});
            hui::ui::text(list, fonts.regular, "OpenGL 4.6 Core \xC2\xB7 GLSL 4.60 \xC2\xB7 No WebView",
                          info.x + 18.0f, info.y + 62.0f, 16.0f, accent.with_alpha(0.92f));
            hui::ui::text(list, fonts.regular, "Built on ps5-native-app-boilerplate & ps5-opengl.",
                          info.x + 18.0f, info.y + 92.0f, 15.5f, Color{0.70f, 0.74f, 0.82f, 0.88f});
            hui::ui::text(list, fonts.mono, "github.com/br8nfroze/ps5-graphix",
                          info.x + 18.0f, info.y + 124.0f, 15.0f, Color{0.62f, 0.66f, 0.78f, 0.85f});
        }

        // Bottom tip inside panel
        hui::ui::text(list, fonts.regular,
                      s.object_unlocked ? "L3: Lock  |  Left Stick: Move  |  R3: Center"
                                        : "L3: Unlock  |  Triangle: Clean View  |  RS + X: Stars",
                      panel.cx(), panel.y + panel.h - 22.0f, 15.0f,
                      Color{0.64f, 0.68f, 0.78f, 0.82f}, Align::center);
        list.pop_opacity();
    }

    // ---------------------------------------------------------------------
    // 4. Bottom Frosted Glass DualSense Hint Bar
    // ---------------------------------------------------------------------
    {
        const char *ls_label = s.object_unlocked ? "Move / L3" : "Orbit / L3";
        const Hint panel_hints[] = {
            {Button::dpad, "Navigate"},
            {Button::l1, "Tab", Button::r1},
            {Button::cross, "Select"},
            {Button::left_stick, ls_label},
            {Button::l2, "Zoom", Button::r2},
            {Button::triangle, "Hide Panel"},
            {Button::touchpad, "Zen Mode"},
        };
        const Hint clean_hints[] = {
            {Button::left_stick, ls_label},
            {Button::right_stick, "Aim Star"},
            {Button::cross, "Place Star"},
            {Button::square, "Undo"},
            {Button::circle, "+5 Burst"},
            {Button::l1, "Finish", Button::r1},
            {Button::dpad, "Color / Subject"},
            {Button::triangle, "Panel"},
        };
        const Hint *hints = s.panel_open ? panel_hints : clean_hints;
        const int count = s.panel_open ? 7 : 8;

        HintLayout hl;
        hl.size = 30.0f;
        hl.text_size = 19.0f;
        hl.cy = 1018.0f;
        hl.item_gap = 28.0f;
        hl.font = &fonts.regular;

        const float hw = hui::ui::measure_hints(fonts, hints, count, hl);
        const Rect bar = {960.0f - (hw + 56.0f) * 0.5f, 990.0f, hw + 56.0f, 56.0f};
        list.shadow(bar, 28.0f, 18.0f, Color{0, 0, 0, 0.45f});
        list.glass(glass_texture, bar, 28.0f, Color{0.06f, 0.07f, 0.11f, 0.68f});
        list.bordered_rect(bar, 28.0f, Color{0.03f, 0.04f, 0.07f, 0.28f}, 1.2f,
                           Color{1, 1, 1, 0.16f});
        const GlyphStyle gs = GlyphStyle::dark();
        hui::ui::draw_hints(list, fonts, gs, hints, count, bar.x + 28.0f, false, hl);
    }
    } // end if (!s.zen_mode)

    // ---------------------------------------------------------------------
    // 5. Active Export Progress Modal (centered, stays visible during encode)
    // ---------------------------------------------------------------------
    if (s.export_active)
    {
        list.rounded_rect({0.0f, 0.0f, 1920.0f, 1080.0f}, 0.0f, Color{0.0f, 0.0f, 0.0f, 0.48f});
        const Rect card = {660.0f, 438.0f, 600.0f, 204.0f};
        list.shadow(card, 28.0f, 40.0f, Color{0.0f, 0.0f, 0.0f, 0.70f});
        list.glass(glass_texture, card, 28.0f, Color{0.06f, 0.07f, 0.12f, 0.86f});
        list.bordered_rect(card, 28.0f, Color{0.03f, 0.04f, 0.08f, 0.45f}, 1.5f,
                           accent.with_alpha(0.75f));

        char title[64];
        std::snprintf(title, sizeof(title), "EXPORTING  %s",
                      kExportFormatNames[static_cast<int>(s.export_format)]);
        hui::ui::text(list, fonts.display, title, card.cx(), card.y + 52.0f, 22.0f,
                      Color{1.0f, 1.0f, 1.0f, 0.98f}, Align::center, 3.0f);

        const float pct = (s.export_total_frames > 0)
                              ? clampf(static_cast<float>(s.export_frame) /
                                           static_cast<float>(s.export_total_frames),
                                       0.0f, 1.0f)
                              : 0.0f;
        hui::ui::text(list, fonts.regular, s.export_status_text.c_str(), card.x + 36.0f,
                      card.y + 96.0f, 18.0f, Color{0.84f, 0.87f, 0.94f, 0.95f});
        char pbuf[16];
        std::snprintf(pbuf, sizeof(pbuf), "%d%%", static_cast<int>(std::round(pct * 100.0f)));
        hui::ui::text(list, fonts.mono, pbuf, card.x + card.w - 36.0f, card.y + 96.0f, 18.0f,
                      accent.with_alpha(0.98f), Align::right);

        const Rect track = {card.x + 36.0f, card.y + 118.0f, card.w - 72.0f, 14.0f};
        list.rounded_rect(track, 7.0f, Color{1.0f, 1.0f, 1.0f, 0.14f});
        if (pct > 0.005f)
        {
            const Rect fill = {track.x, track.y, std::max(14.0f, track.w * pct), track.h};
            list.glow(fill, 7.0f, 10.0f, accent.with_alpha(0.35f));
            list.rounded_rect(fill, 7.0f, accent);
        }

        hui::ui::text(list, fonts.regular,
                      "Press Circle to cancel   \xC2\xB7   Do not close the app", card.cx(),
                      card.y + 168.0f, 15.5f, Color{0.68f, 0.72f, 0.82f, 0.86f}, Align::center);
    }
}

} // namespace graphix
