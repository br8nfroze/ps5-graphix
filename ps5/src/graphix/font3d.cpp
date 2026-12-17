// GRAPHIX - Custom TrueType/OpenType (.ttf / .otf) 3D outline extrusion engine.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graphix/font3d.hpp"

#include "core/save_file.hpp"
#include "gfx/font.hpp"
#include "gfx/triangulate.hpp"
#include "platform/ps5/system.hpp"

#include "../../third_party/stb/stb_truetype.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <dirent.h>
#include <limits>
#include <sys/stat.h>

namespace graphix::font3d
{

namespace
{

using Poly = std::vector<Vec2>;

constexpr std::size_t kMaxFontBytes = 24u << 20;

std::string to_lower_copy(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has_font_ext(const std::string &name)
{
    if (name.size() < 5 || name[0] == '.')
        return false;
    const std::string ext = to_lower_copy(name.substr(name.size() - 4));
    return ext == ".ttf" || ext == ".otf";
}

std::string display_stem(const std::string &filename)
{
    std::string stem = (filename.size() > 4) ? filename.substr(0, filename.size() - 4) : filename;
    for (char &c : stem)
    {
        if (c == '_' || c == '-')
            c = ' ';
    }
    if (stem.size() > 22)
        stem.resize(22);
    return stem;
}

float signed_area(const Poly &p)
{
    double a = 0.0;
    const std::size_t n = p.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const Vec2 &u = p[i];
        const Vec2 &v = p[(i + 1) % n];
        a += static_cast<double>(u.x) * v.y - static_cast<double>(v.x) * u.y;
    }
    return static_cast<float>(a * 0.5);
}

bool point_in_poly(const Vec2 &pt, const Poly &poly)
{
    bool inside = false;
    const std::size_t n = poly.size();
    for (std::size_t i = 0, j = n - 1; i < n; j = i++)
    {
        const Vec2 &a = poly[i];
        const Vec2 &b = poly[j];
        const bool crosses = (a.y > pt.y) != (b.y > pt.y);
        if (crosses)
        {
            const float x_int = (b.x - a.x) * (pt.y - a.y) / (b.y - a.y) + a.x;
            if (pt.x < x_int)
                inside = !inside;
        }
    }
    return inside;
}

float cross2(const Vec2 &a, const Vec2 &b, const Vec2 &c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool point_in_triangle_incl(const Vec2 &p, const Vec2 &a, const Vec2 &b, const Vec2 &c)
{
    const float c1 = cross2(a, b, p);
    const float c2 = cross2(b, c, p);
    const float c3 = cross2(c, a, p);
    const bool has_neg = (c1 < -1e-7f) || (c2 < -1e-7f) || (c3 < -1e-7f);
    const bool has_pos = (c1 > 1e-7f) || (c2 > 1e-7f) || (c3 > 1e-7f);
    return !(has_neg && has_pos);
}

void push_unique(Poly &poly, Vec2 pt)
{
    if (!poly.empty())
    {
        const float dx = pt.x - poly.back().x;
        const float dy = pt.y - poly.back().y;
        if (dx * dx + dy * dy < 1e-10f)
            return;
    }
    poly.push_back(pt);
}

void finalize_contour(Poly &cur, std::vector<Poly> &out)
{
    while (cur.size() > 1)
    {
        const float dx = cur.front().x - cur.back().x;
        const float dy = cur.front().y - cur.back().y;
        if (dx * dx + dy * dy < 1e-10f)
            cur.pop_back();
        else
            break;
    }
    if (cur.size() >= 3 && std::fabs(signed_area(cur)) > 1e-7f)
        out.push_back(std::move(cur));
    cur.clear();
}

void flatten_quad(Poly &poly, Vec2 p0, Vec2 p1, Vec2 p2)
{
    const float mx = (p0.x + p2.x) * 0.5f;
    const float my = (p0.y + p2.y) * 0.5f;
    const float dev = std::hypot(p1.x - mx, p1.y - my);
    const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(dev / 0.0018f))), 3, 14);
    for (int i = 1; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float it = 1.0f - t;
        push_unique(poly, {it * it * p0.x + 2.0f * it * t * p1.x + t * t * p2.x,
                           it * it * p0.y + 2.0f * it * t * p1.y + t * t * p2.y});
    }
}

