// GRAPHIX - OpenGL 4.6 Core 3D PBR scene renderer + Blender GLB Roadster loader.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graphix/scene3d.hpp"

#include "cgltf/cgltf.h"
#include "core/save_file.hpp"
#include "gfx/gl_program.hpp"
#include "graphix/font3d.hpp"
#include "platform/ps5/system.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace graphix
{

namespace
{

// =========================================================================
// GLSL Shaders (no #version line; hui::gfx::build_program prepends it)
// =========================================================================
constexpr const char *kBgVertex = R"(
out vec2 v_uv;
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.999, 1.0);
}
)";

constexpr const char *kBgFragment = R"(
uniform int u_mode;
uniform float u_time;
uniform float u_aspect;
uniform vec3 u_accent;
in vec2 v_uv;
out vec4 frag_color;

void main()
{
    if (u_mode == 2)
    {
        // Chroma green for capture card / OBS keying
        frag_color = vec4(0.0, 1.0, 0.0, 1.0);
        return;
    }
    vec2 p = (v_uv - 0.5) * vec2(u_aspect, 1.0);
    float dist = length(p);
    if (u_mode == 0)
    {
        // OLED Black with subtle studio radial bloom
        vec3 center = mix(vec3(0.045, 0.052, 0.085), u_accent * 0.14, 0.30);
        vec3 col = mix(center, vec3(0.004, 0.004, 0.007), smoothstep(0.0, 0.85, dist));
        frag_color = vec4(col, 1.0);
        return;
    }
    // Y2K Cyber Grid (flat studio grid + glowing indigo horizon)
    vec3 col = mix(vec3(0.04, 0.045, 0.09), vec3(0.006, 0.007, 0.014), smoothstep(0.0, 0.9, dist));
    vec2 gp = v_uv * vec2(u_aspect, 1.0) * 18.0 + vec2(0.0, u_time * 0.25);
    vec2 gv = abs(fract(gp - 0.5) - 0.5) / max(fwidth(gp), vec2(0.002));
    float line = 1.0 - min(min(gv.x, gv.y), 1.0);
    float fade = 1.0 - smoothstep(0.25, 1.05, dist);
    col += mix(vec3(0.35, 0.42, 0.95), u_accent, 0.45) * line * (0.12 + 0.16 * fade);
    // Subtle horizon glow
    float hor = exp(-abs(v_uv.y - 0.38) * 10.0);
    col += mix(vec3(0.30, 0.36, 0.90), u_accent, 0.35) * hor * 0.16;
    frag_color = vec4(col, 1.0);
}
)";

constexpr const char *kDustVertex = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in float a_phase;
uniform mat4 u_mvp;
uniform float u_time;
out float v_alpha;
void main()
{
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    gl_Position = clip;
    float twinkle = 0.45 + 0.55 * sin(u_time * 2.2 + a_phase);
    v_alpha = twinkle * 0.65;
    gl_PointSize = clamp(18.0 / max(clip.w, 1.0), 1.5, 4.5);
}
)";

constexpr const char *kDustFragment = R"(
in float v_alpha;
out vec4 frag_color;
void main()
{
    vec2 c = gl_PointCoord - 0.5;
    float d = dot(c, c);
    if (d > 0.25) discard;
    float soft = smoothstep(0.25, 0.02, d);
    frag_color = vec4(0.88, 0.92, 1.0, soft * v_alpha);
}
)";

constexpr const char *kPbrVertex = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;

uniform mat4 u_proj;
uniform mat4 u_view;
uniform mat4 u_model;
uniform mat3 u_normal_mat;

out vec3 v_world_pos;
out vec3 v_world_normal;
out vec3 v_local_pos;
out vec2 v_uv;

void main()
{
    vec4 wp = u_model * vec4(a_pos, 1.0);
    v_world_pos = wp.xyz;
    v_world_normal = normalize(u_normal_mat * a_normal);
    v_local_pos = a_pos;
    v_uv = a_uv;
    gl_Position = u_proj * u_view * wp;
}
)";

constexpr const char *kPbrFragment = R"(
in vec3 v_world_pos;
in vec3 v_world_normal;
in vec3 v_local_pos;
in vec2 v_uv;

uniform vec3 u_cam_pos;
uniform vec3 u_rim1;
uniform vec3 u_rim2;
uniform vec4 u_base_color;    // rgb = paint color, a = roughness
uniform vec4 u_finish_params; // x = finishId (0..11), y = time, z = matRole (0..13), w = holoColorFlag
uniform vec4 u_extra_params;  // x = metalness, y = clearcoat, z = envIntensity, w = unused

out vec4 frag_color;

const float PI = 3.14159265359;

