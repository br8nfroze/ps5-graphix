// GRAPHIX - Custom TrueType/OpenType (.ttf / .otf) 3D outline extrusion engine.
// Uses stb_truetype + Eberly hole-bridging + ear-clipping triangulation.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "graphix/scene3d.hpp"
#include "graphix/state.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace graphix::font3d
{

// Scans directories for valid outline .ttf and .otf files (non-recursive, <= 24 MB).
// Reads the SFNT 'name' table for readable labels and returns sorted, deduplicated entries.
std::vector<CustomFontEntry> scan_fonts(const std::vector<std::string> &dirs,
                                        bool mark_system = false);

// Clears the cached font buffer (call on manual Rescan Fonts so replaced files reload).
void clear_cache();

// Extrudes a UTF-8 word from a .ttf/.otf file into centered, auto-fitted 3D geometry
// with proper inner-hole cutouts (A, B, O, R, 8, etc.) and crease-aware smooth side normals.
// Returns false if the font cannot be read/parsed or produced zero triangles.
bool build_word_mesh(const std::string &font_path, const std::string &word, float depth,
                     std::vector<Vertex3D> &out_verts, std::vector<std::uint32_t> &out_indices);

} // namespace graphix::font3d