void flatten_cubic(Poly &poly, Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3)
{
    const float d1 = std::hypot(p1.x - (p0.x * 2.0f + p3.x) / 3.0f,
                                p1.y - (p0.y * 2.0f + p3.y) / 3.0f);
    const float d2 = std::hypot(p2.x - (p0.x + p3.x * 2.0f) / 3.0f,
                                p2.y - (p0.y + p3.y * 2.0f) / 3.0f);
    const float dev = std::max(d1, d2);
    const int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(dev / 0.0015f))), 4, 16);
    for (int i = 1; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float it = 1.0f - t;
        const float b0 = it * it * it;
        const float b1 = 3.0f * it * it * t;
        const float b2 = 3.0f * it * t * t;
        const float b3 = t * t * t;
        push_unique(poly, {b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
                           b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y});
    }
}

// Splices a CW hole polygon into a CCW outer polygon using Eberly's horizontal-ray bridge.
void splice_hole(Poly &outer, const Poly &hole)
{
    if (outer.size() < 3 || hole.size() < 3)
        return;

    // 1. Rightmost vertex M of hole
    std::size_t mi = 0;
    for (std::size_t i = 1; i < hole.size(); ++i)
    {
        if (hole[i].x > hole[mi].x || (hole[i].x == hole[mi].x && hole[i].y < hole[mi].y))
            mi = i;
    }
    const Vec2 M = hole[mi];

    // 2. Closest intersection I of horizontal ray (+X) from M with outer edges
    float best_x = std::numeric_limits<float>::infinity();
    std::size_t best_edge = outer.size();
    bool hit_vertex = false;
    std::size_t hit_vi = outer.size();
    const std::size_t on = outer.size();
    for (std::size_t i = 0; i < on; ++i)
    {
        const std::size_t j = (i + 1) % on;
        const Vec2 &a = outer[i];
        const Vec2 &b = outer[j];
        if (std::fabs(a.y - M.y) < 1e-7f && a.x >= M.x - 1e-7f && a.x < best_x)
        {
            best_x = a.x;
            hit_vertex = true;
            hit_vi = i;
            best_edge = i;
            continue;
        }
        const bool spans = (a.y <= M.y && b.y > M.y) || (b.y <= M.y && a.y > M.y);
        if (!spans)
            continue;
        const float t = (M.y - a.y) / (b.y - a.y);
        const float ix = a.x + t * (b.x - a.x);
        if (ix >= M.x - 1e-7f && ix < best_x)
        {
            best_x = ix;
            hit_vertex = false;
            best_edge = i;
        }
    }

    if (best_edge >= on)
    {
        // Fallback: connect to nearest outer vertex
        std::size_t nearest = 0;
        float best_d = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < on; ++i)
        {
            const float dx = outer[i].x - M.x;
            const float dy = outer[i].y - M.y;
            const float d = dx * dx + dy * dy;
            if (d < best_d)
            {
                best_d = d;
                nearest = i;
            }
        }
        hit_vi = nearest;
    }
    else if (!hit_vertex)
    {
        const Vec2 I = {best_x, M.y};
        const std::size_t ei = best_edge;
        const std::size_t ej = (ei + 1) % on;
        std::size_t pi = (outer[ei].x >= outer[ej].x) ? ei : ej;
        const Vec2 P = outer[pi];

        // Check for any reflex vertex strictly inside triangle (M, I, P)
        float best_slope = std::numeric_limits<float>::infinity();
        float best_dist = std::numeric_limits<float>::infinity();
        bool found_reflex = false;
        for (std::size_t i = 0; i < on; ++i)
        {
            if (i == pi)
                continue;
            const Vec2 &prev = outer[(i + on - 1) % on];
            const Vec2 &curr = outer[i];
            const Vec2 &next = outer[(i + 1) % on];
            // Outer is CCW, so reflex vertex has cross2(prev, curr, next) < 0
            if (cross2(prev, curr, next) >= 0.0f)
                continue;
            if (!point_in_triangle_incl(curr, M, I, P))
                continue;
            const float dx = curr.x - M.x;
            const float dy = std::fabs(curr.y - M.y);
            const float dist = dx * dx + dy * dy;
            const float slope = (dx > 1e-7f) ? (dy / dx) : std::numeric_limits<float>::infinity();
            if (!found_reflex || slope < best_slope - 1e-6f ||
                (std::fabs(slope - best_slope) <= 1e-6f && dist < best_dist))
            {
                found_reflex = true;
                best_slope = slope;
                best_dist = dist;
                pi = i;
            }
        }
        hit_vi = pi;
    }

    // 3. Build merged polygon: outer[0..hit_vi], hole[mi..end, 0..mi], outer[hit_vi..end]
    Poly merged;
    merged.reserve(outer.size() + hole.size() + 2);
    for (std::size_t i = 0; i <= hit_vi; ++i)
        merged.push_back(outer[i]);
    for (std::size_t k = 0; k <= hole.size(); ++k)
        merged.push_back(hole[(mi + k) % hole.size()]);
    for (std::size_t i = hit_vi; i < outer.size(); ++i)
        merged.push_back(outer[i]);
    outer = std::move(merged);
}