vec3 hash33(vec3 p3)
{
    p3 = fract(p3 * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return fract((p3.xxy + p3.yxx) * p3.zyx);
}

vec3 hsv2rgb(vec3 c)
{
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

vec3 srgb_to_linear(vec3 c)
{
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

vec3 sample_studio_env(vec3 R, float rough, vec3 rim1, vec3 rim2)
{
    vec3 d = normalize(R);
    float blur = mix(1.0, 0.22, clamp(rough, 0.0, 1.0));

    // Deep dark studio cyclorama so chrome & glossy clearcoat keep dramatic contrast
    vec3 col = mix(vec3(0.004, 0.005, 0.009), vec3(0.020, 0.024, 0.040), d.y * 0.5 + 0.5);

    // Overhead crisp softbox light strip
    float top_band = smoothstep(0.58 - rough * 0.30, 0.90, d.y) * smoothstep(0.56, 0.08, abs(d.x));
    col += vec3(3.4, 3.55, 3.85) * top_band * blur;

    // Dual angled studio key light panels
    float panel_l = smoothstep(0.68 - rough * 0.28, 0.93, dot(d, normalize(vec3(-0.78, 0.42, 0.46))));
    float panel_r = smoothstep(0.68 - rough * 0.28, 0.93, dot(d, normalize(vec3( 0.80, 0.34, 0.49))));
    col += mix(vec3(2.2), rim1 * 2.8, 0.48) * panel_l * blur;
    col += mix(vec3(2.0), rim2 * 2.8, 0.48) * panel_r * blur;

    // Sharp Y2K horizon reflection ribbon
    float horizon = exp(-abs(d.y - 0.04) * mix(22.0, 4.0, rough));
    float stripe = 0.5 + 0.5 * cos(d.x * 8.0 + d.z * 5.0);
    col += mix(rim1, rim2, stripe) * horizon * mix(1.30, 0.28, rough);

    // Subtle dark floor under-bounce
    float under = smoothstep(0.42, 0.90, -d.y);
    col += vec3(0.035, 0.040, 0.060) * under;
    return col;
}

float dist_ggx(float ndh, float rough)
{
    float a = max(rough * rough, 0.002);
    float a2 = a * a;
    float denom = (ndh * ndh) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 0.0001);
}

float geom_smith(float ndv, float ndl, float rough)
{
    float k = ((rough + 1.0) * (rough + 1.0)) * 0.125;
    float gv = ndv / (ndv * (1.0 - k) + k);
    float gl = ndl / (ndl * (1.0 - k) + k);
    return gv * gl;
}

vec3 fresnel_schlick(float cos_theta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

vec3 tonemap_aces(vec3 c)
{
    c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2));
}

void main()
{
    vec3 geom_n = normalize(v_world_normal);
    if (!gl_FrontFacing) geom_n = -geom_n;
    vec3 N = geom_n;
    vec3 V = normalize(u_cam_pos - v_world_pos);
    float ndv = max(dot(N, V), 0.001);

    int finish_id = int(u_finish_params.x + 0.5);
    float t = u_finish_params.y;
    int role = int(u_finish_params.z + 0.5);
    bool holo_preset = u_finish_params.w > 0.5;

    vec3 rim1 = srgb_to_linear(u_rim1);
    vec3 rim2 = srgb_to_linear(u_rim2);
    vec3 base_lin = srgb_to_linear(u_base_color.rgb);
    vec3 albedo = base_lin;
    float rough = clamp(u_base_color.a, 0.02, 0.96);
    float metal = clamp(u_extra_params.x, 0.0, 1.0);
    float clearcoat = clamp(u_extra_params.y, 0.0, 1.0);
    float clearcoat_rough = 0.03;
    float env_int = max(u_extra_params.z, 0.20);
    vec3 emissive = vec3(0.0);

    // Special emissive / non-paint car roles
    if (role == 1)
    {
        // High-shine Y2K 4-point star sparkle
        vec3 R = reflect(-V, N);
        vec3 env = sample_studio_env(R, 0.05, rim1, rim2);
        float fres = pow(1.0 - ndv, 2.2);
        vec3 col = env * mix(vec3(1.0), albedo, 0.35) * 1.45 + vec3(0.48, 0.58, 0.95) * fres + albedo * 0.65 + vec3(0.18);
        frag_color = vec4(tonemap_aces(col), 1.0);
        return;
    }
    if (role == 8)
    {
        // Glowing white/ice LED headlights
        frag_color = vec4(tonemap_aces(vec3(4.8, 5.6, 6.8)), 1.0);
        return;
    }
    if (role == 9)
    {
        // Glowing saturated crimson rear LED tail-light bar
        frag_color = vec4(tonemap_aces(vec3(4.2, 0.008, 0.022)), 1.0);
        return;
    }
    if (role == 12)
    {
        // Glowing amber side marker LED
        frag_color = vec4(tonemap_aces(vec3(3.8, 0.52, 0.01)), 1.0);
        return;
    }

    if (role == 2)
    {
        // Smoked obsidian panoramic glass canopy
        albedo = vec3(0.002, 0.003, 0.006);
        metal = 0.04;
        rough = 0.025;
        clearcoat = 1.0;
        clearcoat_rough = 0.015;
        env_int = 0.85;
    }
    else if (role == 3)
    {
        // Carbon / satin dark aero trim
        albedo = vec3(0.008, 0.009, 0.012);
        metal = 0.25;
        rough = 0.42;
        clearcoat = 0.38;
        clearcoat_rough = 0.14;
        env_int = 0.95;
    }
    else if (role == 4)
    {
        // Matte rubber tire
        albedo = vec3(0.005, 0.0055, 0.0065);
        metal = 0.02;
        rough = 0.92;
        clearcoat = 0.0;
        env_int = 0.20;
    }
    else if (role == 5)
    {
        // Forged bright metallic turbine rim
        albedo = vec3(0.72, 0.75, 0.80);
        metal = 0.96;
        rough = 0.14;
        clearcoat = 0.65;
        env_int = 1.85;
    }
    else if (role == 6)
    {
        // Brushed steel brake rotor
        albedo = vec3(0.32, 0.34, 0.37);
        metal = 0.92;
        rough = 0.34;
        clearcoat = 0.10;
        env_int = 1.15;
    }
    else if (role == 7)
    {
        // Gloss red performance brake caliper
        albedo = vec3(0.68, 0.008, 0.012);
        metal = 0.28;
        rough = 0.24;
        clearcoat = 0.85;
        env_int = 1.25;
        emissive = vec3(0.06, 0.001, 0.002);
    }
    else if (role == 10)
    {
        // Satin dark gunmetal alloy wheel barrel / inner spoke
        albedo = vec3(0.022, 0.024, 0.030);
        metal = 0.88;
        rough = 0.26;
        clearcoat = 0.35;
        clearcoat_rough = 0.16;
        env_int = 1.35;
    }
    else if (role == 11)
    {
        // Warm brushed metallic copper (SpaceX thrusters & center accents)
        albedo = vec3(0.82, 0.28, 0.11);
        metal = 0.96;
        rough = 0.20;
        clearcoat = 0.30;
        clearcoat_rough = 0.14;
        env_int = 1.90;
    }
    else if (role == 13)
    {
        // Crisp matte white/silver license plate
        albedo = vec3(0.78, 0.80, 0.84);
        metal = 0.06;
        rough = 0.58;
        clearcoat = 0.25;
        clearcoat_rough = 0.22;
        env_int = 0.55;
    }
    else
    {
        // role == 0: ALL 12 AUTOMOTIVE PAINT FINISHES
        if (holo_preset && finish_id != 4 && finish_id != 9)
        {
            float hh = fract(t * 0.14);
            albedo = srgb_to_linear(hsv2rgb(vec3(hh, 0.65, 0.90)));
            rim1 = srgb_to_linear(hsv2rgb(vec3(fract(hh + 0.33), 0.92, 1.0)));
            rim2 = srgb_to_linear(hsv2rgb(vec3(fract(hh + 0.66), 0.92, 1.0)));
        }

        if (finish_id == 0)
        {
            metal = 1.0; clearcoat = 0.45; env_int = 2.05;
        }
        else if (finish_id == 1)
        {
            metal = 0.04; clearcoat = 1.0; clearcoat_rough = 0.02; env_int = 1.35;
        }
        else if (finish_id == 2)
        {
            metal = 0.80; clearcoat = 0.92; clearcoat_rough = 0.05;
            vec3 rnd = hash33(floor(v_local_pos * 64.0)) * 2.0 - 1.0;
            N = normalize(N + rnd * 0.08);
            env_int = 1.85;
        }
        else if (finish_id == 3)
        {
            metal = 0.40; clearcoat = 1.0; clearcoat_rough = 0.03;
            float graze = pow(1.0 - ndv, 2.2);
            vec3 pearl = srgb_to_linear(hsv2rgb(vec3(fract(0.84 + graze * 0.22 + sin(t * 0.5) * 0.06), 0.68, 1.0)));
            albedo = mix(albedo, pearl, graze * 0.65);
            rim1 = mix(rim1, srgb_to_linear(vec3(0.96, 0.72, 1.0)), 0.6);
            rim2 = mix(rim2, srgb_to_linear(vec3(0.55, 0.95, 1.0)), 0.6);
            env_int = 1.80;
        }
        else if (finish_id == 4)
        {
            metal = 0.88; clearcoat = 1.0; clearcoat_rough = 0.02;
            float shift = clamp(1.0 - ndv, 0.0, 1.0);
            float hue = fract(0.76 - shift * 0.46 + sin(t * 0.45) * 0.08);
            albedo = srgb_to_linear(hsv2rgb(vec3(hue, 0.88, 0.82)));
            rim1 = srgb_to_linear(hsv2rgb(vec3(fract(hue + 0.22), 0.94, 1.0)));
            rim2 = srgb_to_linear(hsv2rgb(vec3(fract(hue + 0.50), 0.94, 1.0)));
            env_int = 1.95;
        }
        else if (finish_id == 5)
        {
            metal = 0.68; clearcoat = 1.0; clearcoat_rough = 0.018;
            albedo = base_lin * mix(0.18, 1.35, pow(ndv, 1.35));
            emissive = base_lin * 0.14 * pow(ndv, 1.6);
            env_int = 1.95;
        }
        else if (finish_id == 6)
        {
            metal = 0.62; rough = max(rough, 0.36); clearcoat = 0.16; clearcoat_rough = 0.34; env_int = 1.2;
        }
        else if (finish_id == 7)
        {
            metal = 0.04; rough = max(rough, 0.84); clearcoat = 0.0; env_int = 0.40;
        }
        else if (finish_id == 8)
        {
            metal = 0.88; clearcoat = 1.0; clearcoat_rough = 0.02;
            vec3 rnd = hash33(floor(v_local_pos * 28.0));
            vec3 flake_n = normalize(N + (rnd * 2.0 - 1.0) * 0.32);
            vec3 lkey = normalize(vec3(0.4, 0.75, 0.6));
            float sparkle = pow(max(dot(reflect(-lkey, flake_n), V), 0.0), 42.0);
            N = normalize(mix(N, flake_n, 0.45));
            emissive += mix(vec3(1.0), albedo, 0.35) * sparkle * 2.8;
            env_int = 1.95;
        }
        else if (finish_id == 9)
        {
            metal = 0.98; clearcoat = 1.0; clearcoat_rough = 0.018;
            float prism = fract(dot(v_local_pos, vec3(0.35, 0.55, 0.25)) * 0.85 + (1.0 - ndv) * 1.45 + t * 0.18);
            albedo = srgb_to_linear(hsv2rgb(vec3(prism, 0.86, 0.92)));
            rim1 = srgb_to_linear(hsv2rgb(vec3(fract(prism + 0.33), 0.95, 1.0)));
            rim2 = srgb_to_linear(hsv2rgb(vec3(fract(prism + 0.66), 0.95, 1.0)));
            env_int = 2.15;
        }
        else if (finish_id == 10)
        {
            metal = 0.92; rough = max(rough, 0.24); clearcoat = 0.22; clearcoat_rough = 0.20;
            float grain = fract(sin(floor(v_local_pos.y * 140.0) * 12.9898) * 43758.5453) * 2.0 - 1.0;
            N = normalize(N + vec3(0.0, grain * 0.14, 0.0));
            env_int = 1.75;
        }
        else if (finish_id == 11)
        {
            metal = 0.35; clearcoat = 1.0; clearcoat_rough = 0.03;
            vec2 wp_uv = (abs(geom_n.y) > 0.7) ? v_local_pos.xz : (abs(geom_n.x) > 0.7 ? v_local_pos.zy : v_local_pos.xy);
            vec2 grid = floor(wp_uv * 22.0);
            bool bright = mod(grid.x + grid.y, 4.0) < 2.0;
            vec2 cuv = fract(wp_uv * 22.0);
            float shade = bright ? (0.065 + 0.055 * sin(cuv.x * PI)) : (0.012 + 0.018 * sin(cuv.y * PI));
            albedo = mix(vec3(shade), albedo * shade * 2.2, 0.30);
            N = normalize(N + (bright ? vec3(0.16, 0.0, 0.0) : vec3(0.0, 0.16, 0.0)));
            env_int = 1.45;
        }
    }

    ndv = max(dot(N, V), 0.001);

    vec3 dirs[3];
    dirs[0] = normalize(vec3( 0.45,  0.72,  0.80));
    dirs[1] = normalize(vec3(-0.85,  0.25, -0.35));
    dirs[2] = normalize(vec3( 0.85, -0.30, -0.35));

    vec3 lcols[3];
    lcols[0] = vec3(2.2, 2.25, 2.45);
    lcols[1] = rim1 * 2.4;
    lcols[2] = rim2 * 2.1;

    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 Lo = vec3(0.0);

    for (int i = 0; i < 3; ++i)
    {
        vec3 L = dirs[i];
        vec3 H = normalize(V + L);
        float ndl = max(dot(N, L), 0.0);
        float ndh = max(dot(N, H), 0.0);
        float hdv = max(dot(H, V), 0.0);

        float D = dist_ggx(ndh, rough);
        float G = geom_smith(ndv, ndl, rough);
        vec3 F = fresnel_schlick(hdv, F0);
        vec3 spec = (D * G * F) / max(4.0 * ndv * ndl, 0.001);
        vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
        Lo += (kD * albedo / PI + spec) * lcols[i] * ndl;

        if (clearcoat > 0.01)
        {
            float Dc = dist_ggx(ndh, clearcoat_rough);
            float Fc = 0.04 + 0.96 * pow(1.0 - hdv, 5.0);
            Lo += vec3(Dc * Fc * 0.25 * clearcoat) * lcols[i] * ndl;
        }
    }

    vec3 R = reflect(-V, N);
    vec3 env = sample_studio_env(R, rough, rim1, rim2) * env_int;
    vec3 Fenv = fresnel_schlick(ndv, F0);
    vec3 amb_diff = (1.0 - Fenv) * (1.0 - metal) * albedo * 0.16;
    vec3 amb_spec = env * Fenv;

    vec3 cc_env = vec3(0.0);
    if (clearcoat > 0.01)
    {
        vec3 cr = reflect(-V, geom_n);
        float cf = 0.04 + 0.96 * pow(1.0 - max(dot(geom_n, V), 0.0), 5.0);
        cc_env = sample_studio_env(cr, clearcoat_rough, rim1, rim2) * cf * clearcoat * 0.90;
    }

    vec3 color = amb_diff + amb_spec + Lo + cc_env + emissive;
    frag_color = vec4(tonemap_aces(color), 1.0);
}
)";

