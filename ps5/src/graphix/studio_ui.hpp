// GRAPHIX - Native frosted-glass studio UI (built on ps5-homebrew-ui / HUI).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/cues.hpp"
#include "core/input.hpp"
#include "gfx/draw_list.hpp"
#include "graphix/state.hpp"
#include "ui/fonts.hpp"

#include <cstdint>
#include <vector>

namespace graphix
{

class StudioUI
{
  public:
    // Applies one frame of DualSense input to state; pushes any UI sound cues into `cues`.
    void update(StudioState &state, const hui::InputFrame &input, float dt,
                std::vector<hui::audio::CueEvent> &cues);

    // Records the complete 1920x1080 virtual HUD & frosted-glass panel into `list`.
    void draw(hui::gfx::DrawList &list, const StudioState &state, const hui::ui::Fonts &fonts,
              std::uint32_t glass_texture, std::uint32_t icon_texture) const;

    static int row_count_for_tab(MenuTab tab);

  private:
    void adjust_row(StudioState &state, int dir, std::vector<hui::audio::CueEvent> &cues);
    void activate_row(StudioState &state, std::vector<hui::audio::CueEvent> &cues);
};

} // namespace graphix