void emit_side_walls(const Poly &contour, float half_d, std::vector<Vertex3D> &verts,
                     std::vector<std::uint32_t> &indices)
{
    const std::size_t n = contour.size();
    if (n < 3)
        return;

    std::vector<Vec2> edge_n(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const Vec2 &a = contour[i];
        const Vec2 &b = contour[(i + 1) % n];
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float len = std::hypot(dx, dy);
        // For CCW outer, (dy, -dx) points outward; for CW hole, (dy, -dx) points inward into hole.
        edge_n[i] = (len > 1e-8f) ? Vec2{dy / len, -dx / len} : Vec2{1.0f, 0.0f};
    }

    constexpr float kCreaseCos = 0.78f; // ~38 deg: smooth curves stay glossy, sharp corners crisp
    for (std::size_t i = 0; i < n; ++i)
    {
        const std::size_t prev = (i + n - 1) % n;
        const std::size_t next = (i + 1) % n;
        const Vec2 &en = edge_n[i];

        Vec2 n0 = en;
        if (edge_n[prev].x * en.x + edge_n[prev].y * en.y >= kCreaseCos)
        {
            const float sx = edge_n[prev].x + en.x;
            const float sy = edge_n[prev].y + en.y;
            const float sl = std::hypot(sx, sy);
            if (sl > 1e-6f)
                n0 = {sx / sl, sy / sl};
        }
        Vec2 n1 = en;
        if (edge_n[next].x * en.x + edge_n[next].y * en.y >= kCreaseCos)
        {
            const float sx = edge_n[next].x + en.x;
            const float sy = edge_n[next].y + en.y;
            const float sl = std::hypot(sx, sy);
            if (sl > 1e-6f)
                n1 = {sx / sl, sy / sl};
        }

        const Vec2 &a = contour[i];
        const Vec2 &b = contour[next];
        const auto base = static_cast<std::uint32_t>(verts.size());
        verts.push_back({{a.x, a.y,  half_d}, {n0.x, n0.y, 0.0f}, {0.0f, 0.0f}});
        verts.push_back({{a.x, a.y, -half_d}, {n0.x, n0.y, 0.0f}, {0.0f, 1.0f}});
        verts.push_back({{b.x, b.y, -half_d}, {n1.x, n1.y, 0.0f}, {1.0f, 1.0f}});
        verts.push_back({{b.x, b.y,  half_d}, {n1.x, n1.y, 0.0f}, {1.0f, 0.0f}});
        indices.push_back(base);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
    }
}