// =========================================================================
// Procedural 3D Geometry Builders
// =========================================================================
struct MeshBuilder
{
    std::vector<Vertex3D> verts;
    std::vector<std::uint32_t> indices;

    void add_quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 n)
    {
        const auto base = static_cast<std::uint32_t>(verts.size());
        verts.push_back({a, n, {0.0f, 0.0f}});
        verts.push_back({b, n, {1.0f, 0.0f}});
        verts.push_back({c, n, {1.0f, 1.0f}});
        verts.push_back({d, n, {0.0f, 1.0f}});
        indices.push_back(base);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
    }

    void add_stroke_3d(Vec2 p0, Vec2 p1, float half_w, float half_d)
    {
        Vec2 dir = p1 - p0;
        const float len = length(dir);
        if (len < 1e-4f)
            return;
        dir = dir * (1.0f / len);
        const Vec2 perp = {-dir.y, dir.x};
        const Vec2 a = p0 - dir * (half_w * 0.62f);
        const Vec2 b = p1 + dir * (half_w * 0.62f);

        const float bev = std::min(half_w, half_d) * 0.30f;
        const float wi = half_w - bev;
        const float di = half_d - bev;

        const Vec2 profile[8] = {
            {-wi, half_d}, {wi, half_d}, {half_w, di}, {half_w, -di},
            {wi, -half_d}, {-wi, -half_d}, {-half_w, -di}, {-half_w, di},
        };

        auto pt_at = [&](Vec2 end, int k) -> Vec3 {
            const Vec2 xy = end + perp * profile[k].x;
            return {xy.x, xy.y, profile[k].y};
        };

        for (int k = 0; k < 8; ++k)
        {
            const int kn = (k + 1) % 8;
            const Vec3 v0 = pt_at(a, k);
            const Vec3 v1 = pt_at(b, k);
            const Vec3 v2 = pt_at(b, kn);
            const Vec3 v3 = pt_at(a, kn);
            const Vec3 n = normalize(cross(v1 - v0, v3 - v0));
            add_quad(v0, v1, v2, v3, n);
        }

        const Vec3 n_a = {-dir.x, -dir.y, 0.0f};
        const auto c_a = static_cast<std::uint32_t>(verts.size());
        verts.push_back({{a.x, a.y, 0.0f}, n_a, {0.5f, 0.5f}});
        for (int k = 0; k < 8; ++k)
            verts.push_back({pt_at(a, k), n_a, {0.0f, 0.0f}});
        for (int k = 0; k < 8; ++k)
        {
            indices.push_back(c_a);
            indices.push_back(c_a + 1u + static_cast<std::uint32_t>((k + 1) % 8));
            indices.push_back(c_a + 1u + static_cast<std::uint32_t>(k));
        }

        const Vec3 n_b = {dir.x, dir.y, 0.0f};
        const auto c_b = static_cast<std::uint32_t>(verts.size());
        verts.push_back({{b.x, b.y, 0.0f}, n_b, {0.5f, 0.5f}});
        for (int k = 0; k < 8; ++k)
            verts.push_back({pt_at(b, k), n_b, {0.0f, 0.0f}});
        for (int k = 0; k < 8; ++k)
        {
            indices.push_back(c_b);
            indices.push_back(c_b + 1u + static_cast<std::uint32_t>(k));
            indices.push_back(c_b + 1u + static_cast<std::uint32_t>((k + 1) % 8));
        }
    }

    void add_glyph(char ch, float ox, float oy, float sc, float depth)
    {
        struct Seg { float x0, y0, x1, y1; };
        std::vector<Seg> s;
        switch (ch)
        {
        case 'A': s = {{0,0,0.45f,1},{0.45f,1,0.9f,0},{0.18f,0.38f,0.72f,0.38f}}; break;
        case 'B': s = {{0,0,0,1},{0,1,0.68f,1},{0.68f,1,0.82f,0.82f},{0.82f,0.82f,0.68f,0.52f},{0,0.52f,0.72f,0.52f},{0.72f,0.52f,0.86f,0.28f},{0.86f,0.28f,0.70f,0},{0.70f,0,0,0}}; break;
        case 'C': s = {{0.85f,0.85f,0.62f,1},{0.62f,1,0.20f,1},{0.20f,1,0,0.75f},{0,0.75f,0,0.25f},{0,0.25f,0.20f,0},{0.20f,0,0.62f,0},{0.62f,0,0.85f,0.15f}}; break;
        case 'D': s = {{0,0,0,1},{0,1,0.58f,1},{0.58f,1,0.86f,0.72f},{0.86f,0.72f,0.86f,0.28f},{0.86f,0.28f,0.58f,0},{0.58f,0,0,0}}; break;
        case 'E': s = {{0,0,0,1},{0,1,0.82f,1},{0,0.52f,0.66f,0.52f},{0,0,0.82f,0}}; break;
        case 'F': s = {{0,0,0,1},{0,1,0.82f,1},{0,0.52f,0.64f,0.52f}}; break;
        case 'G': s = {{0.84f,0.85f,0.60f,1},{0.60f,1,0.22f,1},{0.22f,1,0,0.76f},{0,0.76f,0,0.24f},{0,0.24f,0.22f,0},{0.22f,0,0.76f,0},{0.76f,0,0.86f,0.22f},{0.86f,0.22f,0.86f,0.48f},{0.46f,0.48f,0.86f,0.48f}}; break;
        case 'H': s = {{0,0,0,1},{0.84f,0,0.84f,1},{0,0.52f,0.84f,0.52f}}; break;
        case 'I': s = {{0.12f,1,0.72f,1},{0.42f,0,0.42f,1},{0.12f,0,0.72f,0}}; break;
        case 'J': s = {{0.76f,1,0.76f,0.22f},{0.76f,0.22f,0.54f,0},{0.54f,0,0.20f,0},{0.20f,0,0,0.24f}}; break;
        case 'K': s = {{0,0,0,1},{0.84f,1,0.08f,0.48f},{0.18f,0.54f,0.86f,0}}; break;
        case 'L': s = {{0,1,0,0},{0,0,0.82f,0}}; break;
        case 'M': s = {{0,0,0,1},{0,1,0.45f,0.42f},{0.45f,0.42f,0.90f,1},{0.90f,1,0.90f,0}}; break;
        case 'N': s = {{0,0,0,1},{0,1,0.84f,0},{0.84f,0,0.84f,1}}; break;
        case 'O': s = {{0.20f,1,0.66f,1},{0.66f,1,0.86f,0.76f},{0.86f,0.76f,0.86f,0.24f},{0.86f,0.24f,0.66f,0},{0.66f,0,0.20f,0},{0.20f,0,0,0.24f},{0,0.24f,0,0.76f},{0,0.76f,0.20f,1}}; break;
        case 'P': s = {{0,0,0,1},{0,1,0.66f,1},{0.66f,1,0.84f,0.82f},{0.84f,0.82f,0.84f,0.62f},{0.84f,0.62f,0.66f,0.46f},{0.66f,0.46f,0,0.46f}}; break;
        case 'Q': s = {{0.20f,1,0.66f,1},{0.66f,1,0.86f,0.76f},{0.86f,0.76f,0.86f,0.24f},{0.86f,0.24f,0.66f,0},{0.66f,0,0.20f,0},{0.20f,0,0,0.24f},{0,0.24f,0,0.76f},{0,0.76f,0.20f,1},{0.55f,0.28f,0.92f,-0.08f}}; break;
        case 'R': s = {{0,0,0,1},{0,1,0.66f,1},{0.66f,1,0.84f,0.82f},{0.84f,0.82f,0.84f,0.62f},{0.84f,0.62f,0.66f,0.48f},{0.66f,0.48f,0,0.48f},{0.48f,0.48f,0.86f,0}}; break;
        case 'S': s = {{0.82f,0.84f,0.62f,1},{0.62f,1,0.20f,1},{0.20f,1,0,0.80f},{0,0.80f,0.16f,0.56f},{0.16f,0.56f,0.70f,0.44f},{0.70f,0.44f,0.86f,0.22f},{0.86f,0.22f,0.64f,0},{0.64f,0,0.18f,0},{0.18f,0,0,0.18f}}; break;
        case 'T': s = {{0,1,0.88f,1},{0.44f,0,0.44f,1}}; break;
        case 'U': s = {{0,1,0,0.22f},{0,0.22f,0.22f,0},{0.22f,0,0.64f,0},{0.64f,0,0.86f,0.22f},{0.86f,0.22f,0.86f,1}}; break;
        case 'V': s = {{0,1,0.44f,0},{0.44f,0,0.88f,1}}; break;
        case 'W': s = {{0,1,0.20f,0},{0.20f,0,0.45f,0.58f},{0.45f,0.58f,0.70f,0},{0.70f,0,0.90f,1}}; break;
        case 'X': s = {{0,1,0.86f,0},{0.86f,1,0,0}}; break;
        case 'Y': s = {{0,1,0.44f,0.52f},{0.88f,1,0.44f,0.52f},{0.44f,0.52f,0.44f,0}}; break;
        case 'Z': s = {{0,1,0.84f,1},{0.84f,1,0,0},{0,0,0.84f,0}}; break;
        case '0': s = {{0.20f,1,0.66f,1},{0.66f,1,0.84f,0.76f},{0.84f,0.76f,0.84f,0.24f},{0.84f,0.24f,0.66f,0},{0.66f,0,0.20f,0},{0.20f,0,0,0.24f},{0,0.24f,0,0.76f},{0,0.76f,0.20f,1},{0.15f,0.2f,0.70f,0.8f}}; break;
        case '1': s = {{0.18f,0.76f,0.44f,1},{0.44f,1,0.44f,0},{0.14f,0,0.74f,0}}; break;
        case '2': s = {{0.04f,0.80f,0.24f,1},{0.24f,1,0.66f,1},{0.66f,1,0.84f,0.78f},{0.84f,0.78f,0.02f,0},{0.02f,0,0.86f,0}}; break;
        case '3': s = {{0.04f,0.85f,0.24f,1},{0.24f,1,0.68f,1},{0.68f,1,0.84f,0.78f},{0.84f,0.78f,0.58f,0.52f},{0.34f,0.52f,0.68f,0.52f},{0.68f,0.52f,0.86f,0.26f},{0.86f,0.26f,0.66f,0},{0.66f,0,0.18f,0},{0.18f,0,0.02f,0.18f}}; break;
        case '4': s = {{0.68f,0,0.68f,1},{0.68f,1,0,0.34f},{0,0.34f,0.86f,0.34f}}; break;
        case '5': s = {{0.82f,1,0.04f,1},{0.04f,1,0.04f,0.54f},{0.04f,0.54f,0.66f,0.54f},{0.66f,0.54f,0.86f,0.34f},{0.86f,0.34f,0.86f,0.18f},{0.86f,0.18f,0.64f,0},{0.64f,0,0.16f,0},{0.16f,0,0,0.16f}}; break;
        case '6': s = {{0.78f,0.88f,0.56f,1},{0.56f,1,0.20f,1},{0.20f,1,0,0.74f},{0,0.74f,0,0.22f},{0,0.22f,0.22f,0},{0.22f,0,0.66f,0},{0.66f,0,0.84f,0.22f},{0.84f,0.22f,0.84f,0.42f},{0.84f,0.42f,0.62f,0.56f},{0.62f,0.56f,0,0.56f}}; break;
        case '7': s = {{0,1,0.84f,1},{0.84f,1,0.30f,0}}; break;
        case '8': s = {{0.20f,1,0.66f,1},{0.66f,1,0.82f,0.80f},{0.82f,0.80f,0.66f,0.54f},{0.66f,0.54f,0.20f,0.54f},{0.20f,0.54f,0.04f,0.80f},{0.04f,0.80f,0.20f,1},{0.66f,0.54f,0.86f,0.26f},{0.86f,0.26f,0.66f,0},{0.66f,0,0.20f,0},{0.20f,0,0,0.26f},{0,0.26f,0.20f,0.54f}}; break;
        case '9': s = {{0.84f,0.50f,0.22f,0.50f},{0.22f,0.50f,0,0.68f},{0,0.68f,0,0.84f},{0,0.84f,0.22f,1},{0.22f,1,0.66f,1},{0.66f,1,0.84f,0.78f},{0.84f,0.78f,0.84f,0.22f},{0.84f,0.22f,0.62f,0},{0.62f,0,0.18f,0}}; break;
        case '-': s = {{0.12f,0.50f,0.76f,0.50f}}; break;
        case '_': s = {{0.05f,0.04f,0.82f,0.04f}}; break;
        case '+': s = {{0.10f,0.50f,0.78f,0.50f},{0.44f,0.16f,0.44f,0.84f}}; break;
        case '!': s = {{0.44f,0.34f,0.44f,1.0f},{0.44f,0.02f,0.44f,0.10f}}; break;
        case '.': s = {{0.40f,0.04f,0.48f,0.04f}}; break;
        case '/': s = {{0.10f,0.0f,0.78f,1.0f}}; break;
        default: break;
        }
        const float half_w = sc * 0.100f;
        for (const auto &seg : s)
        {
            add_stroke_3d({ox + seg.x0 * sc, oy + seg.y0 * sc},
                          {ox + seg.x1 * sc, oy + seg.y1 * sc},
                          half_w, depth * 0.5f);
        }
    }

    void recompute_flat_normals()
    {
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            const Vec3 &a = verts[indices[i]].pos;
            const Vec3 &b = verts[indices[i + 1]].pos;
            const Vec3 &c = verts[indices[i + 2]].pos;
            const Vec3 n = normalize(cross(b - a, c - a));
            verts[indices[i]].normal = n;
            verts[indices[i + 1]].normal = n;
            verts[indices[i + 2]].normal = n;
        }
    }

    void build_word(const std::string &word, FontStyle style, float depth)
    {
        verts.clear();
        indices.clear();
        if (word.empty())
            return;

        // Auto-fit long words cleanly inside viewport width
        const float char_count = static_cast<float>(word.size());
        const float char_scale = clampf(5.3f / std::max(char_count * 1.24f, 3.2f), 0.38f, 1.08f);
        const float advance = char_scale * 1.28f;
        const float total_w = (char_count - 1.0f) * advance + char_scale * 0.88f;
        const float start_x = -total_w * 0.5f;
        const float start_y = -char_scale * 0.5f;

        for (std::size_t i = 0; i < word.size(); ++i)
        {
            char c = static_cast<char>(std::toupper(static_cast<unsigned char>(word[i])));
            add_glyph(c, start_x + static_cast<float>(i) * advance, start_y, char_scale, depth);
        }

        const float width_span = std::max(total_w, 1.0f);
        const float half_h = std::max(char_scale * 0.6f, 0.25f);
        for (auto &v : verts)
        {
            float x = v.pos.x;
            float y = v.pos.y;
            if (style == FontStyle::y2k)
            {
                x = x * 1.18f + y * 0.18f;
                const float nx = x / (width_span * 0.72f);
                y = y * 0.94f - nx * nx * 0.08f;
            }
            else if (style == FontStyle::cybersigilism)
            {
                const float ny = y / half_h;
                const float thorn = std::pow(std::fabs(ny), 2.3f);
                const float hook = std::sin(x * 3.6f + ny * 2.1f) * 0.14f * thorn;
                x = x * 0.88f + hook + (ny > 0.0f ? thorn * 0.14f : -thorn * 0.14f);
                y = y * 1.24f + (ny >= 0.0f ? 1.0f : -1.0f) * thorn * 0.16f;
            }
            else if (style == FontStyle::neotribal)
            {
                const float ny = y / half_h;
                const float spike = ny * ny;
                x = x * 0.76f * (1.0f - spike * 0.22f);
                y = y * 1.38f;
            }
            v.pos.x = x;
            v.pos.y = y;
        }
        recompute_flat_normals();
    }

    void build_torus(float major_r, float minor_r, int seg_maj, int seg_min, const Mat4 &xf)
    {
        const auto base = static_cast<std::uint32_t>(verts.size());
        for (int i = 0; i <= seg_maj; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(seg_maj) * kTau;
            const float cu = std::cos(u), su = std::sin(u);
            for (int j = 0; j <= seg_min; ++j)
            {
                const float v = static_cast<float>(j) / static_cast<float>(seg_min) * kTau;
                const float cv = std::cos(v), sv = std::sin(v);
                const Vec3 p = {(major_r + minor_r * cv) * cu, (major_r + minor_r * cv) * su, minor_r * sv};
                const Vec3 n = {cv * cu, cv * su, sv};
                verts.push_back({transform_point(xf, p), transform_dir(xf, n),
                                 {static_cast<float>(i) / seg_maj, static_cast<float>(j) / seg_min}});
            }
        }
        const int ring = seg_min + 1;
        for (int i = 0; i < seg_maj; ++i)
        {
            for (int j = 0; j < seg_min; ++j)
            {
                const auto a = base + static_cast<std::uint32_t>(i * ring + j);
                const auto b = base + static_cast<std::uint32_t>((i + 1) * ring + j);
                const auto c = base + static_cast<std::uint32_t>((i + 1) * ring + (j + 1));
                const auto d = base + static_cast<std::uint32_t>(i * ring + (j + 1));
                indices.push_back(a); indices.push_back(b); indices.push_back(c);
                indices.push_back(a); indices.push_back(c); indices.push_back(d);
            }
        }
    }

    void build_star(float size, float thickness)
    {
        verts.clear();
        indices.clear();
        constexpr int kSegs = 6;
        const float inner = size * 0.20f;
        std::vector<Vec2> ring;
        const Vec2 pts[4] = {{0, size}, {size, 0}, {0, -size}, {-size, 0}};
        const Vec2 ctrl[4] = {{inner, inner}, {inner, -inner}, {-inner, -inner}, {-inner, inner}};
        for (int q = 0; q < 4; ++q)
        {
            const Vec2 p0 = pts[q], p1 = ctrl[q], p2 = pts[(q + 1) % 4];
            for (int s = 0; s < kSegs; ++s)
            {
                const float t = static_cast<float>(s) / static_cast<float>(kSegs);
                const float it = 1.0f - t;
                ring.push_back(p0 * (it * it) + p1 * (2.0f * it * t) + p2 * (t * t));
            }
        }
        const std::size_t n = ring.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const Vec2 p0 = ring[i];
            const Vec2 p1 = ring[(i + 1) % n];
            const Vec3 f0 = {p0.x, p0.y, 0.0f};
            const Vec3 f1 = {p1.x, p1.y, 0.0f};
            const Vec3 fc = {0.0f, 0.0f, thickness};
            const Vec3 bc = {0.0f, 0.0f, -thickness};

            const Vec3 nf = normalize(cross(f0 - fc, f1 - fc));
            const auto bf = static_cast<std::uint32_t>(verts.size());
            verts.push_back({fc, nf, {0.5f, 0.5f}});
            verts.push_back({f1, nf, {1.0f, 0.0f}});
            verts.push_back({f0, nf, {0.0f, 1.0f}});
            indices.push_back(bf); indices.push_back(bf + 1); indices.push_back(bf + 2);

            const Vec3 nb = normalize(cross(f1 - bc, f0 - bc));
            const auto bb = static_cast<std::uint32_t>(verts.size());
            verts.push_back({bc, nb, {0.5f, 0.5f}});
            verts.push_back({f0, nb, {0.0f, 1.0f}});
            verts.push_back({f1, nb, {1.0f, 0.0f}});
            indices.push_back(bb); indices.push_back(bb + 1); indices.push_back(bb + 2);
        }
    }

    static Vec3 catmull_rom(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float t)
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        return (p1 * 2.0f + (p2 - p0) * t +
                (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 +
                (-p0 + p1 * 3.0f - p2 * 3.0f + p3) * t3) *
               0.5f;
    }

    void add_tapered_spline(const std::vector<Vec3> &ctrl, int segs, int radial, float max_radius)
    {
        if (ctrl.size() < 2 || segs < 4 || radial < 3)
            return;

        const std::size_t n = ctrl.size();
        auto sample = [&](float u) -> Vec3 {
            const float f = clampf(u, 0.0f, 1.0f) * static_cast<float>(n - 1);
            const std::size_t i = std::min(static_cast<std::size_t>(f), n - 2);
            const float lt = f - static_cast<float>(i);
            const Vec3 p0 = (i == 0) ? ctrl[0] : ctrl[i - 1];
            const Vec3 p1 = ctrl[i];
            const Vec3 p2 = ctrl[i + 1];
            const Vec3 p3 = (i + 2 >= n) ? ctrl[n - 1] : ctrl[i + 2];
            return catmull_rom(p0, p1, p2, p3, lt);
        };

        std::vector<Vec3> spine(static_cast<std::size_t>(segs) + 1);
        for (int i = 0; i <= segs; ++i)
            spine[static_cast<std::size_t>(i)] = sample(static_cast<float>(i) / static_cast<float>(segs));

        // Parallel-transport (Bishop) frame for twist-free smooth bio-mechanical tubes
        Vec3 tang = normalize(spine[1] - spine[0]);
        Vec3 ref = (std::fabs(tang.z) < 0.9f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
        Vec3 norm = normalize(cross(tang, ref));
        Vec3 binorm = normalize(cross(tang, norm));

        const auto base = static_cast<std::uint32_t>(verts.size());
        for (int i = 0; i <= segs; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(segs);
            const Vec3 cur_t = (i == 0) ? normalize(spine[1] - spine[0])
                             : (i == segs) ? normalize(spine[segs] - spine[segs - 1])
                                           : normalize(spine[i + 1] - spine[i - 1]);
            // Project previous normal orthogonal to new tangent
            Vec3 next_n = norm - cur_t * dot(norm, cur_t);
            if (length(next_n) > 1e-4f)
                norm = normalize(next_n);
            binorm = normalize(cross(cur_t, norm));

            // Taper smoothly to sharp needle thorn points at both ends
            const float taper = std::pow(std::max(std::sin(u * kPi), 0.0f), 0.72f);
            const float r = max_radius * taper;
            const Vec3 center = spine[static_cast<std::size_t>(i)];

            for (int j = 0; j < radial; ++j)
            {
                const float a = static_cast<float>(j) / static_cast<float>(radial) * kTau;
                const Vec3 dir = normalize(norm * std::cos(a) + binorm * std::sin(a));
                verts.push_back({center + dir * r, dir, {u, static_cast<float>(j) / radial}});
            }
        }

        for (int i = 0; i < segs; ++i)
        {
            for (int j = 0; j < radial; ++j)
            {
                const int jn = (j + 1) % radial;
                const auto a = base + static_cast<std::uint32_t>(i * radial + j);
                const auto b = base + static_cast<std::uint32_t>((i + 1) * radial + j);
                const auto c = base + static_cast<std::uint32_t>((i + 1) * radial + jn);
                const auto d = base + static_cast<std::uint32_t>(i * radial + jn);
                indices.push_back(a); indices.push_back(b); indices.push_back(c);
                indices.push_back(a); indices.push_back(c); indices.push_back(d);
            }
        }
    }

    void build_wings()
    {
        verts.clear();
        indices.clear();
        // Symmetrical bio-mechanical Cybersigilism thorn tendrils matching the desktop studio
        const std::vector<std::vector<Vec3>> curves = {
            {{1.80f,  0.10f,  0.00f}, {2.80f,  0.55f,  0.15f}, {3.75f,  1.25f, -0.10f}, {4.35f,  0.65f, -0.20f}, {3.40f,  0.25f,  0.05f}},
            {{2.00f, -0.15f,  0.00f}, {3.10f, -0.45f,  0.12f}, {4.10f, -1.05f, -0.15f}, {3.30f, -1.35f,  0.05f}},
            {{1.40f,  0.55f, -0.10f}, {2.10f,  1.35f,  0.10f}, {1.65f,  1.85f, -0.05f}},
        };
        for (int dir : {-1, 1})
        {
            const float fd = static_cast<float>(dir);
            for (const auto &pts : curves)
            {
                std::vector<Vec3> mirrored;
                mirrored.reserve(pts.size());
                for (const Vec3 &p : pts)
                    mirrored.push_back({p.x * fd, p.y, p.z});
                add_tapered_spline(mirrored, 44, 8, 0.052f);
            }
        }
    }
};

bool icontains(const char *hay, const char *needle)
{
    if (!hay || !needle)
        return false;
    const std::size_t nlen = std::strlen(needle);
    for (const char *p = hay; *p; ++p)
    {
        std::size_t i = 0;
        while (i < nlen && p[i] &&
               std::tolower(static_cast<unsigned char>(p[i])) ==
                   std::tolower(static_cast<unsigned char>(needle[i])))
            ++i;
        if (i == nlen)
            return true;
    }
    return false;
}

bool match_role_name(const char *name, MatRole *out)
{
    if (!name || !name[0])
        return false;
    if (icontains(name, "DarkRim_"))   { *out = MatRole::dark_rim;  return true; }
    if (icontains(name, "Copper_"))    { *out = MatRole::copper;    return true; }
    if (icontains(name, "Amber_"))     { *out = MatRole::amber;     return true; }
    if (icontains(name, "Plate_"))     { *out = MatRole::plate;     return true; }
    if (icontains(name, "Paint_"))     { *out = MatRole::paint;     return true; }
    if (icontains(name, "Glass_"))     { *out = MatRole::glass;     return true; }
    if (icontains(name, "Carbon_"))    { *out = MatRole::carbon;    return true; }
    if (icontains(name, "Tire_"))      { *out = MatRole::tire;      return true; }
    if (icontains(name, "Rim_"))       { *out = MatRole::rim;       return true; }
    if (icontains(name, "Rotor_"))     { *out = MatRole::rotor;     return true; }
    if (icontains(name, "Caliper_"))   { *out = MatRole::caliper;   return true; }
    if (icontains(name, "Headlight_")) { *out = MatRole::headlight; return true; }
    if (icontains(name, "Taillight_")) { *out = MatRole::taillight; return true; }
    return false;
}