void emit_glyph_contours(std::vector<Poly> &contours, float half_d, std::vector<Vertex3D> &verts,
                         std::vector<std::uint32_t> &indices)
{
    const std::size_t m = contours.size();
    if (m == 0)
        return;

    std::vector<float> abs_area(m, 0.0f);
    for (std::size_t i = 0; i < m; ++i)
        abs_area[i] = std::fabs(signed_area(contours[i]));

    // Classify containment depth & tightest parent topologically (works for both TTF and CFF OTF)
    std::vector<int> depth(m, 0);
    std::vector<int> parent(m, -1);
    for (std::size_t i = 0; i < m; ++i)
    {
        float best_parent_area = std::numeric_limits<float>::infinity();
        for (std::size_t j = 0; j < m; ++j)
        {
            if (i == j || abs_area[j] <= abs_area[i])
                continue;
            if (point_in_poly(contours[i][0], contours[j]))
            {
                ++depth[i];
                if (abs_area[j] < best_parent_area)
                {
                    best_parent_area = abs_area[j];
                    parent[i] = static_cast<int>(j);
                }
            }
        }
    }

    // Normalize winding: even depth = CCW outer, odd depth = CW hole
    for (std::size_t i = 0; i < m; ++i)
    {
        const bool is_hole = (depth[i] & 1) != 0;
        const float a = signed_area(contours[i]);
        if ((!is_hole && a < 0.0f) || (is_hole && a > 0.0f))
            std::reverse(contours[i].begin(), contours[i].end());
    }

    // Extrude side walls from original unbridged contours
    for (std::size_t i = 0; i < m; ++i)
        emit_side_walls(contours[i], half_d, verts, indices);

    // Bridge holes into each outer contour and triangulate front/back caps
    for (std::size_t i = 0; i < m; ++i)
    {
        if ((depth[i] & 1) != 0)
            continue;
        std::vector<std::pair<float, std::size_t>> holes;
        for (std::size_t j = 0; j < m; ++j)
        {
            if (parent[j] == static_cast<int>(i))
            {
                float max_x = -std::numeric_limits<float>::infinity();
                for (const Vec2 &pt : contours[j])
                    max_x = std::max(max_x, pt.x);
                holes.push_back({max_x, j});
            }
        }
        std::sort(holes.begin(), holes.end(),
                  [](const auto &a, const auto &b) { return a.first > b.first; });

        Poly merged = contours[i];
        for (const auto &hp : holes)
            splice_hole(merged, contours[hp.second]);

        std::vector<float> xy;
        xy.reserve(merged.size() * 2);
        for (const Vec2 &pt : merged)
        {
            xy.push_back(pt.x);
            xy.push_back(pt.y);
        }
        std::vector<std::uint32_t> tris;
        hui::gfx::triangulate(xy.data(), static_cast<int>(merged.size()), tris);
        if (tris.size() < 3)
            continue;

        const auto fbase = static_cast<std::uint32_t>(verts.size());
        for (const Vec2 &pt : merged)
            verts.push_back({{pt.x, pt.y, half_d}, {0.0f, 0.0f, 1.0f}, {pt.x, pt.y}});
        for (std::size_t t = 0; t + 2 < tris.size(); t += 3)
        {
            const Vec2 &pa = merged[tris[t]];
            const Vec2 &pb = merged[tris[t + 1]];
            const Vec2 &pc = merged[tris[t + 2]];
            if (cross2(pa, pb, pc) >= 0.0f)
            {
                indices.push_back(fbase + tris[t]);
                indices.push_back(fbase + tris[t + 1]);
                indices.push_back(fbase + tris[t + 2]);
            }
            else
            {
                indices.push_back(fbase + tris[t]);
                indices.push_back(fbase + tris[t + 2]);
                indices.push_back(fbase + tris[t + 1]);
            }
        }

        const auto bbase = static_cast<std::uint32_t>(verts.size());
        for (const Vec2 &pt : merged)
            verts.push_back({{pt.x, pt.y, -half_d}, {0.0f, 0.0f, -1.0f}, {pt.x, pt.y}});
        for (std::size_t t = 0; t + 2 < tris.size(); t += 3)
        {
            const Vec2 &pa = merged[tris[t]];
            const Vec2 &pb = merged[tris[t + 1]];
            const Vec2 &pc = merged[tris[t + 2]];
            if (cross2(pa, pb, pc) >= 0.0f)
            {
                indices.push_back(bbase + tris[t]);
                indices.push_back(bbase + tris[t + 2]);
                indices.push_back(bbase + tris[t + 1]);
            }
            else
            {
                indices.push_back(bbase + tris[t]);
                indices.push_back(bbase + tris[t + 1]);
                indices.push_back(bbase + tris[t + 2]);
            }
        }
    }
}

struct CachedFont
{
    std::string path;
    std::string bytes;
    stbtt_fontinfo info{};
    bool valid = false;
};

CachedFont g_cache;

bool load_cached_font(const std::string &path)
{
    if (g_cache.valid && g_cache.path == path)
        return true;
    std::string data;
    if (!hui::save::read_file(path, &data, kMaxFontBytes) || data.size() < 64)
    {
        hui::sys::log("[GRAPHIX] custom font read failed: %s", path.c_str());
        return false;
    }
    const auto *raw = reinterpret_cast<const unsigned char *>(data.data());
    const int offset = stbtt_GetFontOffsetForIndex(raw, 0);
    stbtt_fontinfo info{};
    if (offset < 0 || !stbtt_InitFont(&info, raw, offset))
    {
        hui::sys::log("[GRAPHIX] custom font parse failed: %s", path.c_str());
        return false;
    }
    g_cache.path = path;
    g_cache.bytes = std::move(data);
    // Re-init after move so stbtt_fontinfo::data points to the stored buffer.
    stbtt_InitFont(&g_cache.info, reinterpret_cast<const unsigned char *>(g_cache.bytes.data()),
                   offset);
    g_cache.valid = true;
    hui::sys::log("[GRAPHIX] loaded custom font: %s (%zu bytes)", path.c_str(),
                  g_cache.bytes.size());
    return true;
}

} // namespace

void clear_cache()
{
    g_cache.path.clear();
    g_cache.bytes.clear();
    g_cache.bytes.shrink_to_fit();
    g_cache.valid = false;
}

std::vector<CustomFontEntry> scan_fonts(const std::vector<std::string> &dirs)
{
    std::vector<CustomFontEntry> out;
    for (const std::string &dir : dirs)
    {
        if (dir.empty())
            continue;
        DIR *d = ::opendir(dir.c_str());
        if (!d)
            continue;
        while (const dirent *ent = ::readdir(d))
        {
            const std::string fname = ent->d_name;
            if (!has_font_ext(fname))
                continue;
            const std::string full = dir + "/" + fname;
            struct stat st{};
            if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
                continue;
            if (st.st_size <= 0 || static_cast<std::size_t>(st.st_size) > kMaxFontBytes)
                continue;
            bool dup = false;
            for (const auto &e : out)
            {
                if (e.path == full)
                {
                    dup = true;
                    break;
                }
            }
            if (!dup)
                out.push_back({display_stem(fname), full});
        }
        ::closedir(d);
    }
    std::sort(out.begin(), out.end(), [](const CustomFontEntry &a, const CustomFontEntry &b) {
        return to_lower_copy(a.name) < to_lower_copy(b.name);
    });
    return out;
}