MatRole classify_role(const char *node_name, const char *mat_name)
{
    MatRole role = MatRole::paint;
    // Material name wins over node name (e.g. Carbon_Copper_*_Bore uses Carbon_TrimMat)
    if (match_role_name(mat_name, &role))
        return role;
    if (match_role_name(node_name, &role))
        return role;
    return MatRole::paint;
}

int find_wheel_ancestor(const cgltf_node *node, Vec3 *out_pivot)
{
    for (const cgltf_node *cur = node; cur != nullptr; cur = cur->parent)
    {
        if (!cur->name)
            continue;
        int idx = -1;
        if (std::strcmp(cur->name, "Wheel_FL") == 0) idx = 0;
        else if (std::strcmp(cur->name, "Wheel_FR") == 0) idx = 1;
        else if (std::strcmp(cur->name, "Wheel_RL") == 0) idx = 2;
        else if (std::strcmp(cur->name, "Wheel_RR") == 0) idx = 3;
        if (idx >= 0)
        {
            cgltf_float wm[16];
            cgltf_node_transform_world(cur, wm);
            if (out_pivot)
                *out_pivot = {wm[12], wm[13], wm[14]};
            return idx;
        }
    }
    return -1;
}

} // namespace

// =========================================================================
// GlMesh
// =========================================================================
void GlMesh::upload(const std::vector<Vertex3D> &verts, const std::vector<std::uint32_t> &indices)
{
    destroy();
    if (verts.empty() || indices.empty())
        return;

    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ebo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(Vertex3D)),
                 verts.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)),
                 indices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D),
                          reinterpret_cast<const void *>(offsetof(Vertex3D, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D),
                          reinterpret_cast<const void *>(offsetof(Vertex3D, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex3D),
                          reinterpret_cast<const void *>(offsetof(Vertex3D, uv)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    index_count = static_cast<GLsizei>(indices.size());
}

void GlMesh::destroy()
{
    if (ebo != 0) glDeleteBuffers(1, &ebo);
    if (vbo != 0) glDeleteBuffers(1, &vbo);
    if (vao != 0) glDeleteVertexArrays(1, &vao);
    vao = vbo = ebo = 0;
    index_count = 0;
}

// =========================================================================
// Scene3D
// =========================================================================
Scene3D::~Scene3D()
{
    release();
}

bool Scene3D::create_fbo(int width, int height)
{
    destroy_fbo();
    width_ = std::max(width, 64);
    height_ = std::max(height, 64);

    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);

    glGenTextures(1, &color_tex_);
    glBindTexture(GL_TEXTURE_2D, color_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_tex_, 0);

    glGenRenderbuffers(1, &depth_rbo_);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_rbo_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width_, height_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_rbo_);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        hui::sys::log("[GRAPHIX] FBO incomplete: 0x%x", static_cast<unsigned>(status));
        destroy_fbo();
        return false;
    }
    return true;
}