bool build_word_mesh(const std::string &font_path, const std::string &word, float depth,
                     std::vector<Vertex3D> &out_verts, std::vector<std::uint32_t> &out_indices)
{
    out_verts.clear();
    out_indices.clear();
    if (font_path.empty() || word.empty())
        return false;
    if (!load_cached_font(font_path))
        return false;

    const stbtt_fontinfo &info = g_cache.info;
    const float sc = stbtt_ScaleForPixelHeight(&info, 1.0f);
    if (sc <= 0.0f)
        return false;

    float pen_x = 0.0f;
    int prev_glyph = 0;
    std::size_t idx = 0;
    const float half_d = std::max(depth, 0.05f) * 0.5f;

    while (idx < word.size())
    {
        const std::uint32_t cp = hui::gfx::next_codepoint(word, &idx);
        if (cp == 0)
            break;
        const int glyph = stbtt_FindGlyphIndex(&info, static_cast<int>(cp));
        if (prev_glyph != 0 && glyph != 0)
            pen_x += static_cast<float>(stbtt_GetGlyphKernAdvance(&info, prev_glyph, glyph)) * sc;

        int adv = 0;
        int lsb = 0;
        stbtt_GetGlyphHMetrics(&info, glyph, &adv, &lsb);

        if (glyph != 0)
        {
            stbtt_vertex *sv = nullptr;
            const int nverts = stbtt_GetGlyphShape(&info, glyph, &sv);
            if (sv && nverts > 0)
            {
                std::vector<Poly> contours;
                Poly cur;
                Vec2 last{0.0f, 0.0f};
                for (int i = 0; i < nverts; ++i)
                {
                    const Vec2 p = {pen_x + static_cast<float>(sv[i].x) * sc,
                                    static_cast<float>(sv[i].y) * sc};
                    if (sv[i].type == STBTT_vmove)
                    {
                        finalize_contour(cur, contours);
                        push_unique(cur, p);
                        last = p;
                    }
                    else if (sv[i].type == STBTT_vline)
                    {
                        push_unique(cur, p);
                        last = p;
                    }
                    else if (sv[i].type == STBTT_vcurve)
                    {
                        const Vec2 c = {pen_x + static_cast<float>(sv[i].cx) * sc,
                                        static_cast<float>(sv[i].cy) * sc};
                        flatten_quad(cur, last, c, p);
                        last = p;
                    }
                    else if (sv[i].type == STBTT_vcubic)
                    {
                        const Vec2 c1 = {pen_x + static_cast<float>(sv[i].cx) * sc,
                                         static_cast<float>(sv[i].cy) * sc};
                        const Vec2 c2 = {pen_x + static_cast<float>(sv[i].cx1) * sc,
                                         static_cast<float>(sv[i].cy1) * sc};
                        flatten_cubic(cur, last, c1, c2, p);
                        last = p;
                    }
                }
                finalize_contour(cur, contours);
                stbtt_FreeShape(&info, sv);

                emit_glyph_contours(contours, half_d, out_verts, out_indices);
            }
        }

        pen_x += static_cast<float>(adv) * sc;
        prev_glyph = glyph;
    }

    if (out_verts.empty() || out_indices.empty())
        return false;

    // Center & auto-fit cleanly inside the studio viewport (matching built-in word scale)
    float min_x = out_verts[0].pos.x, max_x = out_verts[0].pos.x;
    float min_y = out_verts[0].pos.y, max_y = out_verts[0].pos.y;
    for (const auto &v : out_verts)
    {
        min_x = std::min(min_x, v.pos.x);
        max_x = std::max(max_x, v.pos.x);
        min_y = std::min(min_y, v.pos.y);
        max_y = std::max(max_y, v.pos.y);
    }
    const float w = std::max(max_x - min_x, 0.01f);
    const float h = std::max(max_y - min_y, 0.01f);
    const float fit = std::min(6.4f / w, 1.32f / h);
    const float cx = (min_x + max_x) * 0.5f;
    const float cy = (min_y + max_y) * 0.5f;
    for (auto &v : out_verts)
    {
        v.pos.x = (v.pos.x - cx) * fit;
        v.pos.y = (v.pos.y - cy) * fit;
    }
    return true;
}

} // namespace graphix::font3d