void Scene3D::destroy_fbo()
{
    if (depth_rbo_ != 0) glDeleteRenderbuffers(1, &depth_rbo_);
    if (color_tex_ != 0) glDeleteTextures(1, &color_tex_);
    if (fbo_ != 0) glDeleteFramebuffers(1, &fbo_);
    fbo_ = color_tex_ = depth_rbo_ = 0;
}

bool Scene3D::build_shaders()
{
    bg_prog_ = hui::gfx::build_program("graphix_bg", kBgVertex, kBgFragment);
    pbr_prog_ = hui::gfx::build_program("graphix_pbr", kPbrVertex, kPbrFragment);
    dust_prog_ = hui::gfx::build_program("graphix_dust", kDustVertex, kDustFragment);
    if (!bg_prog_ || !pbr_prog_ || !dust_prog_)
        return false;

    u_bg_mode_ = glGetUniformLocation(bg_prog_, "u_mode");
    u_bg_time_ = glGetUniformLocation(bg_prog_, "u_time");
    u_bg_aspect_ = glGetUniformLocation(bg_prog_, "u_aspect");
    u_bg_accent_ = glGetUniformLocation(bg_prog_, "u_accent");

    u_proj_ = glGetUniformLocation(pbr_prog_, "u_proj");
    u_view_ = glGetUniformLocation(pbr_prog_, "u_view");
    u_model_ = glGetUniformLocation(pbr_prog_, "u_model");
    u_normal_mat_ = glGetUniformLocation(pbr_prog_, "u_normal_mat");
    u_cam_pos_ = glGetUniformLocation(pbr_prog_, "u_cam_pos");
    u_rim1_ = glGetUniformLocation(pbr_prog_, "u_rim1");
    u_rim2_ = glGetUniformLocation(pbr_prog_, "u_rim2");
    u_base_color_ = glGetUniformLocation(pbr_prog_, "u_base_color");
    u_finish_params_ = glGetUniformLocation(pbr_prog_, "u_finish_params");
    u_extra_params_ = glGetUniformLocation(pbr_prog_, "u_extra_params");

    u_dust_mvp_ = glGetUniformLocation(dust_prog_, "u_mvp");
    u_dust_time_ = glGetUniformLocation(dust_prog_, "u_time");
    return true;
}

void Scene3D::build_static_meshes()
{
    MeshBuilder rmb;
    const Mat4 r1 = Mat4::rotation_x(1.32f) * Mat4::rotation_y(0.24f) * Mat4::scaling({1.14f, 0.82f, 1.0f});
    rmb.build_torus(2.65f, 0.028f, 72, 14, r1);
    const Mat4 r2 = Mat4::rotation_x(1.15f) * Mat4::rotation_y(-0.34f) * Mat4::scaling({1.04f, 0.88f, 1.0f});
    rmb.build_torus(3.00f, 0.018f, 72, 12, r2);
    rings_mesh_.upload(rmb.verts, rmb.indices);

    MeshBuilder wmb;
    wmb.build_wings();
    wings_mesh_.upload(wmb.verts, wmb.indices);

    MeshBuilder smb;
    smb.build_star(0.24f, 0.055f);
    star_mesh_.upload(smb.verts, smb.indices);

    // Ambient starfield dust
    constexpr int kDust = 180;
    std::vector<float> dust(kDust * 4);
    std::uint32_t seed = 0x12345678u;
    auto rnd = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<float>(seed & 0xffffffu) / static_cast<float>(0x1000000u);
    };
    for (int i = 0; i < kDust; ++i)
    {
        dust[i * 4 + 0] = (rnd() - 0.5f) * 20.0f;
        dust[i * 4 + 1] = (rnd() - 0.5f) * 13.0f;
        dust[i * 4 + 2] = (rnd() - 0.5f) * 12.0f - 2.0f;
        dust[i * 4 + 3] = rnd() * kTau;
    }
    glGenVertexArrays(1, &dust_vao_);
    glGenBuffers(1, &dust_vbo_);
    glBindVertexArray(dust_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, dust_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(dust.size() * sizeof(float)),
                 dust.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void *>(3 * sizeof(float)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    dust_count_ = kDust;
}

bool Scene3D::load_roadster_glb(const std::string &path)
{
    for (auto &part : roadster_parts_)
        part.mesh.destroy();
    roadster_parts_.clear();

    std::string bytes;
    if (!hui::save::read_file(path, &bytes, 32u << 20) || bytes.empty())
    {
        hui::sys::log("[GRAPHIX] could not read GLB: %s", path.c_str());
        return false;
    }

    cgltf_options opts{};
    cgltf_data *data = nullptr;
    if (cgltf_parse(&opts, bytes.data(), bytes.size(), &data) != cgltf_result_success || !data)
    {
        hui::sys::log("[GRAPHIX] cgltf_parse failed: %s", path.c_str());
        return false;
    }
    if (cgltf_load_buffers(&opts, data, path.c_str()) != cgltf_result_success)
    {
        hui::sys::log("[GRAPHIX] cgltf_load_buffers failed: %s", path.c_str());
        cgltf_free(data);
        return false;
    }

    Vec3 bmin = {1e9f, 1e9f, 1e9f};
    Vec3 bmax = {-1e9f, -1e9f, -1e9f};
    bool have_bounds = false;

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni)
    {
        const cgltf_node *node = &data->nodes[ni];
        if (!node->mesh)
            continue;

        Mat4 wm;
        cgltf_node_transform_world(node, wm.m);
        Vec3 wheel_pivot{};
        const int wheel_idx = find_wheel_ancestor(node, &wheel_pivot);

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi)
        {
            const cgltf_primitive &prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles)
                continue;

            const cgltf_accessor *pos_acc = nullptr;
            const cgltf_accessor *norm_acc = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai)
            {
                if (prim.attributes[ai].type == cgltf_attribute_type_position)
                    pos_acc = prim.attributes[ai].data;
                else if (prim.attributes[ai].type == cgltf_attribute_type_normal)
                    norm_acc = prim.attributes[ai].data;
            }
            if (!pos_acc || pos_acc->count == 0)
                continue;

            std::vector<Vertex3D> verts(pos_acc->count);
            for (cgltf_size vi = 0; vi < pos_acc->count; ++vi)
            {
                float p[3] = {0, 0, 0};
                cgltf_accessor_read_float(pos_acc, vi, p, 3);
                Vec3 wp = transform_point(wm, {p[0], p[1], p[2]});
                if (!have_bounds)
                {
                    bmin = bmax = wp;
                    have_bounds = true;
                }
                else
                {
                    bmin.x = std::min(bmin.x, wp.x); bmin.y = std::min(bmin.y, wp.y); bmin.z = std::min(bmin.z, wp.z);
                    bmax.x = std::max(bmax.x, wp.x); bmax.y = std::max(bmax.y, wp.y); bmax.z = std::max(bmax.z, wp.z);
                }
                // Store wheel vertices relative to the wheel axle pivot for clean rotation
                if (wheel_idx >= 0)
                    wp = wp - wheel_pivot;

                Vec3 wn = {0, 1, 0};
                if (norm_acc)
                {
                    float n[3] = {0, 1, 0};
                    cgltf_accessor_read_float(norm_acc, vi, n, 3);
                    wn = transform_dir(wm, {n[0], n[1], n[2]});
                }
                verts[vi] = {wp, wn, {0.0f, 0.0f}};
            }

            std::vector<std::uint32_t> indices;
            if (prim.indices)
            {
                indices.resize(prim.indices->count);
                for (cgltf_size ii = 0; ii < prim.indices->count; ++ii)
                    indices[ii] = static_cast<std::uint32_t>(cgltf_accessor_read_index(prim.indices, ii));
            }
            else
            {
                indices.resize(pos_acc->count);
                for (cgltf_size ii = 0; ii < pos_acc->count; ++ii)
                    indices[ii] = static_cast<std::uint32_t>(ii);
            }

            ModelPart part;
            part.mesh.upload(verts, indices);
            part.role = classify_role(node->name, prim.material ? prim.material->name : nullptr);
            part.wheel_index = wheel_idx;
            part.wheel_pivot = wheel_pivot;
            roadster_parts_.push_back(std::move(part));
        }
    }

    cgltf_free(data);

    if (have_bounds)
    {
        const Vec3 center = (bmin + bmax) * 0.5f;
        const Vec3 size = bmax - bmin;
        const float max_dim = std::max({size.x, size.y, size.z, 0.001f});
        const float norm_scale = 5.1f / max_dim;
        roadster_norm_ =
            Mat4::rotation_y(-kPi * 0.5f) * Mat4::scaling(norm_scale) * Mat4::translation(-center);
    }

    hui::sys::log("[GRAPHIX] loaded roadster GLB parts=%zu", roadster_parts_.size());
    return !roadster_parts_.empty();
}

bool Scene3D::init(int width, int height, const std::string &assets_root)
{
    if (!create_fbo(width, height))
        return false;
    if (!build_shaders())
        return false;
    glGenVertexArrays(1, &dummy_vao_);
    build_static_meshes();
    load_roadster_glb(assets_root + "/models/tesla_roadster.glb");
    return true;
}

bool Scene3D::resize(int width, int height)
{
    if (width == width_ && height == height_ && fbo_ != 0)
        return true;
    return create_fbo(width, height);
}

void Scene3D::release()
{
    text_mesh_.destroy();
    rings_mesh_.destroy();
    wings_mesh_.destroy();
    star_mesh_.destroy();
    for (auto &part : roadster_parts_)
        part.mesh.destroy();
    roadster_parts_.clear();
    if (dust_vbo_ != 0) glDeleteBuffers(1, &dust_vbo_);
    if (dust_vao_ != 0) glDeleteVertexArrays(1, &dust_vao_);
    if (dummy_vao_ != 0) glDeleteVertexArrays(1, &dummy_vao_);
    if (pbr_prog_ != 0) glDeleteProgram(pbr_prog_);
    if (bg_prog_ != 0) glDeleteProgram(bg_prog_);
    if (dust_prog_ != 0) glDeleteProgram(dust_prog_);
    dust_vbo_ = dust_vao_ = dummy_vao_ = pbr_prog_ = bg_prog_ = dust_prog_ = 0;
    destroy_fbo();
}

void Scene3D::rebuild_text(const StudioState &state)
{
    const std::string custom_path = state.active_custom_font_path();
    if (!custom_path.empty())
    {
        std::vector<Vertex3D> verts;
        std::vector<std::uint32_t> indices;
        if (font3d::build_word_mesh(custom_path, state.word, state.extrude_depth, verts, indices))
        {
            text_mesh_.upload(verts, indices);
            return;
        }
        hui::sys::log("[GRAPHIX] falling back to built-in font style for '%s'", state.word.c_str());
    }
    MeshBuilder mb;
    mb.build_word(state.word, state.font_style, state.extrude_depth);
    text_mesh_.upload(mb.verts, mb.indices);
}

void Scene3D::draw_mesh(const GlMesh &mesh, const Mat4 &model, MatRole role,
                        const StudioState &state, const Vec3 &color_override,
                        bool use_override) const
{
    if (mesh.index_count <= 0)
        return;

    float nmat[9];
    compute_normal_matrix(model, nmat);
    glUniformMatrix4fv(u_model_, 1, GL_FALSE, model.m);
    glUniformMatrix3fv(u_normal_mat_, 1, GL_FALSE, nmat);

    const FinishDef &fin = kFinishes[state.finish_index];
    const Vec3 col = use_override ? color_override : state.paint_color;
    glUniform4f(u_base_color_, col.x, col.y, col.z, state.roughness);
    glUniform4f(u_finish_params_, static_cast<float>(state.finish_index), state.elapsed,
                static_cast<float>(role), state.color_preset == 3 ? 1.0f : 0.0f);
    glUniform4f(u_extra_params_, fin.metalness, fin.clearcoat, fin.env_intensity, 0.0f);

    glBindVertexArray(mesh.vao);
    glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, nullptr);
}

void Scene3D::render(const StudioState &state)
{
    if (fbo_ == 0)
        return;
    RenderOptions opts;
    opts.fbo = fbo_;
    opts.width = width_;
    opts.height = height_;
    render_with_options(state, opts);
}

void Scene3D::render_with_options(const StudioState &state, const RenderOptions &opts)
{
    const GLuint target_fbo = (opts.fbo != 0) ? opts.fbo : fbo_;
    const int rw = (opts.width > 0) ? opts.width : width_;
    const int rh = (opts.height > 0) ? opts.height : height_;
    if (target_fbo == 0 || rw <= 0 || rh <= 0)
        return;

    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    glViewport(0, 0, rw, rh);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, opts.transparent ? 0.0f : 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(rw) / static_cast<float>(std::max(rh, 1));
    const float anim_time = opts.seamless_loop ? (opts.loop_phase * 4.0f) : state.elapsed;
    const float loop_angle = opts.loop_phase * kTau;

    // 1. Full-screen background (skipped when exporting transparent alpha)
    if (!opts.transparent)
    {
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glUseProgram(bg_prog_);
        glUniform1i(u_bg_mode_, static_cast<int>(state.bg_mode));
        glUniform1f(u_bg_time_, anim_time);
        glUniform1f(u_bg_aspect_, aspect);
        glUniform3f(u_bg_accent_, state.rim1.x, state.rim1.y, state.rim1.z);
        glBindVertexArray(dummy_vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    // Camera setup (centers subject inside the open left viewport when sidebar is open;
    // pulls back slightly on narrow/square 1:1 exports so wide logos + rings never clip).
    float cam_dist = state.cam_distance;
    if (aspect < 1.45f)
        cam_dist *= (1.50f / std::max(aspect, 0.5f));
    const float panel_shift = cam_dist * 0.198f * state.panel_anim;
    const Vec3 cam_pos = {panel_shift, 0.15f, cam_dist};
    const Vec3 target = {panel_shift, 0.0f, 0.0f};
    const Mat4 proj = Mat4::perspective(radians(42.0f), aspect, 0.1f, 100.0f);
    const Mat4 view = Mat4::look_at(cam_pos, target, {0.0f, 1.0f, 0.0f});

    // 2. Ambient starfield dust (skip in chroma green and transparent cutout modes)
    if (state.show_dust && !opts.transparent && state.bg_mode != BgMode::chroma && dust_count_ > 0)
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_PROGRAM_POINT_SIZE);
        glUseProgram(dust_prog_);
        const float dust_rot =
            opts.seamless_loop ? (std::sin(loop_angle) * 0.12f) : (state.elapsed * 0.04f);
        const Mat4 mvp = proj * view * Mat4::rotation_y(dust_rot);
        glUniformMatrix4fv(u_dust_mvp_, 1, GL_FALSE, mvp.m);
        const float dust_t = opts.seamless_loop ? (loop_angle * 2.0f / 2.2f) : state.elapsed;
        glUniform1f(u_dust_time_, dust_t);
        glBindVertexArray(dust_vao_);
        glDrawArrays(GL_POINTS, 0, dust_count_);
        glDisable(GL_BLEND);
    }

    // 3. Root 3D Pivot Transform
    Mat4 pivot = Mat4::scaling(state.scale);
    if (opts.seamless_loop)
    {
        const float dir = (state.spin_speed >= 0.0f) ? 1.0f : -1.0f;
        const float turns =
            static_cast<float>(std::max(1, static_cast<int>(std::round(std::fabs(state.spin_speed) * 0.9f))));
        const float a = loop_angle;
        if (state.spin_mode == SpinMode::turntable)
        {
            pivot = pivot * Mat4::rotation_x(state.orbit.x + std::sin(a) * 0.035f) *
                    Mat4::rotation_y(state.orbit.y + state.spin_y + dir * a * turns) *
                    Mat4::rotation_z(std::cos(a) * 0.025f);
        }
        else if (state.spin_mode == SpinMode::wobble)
        {
            pivot = pivot * Mat4::rotation_x(state.orbit.x + std::sin(a) * 0.24f) *
                    Mat4::rotation_y(state.orbit.y + state.spin_y + dir * a * turns) *
                    Mat4::rotation_z(std::cos(a) * 0.16f);
        }
        else
        {
            pivot = pivot * Mat4::rotation_x(state.orbit.x + state.spin_x + dir * a) *
                    Mat4::rotation_y(state.orbit.y + state.spin_y + dir * a * turns) *
                    Mat4::rotation_z(state.spin_z + dir * a);
        }
    }
    else if (state.spin_mode == SpinMode::turntable)
    {
        pivot = pivot * Mat4::rotation_x(state.orbit.x + std::sin(state.elapsed * 1.4f) * 0.035f) *
                Mat4::rotation_y(state.orbit.y + state.spin_y) *
                Mat4::rotation_z(std::cos(state.elapsed * 1.1f) * 0.025f);
    }
    else if (state.spin_mode == SpinMode::wobble)
    {
        pivot = pivot * Mat4::rotation_x(state.orbit.x + std::sin(state.elapsed * 2.1f) * 0.24f) *
                Mat4::rotation_y(state.orbit.y + state.spin_y) *
                Mat4::rotation_z(std::cos(state.elapsed * 1.7f) * 0.16f);
    }
    else
    {
        pivot = pivot * Mat4::rotation_x(state.orbit.x + state.spin_x) *
                Mat4::rotation_y(state.orbit.y + state.spin_y) *
                Mat4::rotation_z(state.spin_z);
    }

    // 4. PBR 3D Geometry Pass
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    glUseProgram(pbr_prog_);
    glUniformMatrix4fv(u_proj_, 1, GL_FALSE, proj.m);
    glUniformMatrix4fv(u_view_, 1, GL_FALSE, view.m);
    glUniform3f(u_cam_pos_, cam_pos.x, cam_pos.y, cam_pos.z);
    glUniform3f(u_rim1_, state.rim1.x, state.rim1.y, state.rim1.z);
    glUniform3f(u_rim2_, state.rim2.x, state.rim2.y, state.rim2.z);

    const bool show_text = (state.subject == SubjectMode::text || state.subject == SubjectMode::both);
    const bool show_car = (state.subject == SubjectMode::roadster || state.subject == SubjectMode::both);

    if (show_text)
    {
        Mat4 tm = pivot;
        if (state.subject == SubjectMode::both)
            tm = pivot * Mat4::translation({0.0f, 1.32f, 0.0f}) * Mat4::scaling(0.66f);
        draw_mesh(text_mesh_, tm, MatRole::paint, state, {}, false);
    }

    if (show_car && !roadster_parts_.empty())
    {
        Mat4 car_base = pivot;
        if (state.subject == SubjectMode::both)
            car_base = pivot * Mat4::translation({0.0f, -0.58f, 0.0f}) * Mat4::scaling(0.86f) * roadster_norm_;
        else
            car_base = pivot * Mat4::translation({0.0f, -0.10f, 0.0f}) * Mat4::scaling(1.04f) * roadster_norm_;

        for (const auto &part : roadster_parts_)
        {
            Mat4 pm = car_base;
            if (part.wheel_index >= 0)
            {
                const float wa = opts.seamless_loop ? (loop_angle * 2.0f) : state.wheel_angle;
                pm = car_base * Mat4::translation(part.wheel_pivot) * Mat4::rotation_x(wa);
            }
            draw_mesh(part.mesh, pm, part.role, state, {}, false);
        }
    }

    if (state.show_wings)
        draw_mesh(wings_mesh_, pivot, MatRole::paint, state, {}, false);

    if (state.show_rings)
    {
        const float ra = opts.seamless_loop ? loop_angle : (state.elapsed * 0.35f);
        const Mat4 rm = pivot * Mat4::rotation_z(ra);
        draw_mesh(rings_mesh_, rm, MatRole::paint, state, {}, false);
    }

    if (state.show_stars)
    {
        for (const auto &s : state.stars)
        {
            const float pulse = opts.seamless_loop
                                    ? (0.82f + std::sin(loop_angle * 2.0f + s.phase) * 0.28f)
                                    : (0.82f + std::sin(state.elapsed * 3.4f + s.phase) * 0.28f);
            const float rz = opts.seamless_loop
                                 ? (std::sin(loop_angle + s.phase) * 0.22f)
                                 : (std::sin(state.elapsed * 1.8f + s.phase) * 0.22f);
            const Mat4 sm = pivot * Mat4::translation(s.pos) * Mat4::rotation_z(rz) *
                            Mat4::scaling(s.scale * pulse);
            draw_mesh(star_mesh_, sm, MatRole::star, state, {}, false);
        }
    }

    // Subtle rotating 3D placement cursor preview when placing stars in clean view
    if (!state.panel_open && !state.zen_mode && state.star_cursor_enabled)
    {
        const Mat4 cm = pivot * Mat4::translation(state.cursor_pos) *
                        Mat4::rotation_z(state.elapsed * 2.6f) *
                        Mat4::scaling(state.star_size * 0.58f);
        draw_mesh(star_mesh_, cm, MatRole::star, state, {0.62f, 0.78f, 1.0f}, true);
    }

    // Restore clean GL state before hui::gfx::Renderer composites the frosted glass UI
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace graphix
