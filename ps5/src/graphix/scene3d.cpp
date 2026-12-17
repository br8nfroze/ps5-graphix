// GRAPHIX - OpenGL 4.6 Core 3D PBR scene renderer.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graphix/scene3d.hpp"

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
    // Cyber Grid (flat studio grid + glowing indigo horizon)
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
out vec3 v_local_normal;
out vec2 v_uv;

void main()
{
    vec4 wp = u_model * vec4(a_pos, 1.0);
    v_world_pos = wp.xyz;
    v_world_normal = normalize(u_normal_mat * a_normal);
    v_local_pos = a_pos;
    v_local_normal = normalize(a_normal);
    v_uv = a_uv;
    gl_Position = u_proj * u_view * wp;
}
)";

constexpr const char *kPbrFragment = R"(
in vec3 v_world_pos;
in vec3 v_world_normal;
in vec3 v_local_pos;
in vec3 v_local_normal;
in vec2 v_uv;

uniform vec3 u_cam_pos;
uniform vec3 u_rim1;
uniform vec3 u_rim2;
uniform vec4 u_base_color;    // rgb = paint color, a = roughness
uniform vec4 u_finish_params; // x = finishId (0..11), y = time, z = matRole (0..15), w = holoColorFlag
uniform vec4 u_extra_params;  // x = metalness, y = clearcoat, z = envIntensity, w = dancingDiamondsFlag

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

    // Sharp horizon reflection ribbon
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

    if (role == 14)
    {
        // Faceted VVS brilliant-cut diamond (static object-space facets or animated dancing glints)
        bool dancing = u_extra_params.w > 0.5;
        vec3 R = reflect(-V, N);
        vec3 Rf = refract(-V, N, 0.41);
        vec3 env_r = sample_studio_env(R, 0.025, rim1, rim2);
        vec3 env_i = sample_studio_env(length(Rf) > 0.01 ? Rf : -R, 0.04, rim1, rim2);
        float glint_a = pow(max(dot(N, normalize(vec3(-0.62, 0.58, 0.53))), 0.0), 34.0);
        float glint_b = pow(max(dot(N, normalize(vec3( 0.66, 0.44, 0.61))), 0.0), 34.0);
        float glint_c = pow(max(dot(N, normalize(vec3( 0.08, 0.24, 0.96))), 0.0), 22.0);
        vec3 id_n = dancing ? N : normalize(v_local_normal);
        vec3 id_p = dancing ? v_world_pos : v_local_pos;
        float facet_id = fract(dot(floor(id_n * 14.0 + 0.5), vec3(0.37, 0.61, 0.83)) +
                               dot(floor(id_p * 18.0), vec3(0.19, 0.43, 0.29)));
        float twinkle = dancing ? pow(0.5 + 0.5 * sin(t * 10.0 + facet_id * 43.0), 10.0) : 0.0;
        float fire = (glint_a + glint_b) * 2.4 + pow(1.0 - ndv, 2.8) * 1.5 + twinkle * 2.0;
        vec3 spec_col = hsv2rgb(vec3(fract(facet_id + (1.0 - ndv) * 0.9 + (dancing ? t * 0.30 : 0.0)), 0.72, 1.0));
        vec3 col = env_r * 1.25 + env_i * 0.75 + vec3(3.2, 3.4, 3.9) * (glint_a + glint_b) +
                   vec3(1.15, 1.25, 1.45) * glint_c + vec3(4.2, 4.5, 5.2) * twinkle +
                   spec_col * fire * (dancing ? 0.85 : 0.55) +
                   vec3(0.10, 0.13, 0.20) * (0.25 + 0.75 * facet_id);
        frag_color = vec4(tonemap_aces(col), 1.0);
        return;
    }
    if (role == 15)
    {
        // Flooded VVS micro-pave lettering (locked to letters in Iced mode, twinkling in Dancing mode)
        bool dancing = u_extra_params.w > 0.5;
        vec3 cell = floor(dancing ? (v_world_pos * 46.0) : (v_local_pos * 22.0));
        vec3 rnd = hash33(cell);
        vec3 fn = normalize(N + (rnd - 0.5) * 0.75);
        vec3 R = reflect(-V, fn);
        vec3 env = sample_studio_env(R, 0.04, rim1, rim2);
        vec3 H1 = normalize(V + normalize(vec3(-0.45, 0.55, 0.70)));
        vec3 H2 = normalize(V + normalize(vec3( 0.52, 0.38, 0.76)));
        float spk = pow(max(dot(fn, H1), 0.0), 48.0) + pow(max(dot(fn, H2), 0.0), 48.0);
        float twinkle = dancing ? pow(0.5 + 0.5 * sin(t * 11.5 + rnd.y * 57.0), 9.0) : 0.0;
        float front_fill = 0.55 + 0.45 * ndv;
        float fres = pow(1.0 - ndv, 2.4);
        vec3 fire = hsv2rgb(vec3(fract(rnd.x + (1.0 - ndv) * 0.7 + (dancing ? t * 0.28 : 0.0)), 0.65, 1.0));
        vec3 col = vec3(0.46, 0.50, 0.58) * front_fill + env * 0.85 +
                   vec3(3.6, 3.8, 4.2) * spk + vec3(4.0, 4.3, 4.8) * twinkle +
                   fire * (spk + twinkle * 0.9) * (dancing ? 1.5 : 1.0) +
                   vec3(0.65, 0.75, 1.00) * fres;
        frag_color = vec4(tonemap_aces(col), 1.0);
        return;
    }
    // Special emissive / non-paint car roles
    if (role == 1)
    {
        // High-shine 4-point star sparkle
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

// Procedural Miami Cuban link chain + iced-out diamond-cut pendant plaque.
// Live 3D text (default "GRAPHIX" or any custom word/font) mounts onto the obsidian inlay.
void cuban_add_tri(MeshBuilder &mb, Vec3 a, Vec3 b, Vec3 c, Vec3 hint_out)
{
    Vec3 n = cross(b - a, c - a);
    if (length(n) < 1e-7f)
        return;
    n = normalize(n);
    if (dot(n, hint_out) < 0.0f)
    {
        std::swap(b, c);
        n = -n;
    }
    const auto base = static_cast<std::uint32_t>(mb.verts.size());
    mb.verts.push_back({a, n, {0.0f, 0.0f}});
    mb.verts.push_back({b, n, {1.0f, 0.0f}});
    mb.verts.push_back({c, n, {0.5f, 1.0f}});
    mb.indices.push_back(base);
    mb.indices.push_back(base + 1);
    mb.indices.push_back(base + 2);
}

void cuban_add_quad_out(MeshBuilder &mb, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 hint_out)
{
    Vec3 n = cross(b - a, c - a);
    if (length(n) < 1e-7f)
        n = cross(c - a, d - a);
    if (length(n) < 1e-7f)
        return;
    n = normalize(n);
    if (dot(n, hint_out) < 0.0f)
    {
        std::swap(b, d);
        n = -n;
    }
    mb.add_quad(a, b, c, d, n);
}

void cuban_add_diamond(MeshBuilder &ice, Vec3 pos, Vec3 right, Vec3 up, Vec3 normal,
                       float radius, float height)
{
    constexpr int kSides = 8;
    const float table_r = radius * 0.54f;
    const Vec3 base_c = pos - normal * (height * 0.28f);
    const Vec3 top_c = pos + normal * height;
    Vec3 b_ring[kSides];
    Vec3 t_ring[kSides];
    for (int k = 0; k < kSides; ++k)
    {
        const float a = static_cast<float>(k) / static_cast<float>(kSides) * kTau;
        const Vec3 dir = right * std::cos(a) + up * std::sin(a);
        b_ring[k] = base_c + dir * radius;
        t_ring[k] = top_c + dir * table_r;
    }
    for (int k = 0; k < kSides; ++k)
    {
        const int kn = (k + 1) % kSides;
        const Vec3 mid = (b_ring[k] + b_ring[kn]) * 0.5f;
        const Vec3 out_hint = normalize((mid - base_c) + normal * (radius * 0.9f));
        cuban_add_quad_out(ice, b_ring[k], b_ring[kn], t_ring[kn], t_ring[k], out_hint);
        cuban_add_tri(ice, top_c, t_ring[k], t_ring[kn], normal);
    }
}

void cuban_make_chamfer_oct(float hw, float hh, float corner, Vec2 out[8])
{
    const float c = clampf(corner, 0.0f, std::min(hw, hh) * 0.85f);
    out[0] = { hw - c,  hh};
    out[1] = {-hw + c,  hh};
    out[2] = {-hw,      hh - c};
    out[3] = {-hw,     -hh + c};
    out[4] = {-hw + c, -hh};
    out[5] = { hw - c, -hh};
    out[6] = { hw,     -hh + c};
    out[7] = { hw,      hh - c};
}

void cuban_add_beveled_box(MeshBuilder &mb, Vec3 center, Vec3 ax, Vec3 ay, Vec3 az,
                           float hx, float hy, float hz, float bev)
{
    const float b = clampf(bev, 0.002f, std::min({hx, hy, hz}) * 0.45f);
    Vec2 p_full[8];
    Vec2 p_in[8];
    cuban_make_chamfer_oct(hx, hy, b, p_full);
    cuban_make_chamfer_oct(hx - b, hy - b, b * 0.45f, p_in);
    const float zs[4] = {-hz, -hz + b, hz - b, hz};
    auto to_w = [&](Vec2 p, float z) { return center + ax * p.x + ay * p.y + az * z; };
    Vec3 ring[4][8];
    for (int s = 0; s < 4; ++s)
    {
        const Vec2 *src = (s == 0 || s == 3) ? p_in : p_full;
        for (int k = 0; k < 8; ++k)
            ring[s][k] = to_w(src[k], zs[s]);
    }
    for (int s = 0; s < 3; ++s)
    {
        for (int k = 0; k < 8; ++k)
        {
            const int kn = (k + 1) % 8;
            const Vec3 mid = (ring[s][k] + ring[s][kn] + ring[s + 1][k] + ring[s + 1][kn]) * 0.25f;
            cuban_add_quad_out(mb, ring[s][k], ring[s][kn], ring[s + 1][kn], ring[s + 1][k],
                               mid - center);
        }
    }
    const Vec3 back_c = center - az * hz;
    const Vec3 front_c = center + az * hz;
    for (int k = 0; k < 8; ++k)
    {
        const int kn = (k + 1) % 8;
        cuban_add_tri(mb, back_c, ring[0][kn], ring[0][k], -az);
        cuban_add_tri(mb, front_c, ring[3][k], ring[3][kn], az);
    }
}

void cuban_add_link(MeshBuilder &metal, MeshBuilder &ice, Vec3 center, Vec3 T, Vec3 S, Vec3 F,
                    bool add_pave)
{
    // Diamond-cut flat-filed Miami Cuban stadium ring with subtle helical curb twist.
    constexpr int kSegU = 22;
    constexpr int kSegV = 8;
    constexpr float kStraight = 0.036f; // half straight span along T (tight chunky Miami Cuban)
    constexpr float kEndR = 0.098f;     // semicircular end radius along S/T
    constexpr float kRadXY = 0.060f;    // extra-chunky heavy wire width
    constexpr float kRadZ = 0.044f;     // diamond-cut flattened thickness

    // Flat-filed top & bottom chamfered octagon cross-section: (radial_out, z_front).
    static constexpr Vec2 kProf[kSegV] = {
        { 1.00f,  0.42f}, { 0.56f,  1.00f}, {-0.56f,  1.00f}, {-1.00f,  0.42f},
        {-1.00f, -0.42f}, {-0.56f, -1.00f}, { 0.56f, -1.00f}, { 1.00f, -0.42f},
    };
    static constexpr Vec2 kProfN[kSegV] = {
        { 0.707f,  0.707f}, { 0.000f,  1.000f}, {-0.707f,  0.707f}, {-1.000f,  0.000f},
        {-0.707f, -0.707f}, { 0.000f, -1.000f}, { 0.707f, -0.707f}, { 1.000f,  0.000f},
    };

    const float semi = kPi * kEndR;
    const float str = 2.0f * kStraight;
    const float perim = 2.0f * (semi + str);
    Vec3 spine[kSegU];
    Vec3 rad_out[kSegU];
    for (int i = 0; i < kSegU; ++i)
    {
        float d = static_cast<float>(i) / static_cast<float>(kSegU) * perim;
        float lu = 0.0f, lv = 0.0f, nu = 1.0f, nv = 0.0f;
        if (d < semi)
        {
            const float a = -kPi * 0.5f + (d / semi) * kPi;
            nu = std::cos(a);
            nv = std::sin(a);
            lu = kStraight + kEndR * nu;
            lv = kEndR * nv;
        }
        else if (d < semi + str)
        {
            const float q = (d - semi) / str;
            lu = kStraight - q * str;
            lv = kEndR;
            nu = 0.0f;
            nv = 1.0f;
        }
        else if (d < 2.0f * semi + str)
        {
            const float a = kPi * 0.5f + ((d - semi - str) / semi) * kPi;
            nu = std::cos(a);
            nv = std::sin(a);
            lu = -kStraight + kEndR * nu;
            lv = kEndR * nv;
        }
        else
        {
            const float q = (d - 2.0f * semi - str) / str;
            lu = -kStraight + q * str;
            lv = -kEndR;
            nu = 0.0f;
            nv = -1.0f;
        }
        // Subtle saddle curb twist so adjacent angled links nest tightly together.
        const float lw = 0.020f * (lu / (kStraight + kEndR)) * (lv / kEndR);
        spine[i] = center + T * lu + S * lv + F * lw;
        rad_out[i] = normalize(T * nu + S * nv);
    }

    // Creased facet strips along the 8-gon bevels so diamond-cut flat tops & bevels gleam.
    for (int v = 0; v < kSegV; ++v)
    {
        const int vn = (v + 1) % kSegV;
        const auto base = static_cast<std::uint32_t>(metal.verts.size());
        for (int i = 0; i <= kSegU; ++i)
        {
            const int ii = i % kSegU;
            const Vec3 rdir = rad_out[ii];
            const Vec3 p0 = spine[ii] + rdir * (kProf[v].x * kRadXY) + F * (kProf[v].y * kRadZ);
            const Vec3 p1 = spine[ii] + rdir * (kProf[vn].x * kRadXY) + F * (kProf[vn].y * kRadZ);
            const Vec3 n = normalize(rdir * (kProfN[v].x / kRadXY) + F * (kProfN[v].y / kRadZ));
            const float u_tc = static_cast<float>(i) / static_cast<float>(kSegU);
            metal.verts.push_back({p0, n, {u_tc, static_cast<float>(v) / kSegV}});
            metal.verts.push_back({p1, n, {u_tc, static_cast<float>(v + 1) / kSegV}});
        }
        for (int i = 0; i < kSegU; ++i)
        {
            const auto a = base + static_cast<std::uint32_t>(i * 2);
            const auto b = a + 1;
            const auto c = a + 3;
            const auto d = a + 2;
            metal.indices.push_back(a); metal.indices.push_back(d); metal.indices.push_back(c);
            metal.indices.push_back(a); metal.indices.push_back(c); metal.indices.push_back(b);
        }
    }

    if (add_pave)
    {
        // Tight micro-pave VVS cluster along the proud exposed front arch of each Cuban link.
        const float arc_angles[5] = {-0.96f, -0.48f, 0.0f, 0.48f, 0.96f};
        for (float a : arc_angles)
        {
            const float lu = kStraight + kEndR * std::cos(a);
            const float lv = kEndR * std::sin(a);
            const float lw = 0.020f * (lu / (kStraight + kEndR)) * (lv / kEndR) + kRadZ * 0.94f;
            const Vec3 dp = center + T * lu + S * lv + F * lw;
            cuban_add_diamond(ice, dp, T, S, F, 0.026f, 0.021f);
        }
    }
}

void build_cuban_chain(MeshBuilder &metal, MeshBuilder &inlay, MeshBuilder &ice)
{
    metal.verts.clear();
    metal.indices.clear();
    inlay.verts.clear();
    inlay.indices.clear();
    ice.verts.clear();
    ice.indices.clear();

    // 1. Classic 22-inch heavy-pendant V-taper necklace drape (t=0 top clasp, t=0.5 bottom bail).
    auto neck_pt = [](float t) -> Vec3 {
        const float th = t * kTau;
        const float drop = 0.5f * (1.0f - std::cos(th));
        const float x = 0.98f * std::sin(th) * (1.0f - 0.24f * drop);
        const float y = 0.72f + 1.06f * std::cos(th) - 0.14f * drop * drop;
        const float z = -0.24f + 0.44f * drop;
        return {x, y, z};
    };

    constexpr int kSamples = 1024;
    std::vector<float> arc(kSamples + 1, 0.0f);
    Vec3 prev = neck_pt(0.0f);
    for (int i = 1; i <= kSamples; ++i)
    {
        const Vec3 cur = neck_pt(static_cast<float>(i) / static_cast<float>(kSamples));
        arc[static_cast<std::size_t>(i)] = arc[static_cast<std::size_t>(i - 1)] + length(cur - prev);
        prev = cur;
    }
    const float total_len = arc[kSamples];
    auto t_at_s = [&](float s) -> float {
        s = std::fmod(s, total_len);
        if (s < 0.0f)
            s += total_len;
        int lo = 0, hi = kSamples;
        while (lo + 1 < hi)
        {
            const int mid = (lo + hi) / 2;
            if (arc[static_cast<std::size_t>(mid)] <= s)
                lo = mid;
            else
                hi = mid;
        }
        const float span = std::max(arc[static_cast<std::size_t>(hi)] -
                                        arc[static_cast<std::size_t>(lo)], 1e-6f);
        const float frac = (s - arc[static_cast<std::size_t>(lo)]) / span;
        return (static_cast<float>(lo) + frac) / static_cast<float>(kSamples);
    };

    constexpr int kLinks = 44;
    const float pitch_rad = radians(22.0f);
    const float cp = std::cos(pitch_rad);
    const float sp = std::sin(pitch_rad);
    for (int i = 1; i < kLinks; ++i)
    {
        const float s = (static_cast<float>(i) / static_cast<float>(kLinks)) * total_len;
        const float t = t_at_s(s);
        const Vec3 p = neck_pt(t);
        const Vec3 T = normalize(neck_pt(t_at_s(s + 0.01f)) - neck_pt(t_at_s(s - 0.01f)));
        const Vec3 front_ref = normalize({p.x * 0.24f, (p.y - 0.65f) * 0.14f, 1.0f});
        const Vec3 F0 = normalize(front_ref - T * dot(front_ref, T));
        const Vec3 S0 = normalize(cross(F0, T));

        // Pitch each link consistently in the curb direction + slight alternating roll to interlock.
        const Vec3 Tp = normalize(T * cp + F0 * sp);
        const Vec3 Fp = normalize(F0 * cp - T * sp);
        const float roll = radians((i % 2 == 0) ? 10.0f : -10.0f);
        const float cr = std::cos(roll);
        const float sr = std::sin(roll);
        const Vec3 Fl = normalize(Fp * cr + S0 * sr);
        const Vec3 Sl = normalize(S0 * cr - Fp * sr);
        const bool inside_bail = (std::abs(i - kLinks / 2) <= 1);
        cuban_add_link(metal, ice, p, Tp, Sl, Fl, !inside_bail);
    }

    // 2. Top diamond-cut box-lock clasp + twin safety latches.
    const Vec3 clasp_p = neck_pt(0.0f);
    const Vec3 c_ax = {1.0f, 0.0f, 0.0f};
    const Vec3 c_az = normalize({0.0f, 0.18f, 1.0f});
    const Vec3 c_ay = normalize(cross(c_az, c_ax));
    cuban_add_beveled_box(metal, clasp_p, c_ax, c_ay, c_az, 0.24f, 0.155f, 0.072f, 0.026f);
    cuban_add_beveled_box(metal, clasp_p + c_ay * 0.165f - c_ax * 0.08f, c_ax, c_ay, c_az,
                          0.055f, 0.026f, 0.026f, 0.008f);
    cuban_add_beveled_box(metal, clasp_p - c_ay * 0.165f + c_ax * 0.08f, c_ax, c_ay, c_az,
                          0.055f, 0.026f, 0.026f, 0.008f);
    for (int k = -2; k <= 2; ++k)
    {
        cuban_add_diamond(ice, clasp_p + c_ax * (static_cast<float>(k) * 0.078f) + c_az * 0.070f,
                          c_ax, c_ay, c_az, 0.026f, 0.018f);
    }

    // 3. Heavy iced-out curved VVS hanger bail wrapping the bottom chain drop.
    constexpr int kBailSegs = 20;
    const Vec3 bail_c = {0.0f, -0.45f, 0.19f};
    const float bail_ry = 0.245f;
    const float bail_rz = 0.145f;
    const float bail_hw = 0.215f;
    const float bail_ht = 0.046f;
    static constexpr Vec2 kBailProf[8] = {
        { 1.00f,  0.46f}, { 0.72f,  1.00f}, {-0.72f,  1.00f}, {-1.00f,  0.46f},
        {-1.00f, -0.46f}, {-0.72f, -1.00f}, { 0.72f, -1.00f}, { 1.00f, -0.46f},
    };
    static constexpr Vec2 kBailN[8] = {
        { 0.707f,  0.707f}, { 0.000f,  1.000f}, {-0.707f,  0.707f}, {-1.000f,  0.000f},
        {-0.707f, -0.707f}, { 0.000f, -1.000f}, { 0.707f, -0.707f}, { 1.000f,  0.000f},
    };
    for (int v = 0; v < 8; ++v)
    {
        const int vn = (v + 1) % 8;
        const auto base = static_cast<std::uint32_t>(metal.verts.size());
        for (int i = 0; i <= kBailSegs; ++i)
        {
            const float a = static_cast<float>(i) / static_cast<float>(kBailSegs) * kTau;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            // Slightly tapered toward the bottom connector for classic jeweler bail silhouette.
            const float w_scale = lerpf(0.78f, 1.06f, 0.5f * (sa + 1.0f));
            const Vec3 cp_pt = {0.0f, bail_c.y + bail_ry * sa, bail_c.z + bail_rz * ca};
            const Vec3 out_r = normalize({0.0f, sa / bail_ry, ca / bail_rz});
            const Vec3 p0 = {kBailProf[v].x * bail_hw * w_scale,
                             cp_pt.y + out_r.y * (kBailProf[v].y * bail_ht),
                             cp_pt.z + out_r.z * (kBailProf[v].y * bail_ht)};
            const Vec3 p1 = {kBailProf[vn].x * bail_hw * w_scale,
                             cp_pt.y + out_r.y * (kBailProf[vn].y * bail_ht),
                             cp_pt.z + out_r.z * (kBailProf[vn].y * bail_ht)};
            const Vec3 n = normalize({kBailN[v].x, out_r.y * kBailN[v].y, out_r.z * kBailN[v].y});
            const float u_tc = static_cast<float>(i) / static_cast<float>(kBailSegs);
            metal.verts.push_back({p0, n, {u_tc, static_cast<float>(v) / 8.0f}});
            metal.verts.push_back({p1, n, {u_tc, static_cast<float>(v + 1) / 8.0f}});
        }
        for (int i = 0; i < kBailSegs; ++i)
        {
            const auto a = base + static_cast<std::uint32_t>(i * 2);
            metal.indices.push_back(a); metal.indices.push_back(a + 2); metal.indices.push_back(a + 3);
            metal.indices.push_back(a); metal.indices.push_back(a + 3); metal.indices.push_back(a + 1);
        }
    }
    // 3x5 diamond pave grid across the front curved face of the bail.
    for (int row = 0; row < 5; ++row)
    {
        const float a = lerpf(-0.92f, 0.92f, static_cast<float>(row) / 4.0f);
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        const float w_scale = lerpf(0.78f, 1.06f, 0.5f * (sa + 1.0f));
        const Vec3 out_r = normalize({0.0f, sa / bail_ry, ca / bail_rz});
        const Vec3 tang_y = normalize(cross({1.0f, 0.0f, 0.0f}, out_r));
        const Vec3 base_p = {0.0f, bail_c.y + bail_ry * sa, bail_c.z + bail_rz * ca};
        for (int col = -1; col <= 1; ++col)
        {
            const Vec3 dp = base_p + Vec3{static_cast<float>(col) * 0.095f * w_scale, 0.0f, 0.0f} +
                            out_r * (bail_ht * 0.94f);
            cuban_add_diamond(ice, dp, {1.0f, 0.0f, 0.0f}, tang_y, out_r, 0.036f, 0.027f);
        }
    }

    // Sturdy jump ring & top lug cleanly seated above the medallion bezel (zero clip-through).
    const Mat4 jr_xf = Mat4::translation({0.0f, -0.71f, 0.20f}) * Mat4::rotation_y(kPi * 0.5f);
    metal.build_torus(0.068f, 0.030f, 18, 10, jr_xf);
    cuban_add_beveled_box(metal, {0.0f, -0.785f, 0.20f}, {1.0f, 0.0f, 0.0f},
                          {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.16f, 0.048f, 0.068f, 0.016f);

    // 4. Custom chamfered-octagon GRAPHIX medallion pendant plaque.
    const float py = -1.29f;
    const float z_front = 0.295f;
    const float z_inlay = 0.252f;
    const float z_back = 0.105f;
    const float z_back_rec = 0.128f;
    const float bev = 0.030f;

    Vec2 o_out[8], o_lip[8], i_lip[8], o_mid[8];
    cuban_make_chamfer_oct(1.36f, 0.49f, 0.18f, o_out);
    cuban_make_chamfer_oct(1.36f - bev, 0.49f - bev, 0.18f - bev * 0.55f, o_lip);
    cuban_make_chamfer_oct(1.17f, 0.32f, 0.11f, i_lip);
    cuban_make_chamfer_oct(1.25f, 0.39f, 0.135f, o_mid);

    auto P3 = [&](Vec2 p, float z) -> Vec3 { return {p.x, py + p.y, z}; };
    const Vec3 p_center = {0.0f, py, (z_front + z_back) * 0.5f};

    for (int k = 0; k < 8; ++k)
    {
        const int kn = (k + 1) % 8;
        const Vec2 m2 = (o_out[k] + o_out[kn]) * 0.5f;
        const Vec2 out2 = m2 * (1.0f / std::max(length(m2), 1e-6f));
        const Vec3 out3 = {out2.x, out2.y, 0.0f};

        // Front flat diamond bezel rim
        cuban_add_quad_out(metal, P3(i_lip[k], z_front), P3(o_lip[k], z_front),
                           P3(o_lip[kn], z_front), P3(i_lip[kn], z_front), {0.0f, 0.0f, 1.0f});
        // Inner vertical cavity wall dropping to obsidian inlay
        cuban_add_quad_out(metal, P3(i_lip[k], z_inlay), P3(i_lip[k], z_front),
                           P3(i_lip[kn], z_front), P3(i_lip[kn], z_inlay), -out3);
        // Outer front 45-deg chamfer
        cuban_add_quad_out(metal, P3(o_lip[k], z_front), P3(o_out[k], z_front - bev),
                           P3(o_out[kn], z_front - bev), P3(o_lip[kn], z_front),
                           normalize(out3 + Vec3{0.0f, 0.0f, 1.0f}));
        // Outer vertical band
        cuban_add_quad_out(metal, P3(o_out[k], z_front - bev), P3(o_out[k], z_back + bev),
                           P3(o_out[kn], z_back + bev), P3(o_out[kn], z_front - bev), out3);
        // Outer rear 45-deg chamfer
        cuban_add_quad_out(metal, P3(o_out[k], z_back + bev), P3(o_lip[k], z_back),
                           P3(o_lip[kn], z_back), P3(o_out[kn], z_back + bev),
                           normalize(out3 + Vec3{0.0f, 0.0f, -1.0f}));
        // Rear solid stepped gallery border & recessed solid backplate
        cuban_add_quad_out(metal, P3(o_lip[k], z_back), P3(i_lip[k], z_back),
                           P3(i_lip[kn], z_back), P3(o_lip[kn], z_back), {0.0f, 0.0f, -1.0f});
        cuban_add_quad_out(metal, P3(i_lip[k], z_back), P3(i_lip[k], z_back_rec),
                           P3(i_lip[kn], z_back_rec), P3(i_lip[kn], z_back), -out3);
        cuban_add_tri(metal, {0.0f, py, z_back_rec}, P3(i_lip[kn], z_back_rec),
                      P3(i_lip[k], z_back_rec), {0.0f, 0.0f, -1.0f});

        // Glossy smoked obsidian enamel front inlay (slightly expanded by 0.004 to avoid seams)
        const Vec2 e0 = i_lip[k] * 1.004f;
        const Vec2 e1 = i_lip[kn] * 1.004f;
        cuban_add_tri(inlay, {0.0f, py, z_inlay}, P3(e0, z_inlay), P3(e1, z_inlay),
                      {0.0f, 0.0f, 1.0f});
    }
    (void)p_center;

    // 5. Tightly packed prong-set VVS diamond halo around the pendant bezel (accented corners).
    for (int k = 0; k < 8; ++k)
    {
        const Vec2 a = o_mid[k];
        const Vec2 b = o_mid[(k + 1) % 8];
        const float seg_len = length(b - a);
        const int count = std::max(1, static_cast<int>(std::round(seg_len / 0.092f)));
        for (int j = 0; j < count; ++j)
        {
            const float f = static_cast<float>(j) / static_cast<float>(count);
            const Vec2 q = a + (b - a) * f;
            const bool is_corner = (j == 0);
            const float r = is_corner ? 0.050f : 0.043f;
            const float h = is_corner ? 0.034f : 0.029f;
            cuban_add_diamond(ice, {q.x, py + q.y, z_front - 0.002f},
                              {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, r, h);
        }
    }
}

void recompute_smooth_normals(MeshBuilder &mb, std::size_t v_start, std::size_t i_start)
{
    for (std::size_t v = v_start; v < mb.verts.size(); ++v)
        mb.verts[v].normal = {0.0f, 0.0f, 0.0f};
    for (std::size_t i = i_start; i + 2 < mb.indices.size(); i += 3)
    {
        const auto ia = mb.indices[i];
        const auto ib = mb.indices[i + 1];
        const auto ic = mb.indices[i + 2];
        const Vec3 fn = cross(mb.verts[ib].pos - mb.verts[ia].pos,
                              mb.verts[ic].pos - mb.verts[ia].pos);
        mb.verts[ia].normal = mb.verts[ia].normal + fn;
        mb.verts[ib].normal = mb.verts[ib].normal + fn;
        mb.verts[ic].normal = mb.verts[ic].normal + fn;
    }
    for (std::size_t v = v_start; v < mb.verts.size(); ++v)
        mb.verts[v].normal = normalize(mb.verts[v].normal);
}

// Sculptural smooth inflated 3D Puffy Heart (welded seam & equator for silky studio reflections).
void build_puffy_heart(MeshBuilder &mb)
{
    mb.verts.clear();
    mb.indices.clear();

    constexpr int kSegU = 84;
    constexpr int kSegV = 22;
    const Vec2 center = {0.0f, 0.06f};

    std::vector<Vec2> rim(kSegU);
    std::vector<float> z_mod(kSegU);
    for (int i = 0; i < kSegU; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(kSegU) * kTau;
        const float su = std::sin(u);
        const float cu = std::cos(u);
        const float hx = 16.0f * su * su * su;
        const float hy = 13.0f * cu - 5.0f * std::cos(2.0f * u) -
                         2.0f * std::cos(3.0f * u) - std::cos(4.0f * u);
        rim[static_cast<std::size_t>(i)] = {hx * 0.118f, (hy + 2.1f) * 0.118f};
        // Graceful dip at the top cleft (u=0) and gentle taper toward the lower tip (u=pi).
        const float sh = std::sin(u * 0.5f);
        const float ch = std::cos(u * 0.5f);
        const float cleft = 0.58f + 0.42f * (1.0f - std::exp(-sh * sh * 14.0f));
        const float tip = 0.72f + 0.28f * (1.0f - std::exp(-ch * ch * 10.0f));
        z_mod[static_cast<std::size_t>(i)] = cleft * tip;
    }

    // Inflate as a physically exact soap-bubble / Poisson membrane (laplacian(u) = -1, u = 0 on rim,
    // z ~ u^0.55) on a 96x96 grid so the heart is C-infinity smooth with ZERO medial-axis crease!
    constexpr int kG = 96;
    const float gx0 = -2.10f, gx1 = 2.10f, gy0 = -1.95f, gy1 = 1.95f;
    auto in_heart = [&](float x, float y) -> bool {
        bool inside = false;
        for (int i = 0, j = kSegU - 1; i < kSegU; j = i++)
        {
            const Vec2 &a = rim[static_cast<std::size_t>(i)];
            const Vec2 &b = rim[static_cast<std::size_t>(j)];
            if (((a.y > y) != (b.y > y)) &&
                (x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x))
                inside = !inside;
        }
        return inside;
    };
    std::vector<std::uint8_t> mask(kG * kG, 0);
    std::vector<float> field(kG * kG, 0.0f);
    for (int gy = 1; gy < kG - 1; ++gy)
    {
        const float y = lerpf(gy0, gy1, static_cast<float>(gy) / (kG - 1));
        for (int gx = 1; gx < kG - 1; ++gx)
        {
            const float x = lerpf(gx0, gx1, static_cast<float>(gx) / (kG - 1));
            if (in_heart(x, y))
                mask[static_cast<std::size_t>(gy * kG + gx)] = 1;
        }
    }
    const float omega = 1.82f;
    for (int it = 0; it < 140; ++it)
    {
        for (int gy = 1; gy < kG - 1; ++gy)
        {
            for (int gx = 1; gx < kG - 1; ++gx)
            {
                const std::size_t id = static_cast<std::size_t>(gy * kG + gx);
                if (!mask[id])
                    continue;
                const float target = 0.25f * (field[id - 1] + field[id + 1] +
                                              field[id - kG] + field[id + kG] + 1.0f);
                field[id] += omega * (target - field[id]);
            }
        }
    }
    float f_max = 1e-4f;
    for (float v : field)
        f_max = std::max(f_max, v);

    const float z_max = 0.98f;
    auto heart_z = [&](Vec2 p) -> float {
        const float fx = clampf((p.x - gx0) / (gx1 - gx0), 0.0f, 1.0f) * (kG - 1);
        const float fy = clampf((p.y - gy0) / (gy1 - gy0), 0.0f, 1.0f) * (kG - 1);
        const int x0 = std::min(static_cast<int>(fx), kG - 2);
        const int y0 = std::min(static_cast<int>(fy), kG - 2);
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);
        const float v00 = field[static_cast<std::size_t>(y0 * kG + x0)];
        const float v10 = field[static_cast<std::size_t>(y0 * kG + x0 + 1)];
        const float v01 = field[static_cast<std::size_t>((y0 + 1) * kG + x0)];
        const float v11 = field[static_cast<std::size_t>((y0 + 1) * kG + x0 + 1)];
        const float u = lerpf(lerpf(v00, v10, tx), lerpf(v01, v11, tx), ty);
        const float s = clampf(u / f_max, 0.0f, 1.0f);
        return z_max * std::pow(s, 0.56f);
    };

    // Shared vertices: front center (0), front rings 1..kSegV-1, shared equator kSegV,
    // back rings kSegV-1..1, back center (last).
    mb.verts.push_back({{center.x, center.y, heart_z(center)}, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}});
    auto front_ring = [&](int r, int u) -> std::uint32_t {
        if (r == 0)
            return 0u;
        return 1u + static_cast<std::uint32_t>((r - 1) * kSegU + (u % kSegU));
    };
    for (int r = 1; r <= kSegV; ++r)
    {
        const float t = static_cast<float>(r) / static_cast<float>(kSegV);
        const float tr = 1.0f - std::pow(1.0f - t, 1.35f);
        for (int i = 0; i < kSegU; ++i)
        {
            const Vec2 p = center + (rim[static_cast<std::size_t>(i)] - center) * tr;
            const float z = (r == kSegV) ? 0.0f : heart_z(p);
            mb.verts.push_back({{p.x, p.y, z},
                                {0.0f, 0.0f, 1.0f},
                                {p.x * 0.25f + 0.5f, p.y * 0.25f + 0.5f}});
        }
    }

    const auto back_base = static_cast<std::uint32_t>(mb.verts.size());
    for (int r = 1; r < kSegV; ++r)
    {
        for (int i = 0; i < kSegU; ++i)
        {
            const Vec3 &fp = mb.verts[front_ring(r, i)].pos;
            mb.verts.push_back({{fp.x, fp.y, -fp.z},
                                {0.0f, 0.0f, -1.0f},
                                {fp.x * 0.25f + 0.5f, fp.y * 0.25f + 0.5f}});
        }
    }
    const auto back_center = static_cast<std::uint32_t>(mb.verts.size());
    mb.verts.push_back({{center.x, center.y, -mb.verts[0].pos.z}, {0.0f, 0.0f, -1.0f}, {0.5f, 0.5f}});

    auto back_ring = [&](int r, int u) -> std::uint32_t {
        if (r == 0)
            return back_center;
        if (r == kSegV)
            return front_ring(kSegV, u);
        return back_base + static_cast<std::uint32_t>((r - 1) * kSegU + (u % kSegU));
    };

    // Note: H(u) is clockwise in XY, so (0, in, i) and (fa, fb, fc) both point strictly +Z.
    for (int i = 0; i < kSegU; ++i)
    {
        const int in = (i + 1) % kSegU;
        mb.indices.push_back(0u);
        mb.indices.push_back(front_ring(1, in));
        mb.indices.push_back(front_ring(1, i));
        mb.indices.push_back(back_center);
        mb.indices.push_back(back_ring(1, i));
        mb.indices.push_back(back_ring(1, in));
    }
    for (int r = 1; r < kSegV; ++r)
    {
        for (int i = 0; i < kSegU; ++i)
        {
            const int in = (i + 1) % kSegU;
            const auto fa = front_ring(r, i), fb = front_ring(r, in);
            const auto fc = front_ring(r + 1, in), fd = front_ring(r + 1, i);
            mb.indices.push_back(fa); mb.indices.push_back(fb); mb.indices.push_back(fc);
            mb.indices.push_back(fa); mb.indices.push_back(fc); mb.indices.push_back(fd);

            const auto ba = back_ring(r, i), bb = back_ring(r, in);
            const auto bc = back_ring(r + 1, in), bd = back_ring(r + 1, i);
            mb.indices.push_back(ba); mb.indices.push_back(bc); mb.indices.push_back(bb);
            mb.indices.push_back(ba); mb.indices.push_back(bd); mb.indices.push_back(bc);
        }
    }
    (void)z_mod;
    recompute_smooth_normals(mb, 0, 0);
}

void add_lathe_y(MeshBuilder &mb, const std::vector<Vec2> &rz_pts, int radial)
{
    // rz_pts: {y, radius} from bottom pole to top pole.
    const std::size_t v0 = mb.verts.size();
    const std::size_t i0 = mb.indices.size();
    const int n = static_cast<int>(rz_pts.size());
    for (int i = 0; i < n; ++i)
    {
        const float y = rz_pts[static_cast<std::size_t>(i)].x;
        const float r = std::max(rz_pts[static_cast<std::size_t>(i)].y, 0.002f);
        for (int j = 0; j < radial; ++j)
        {
            const float a = static_cast<float>(j) / static_cast<float>(radial) * kTau;
            mb.verts.push_back({{r * std::cos(a), y, r * std::sin(a)},
                                {std::cos(a), 0.0f, std::sin(a)},
                                {static_cast<float>(j) / radial, static_cast<float>(i) / (n - 1)}});
        }
    }
    for (int i = 0; i < n - 1; ++i)
    {
        for (int j = 0; j < radial; ++j)
        {
            const int jn = (j + 1) % radial;
            const auto a = static_cast<std::uint32_t>(v0 + i * radial + j);
            const auto b = static_cast<std::uint32_t>(v0 + i * radial + jn);
            const auto c = static_cast<std::uint32_t>(v0 + (i + 1) * radial + jn);
            const auto d = static_cast<std::uint32_t>(v0 + (i + 1) * radial + j);
            mb.indices.push_back(a); mb.indices.push_back(d); mb.indices.push_back(c);
            mb.indices.push_back(a); mb.indices.push_back(c); mb.indices.push_back(b);
        }
    }
    recompute_smooth_normals(mb, v0, i0);
}

void add_closed_tube(MeshBuilder &mb, const std::vector<Vec3> &pts, float radius, int radial)
{
    const int n = static_cast<int>(pts.size());
    if (n < 3)
        return;
    const std::size_t v0 = mb.verts.size();
    const std::size_t i0 = mb.indices.size();
    Vec3 norm = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < n; ++i)
    {
        const Vec3 t = normalize(pts[static_cast<std::size_t>((i + 1) % n)] -
                                 pts[static_cast<std::size_t>((i - 1 + n) % n)]);
        Vec3 n_proj = norm - t * dot(norm, t);
        if (length(n_proj) < 1e-4f)
            n_proj = cross(t, Vec3{0.0f, 1.0f, 0.0f});
        norm = normalize(n_proj);
        const Vec3 bn = normalize(cross(t, norm));
        for (int j = 0; j < radial; ++j)
        {
            const float a = static_cast<float>(j) / static_cast<float>(radial) * kTau;
            const Vec3 dir = normalize(norm * std::cos(a) + bn * std::sin(a));
            mb.verts.push_back({pts[static_cast<std::size_t>(i)] + dir * radius, dir,
                                {static_cast<float>(i) / n, static_cast<float>(j) / radial}});
        }
    }
    for (int i = 0; i < n; ++i)
    {
        const int in = (i + 1) % n;
        for (int j = 0; j < radial; ++j)
        {
            const int jn = (j + 1) % radial;
            const auto a = static_cast<std::uint32_t>(v0 + i * radial + j);
            const auto b = static_cast<std::uint32_t>(v0 + in * radial + j);
            const auto c = static_cast<std::uint32_t>(v0 + in * radial + jn);
            const auto d = static_cast<std::uint32_t>(v0 + i * radial + jn);
            mb.indices.push_back(a); mb.indices.push_back(b); mb.indices.push_back(c);
            mb.indices.push_back(a); mb.indices.push_back(c); mb.indices.push_back(d);
        }
    }
    recompute_smooth_normals(mb, v0, i0);
}

void build_butterfly_wing_side(MeshBuilder &wing, MeshBuilder &veins, MeshBuilder &ice, int side)
{
    wing.verts.clear(); wing.indices.clear();
    veins.verts.clear(); veins.indices.clear();
    ice.verts.clear(); ice.indices.clear();
    const float sx = static_cast<float>(side);

    auto sample_closed_cr = [](const std::vector<Vec2> &ctrl, int count) {
        std::vector<Vec2> out;
        out.reserve(static_cast<std::size_t>(count));
        const int n = static_cast<int>(ctrl.size());
        for (int i = 0; i < count; ++i)
        {
            const float f = static_cast<float>(i) / static_cast<float>(count) * static_cast<float>(n);
            const int k = static_cast<int>(std::floor(f)) % n;
            const float t = f - std::floor(f);
            auto at = [&](int idx) {
                const Vec2 &p = ctrl[static_cast<std::size_t>((idx % n + n) % n)];
                return Vec3{p.x, p.y, 0.0f};
            };
            const Vec3 p = MeshBuilder::catmull_rom(at(k - 1), at(k), at(k + 1), at(k + 2), t);
            out.push_back({p.x, p.y});
        }
        return out;
    };

    auto camber = [](float x_abs, float y, float z_bias) {
        const float u = clampf(x_abs / 2.66f, 0.0f, 1.0f);
        return 0.24f * std::sin(u * kPi * 0.80f) - 0.045f * (y - 0.25f) + z_bias;
    };

    auto emit_wing_lobe = [&](const std::vector<Vec2> &ctrl, Vec2 anchor, float max_t,
                              float z_bias, float rim_r, int diamond_stride, int d_start, int d_end) {
        constexpr int kSegU = 72;
        constexpr int kSegV = 12;
        const std::vector<Vec2> rim = sample_closed_cr(ctrl, kSegU);
        const std::size_t v0 = wing.verts.size();
        const std::size_t i0 = wing.indices.size();

        auto pt3 = [&](Vec2 p, float dz) -> Vec3 {
            return {p.x * sx, p.y, camber(p.x, p.y, z_bias) + dz};
        };

        wing.verts.push_back({pt3(anchor, max_t), {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}});
        for (int r = 1; r <= kSegV; ++r)
        {
            const float t = static_cast<float>(r) / static_cast<float>(kSegV);
            const float dz = (r == kSegV) ? 0.0f : max_t * std::pow(1.0f - t * t, 0.50f);
            for (int i = 0; i < kSegU; ++i)
            {
                const Vec2 p = anchor + (rim[static_cast<std::size_t>(i)] - anchor) * t;
                wing.verts.push_back({pt3(p, dz), {0.0f, 0.0f, 1.0f}, {t, static_cast<float>(i) / kSegU}});
            }
        }
        const auto back_base = static_cast<std::uint32_t>(wing.verts.size());
        for (int r = 1; r < kSegV; ++r)
        {
            const float t = static_cast<float>(r) / static_cast<float>(kSegV);
            const float dz = -max_t * std::pow(1.0f - t * t, 0.50f);
            for (int i = 0; i < kSegU; ++i)
            {
                const Vec2 p = anchor + (rim[static_cast<std::size_t>(i)] - anchor) * t;
                wing.verts.push_back({pt3(p, dz), {0.0f, 0.0f, -1.0f}, {t, static_cast<float>(i) / kSegU}});
            }
        }
        const auto back_c = static_cast<std::uint32_t>(wing.verts.size());
        wing.verts.push_back({pt3(anchor, -max_t), {0.0f, 0.0f, -1.0f}, {0.5f, 0.5f}});

        auto fr = [&](int r, int i) -> std::uint32_t {
            if (r == 0) return static_cast<std::uint32_t>(v0);
            return static_cast<std::uint32_t>(v0 + 1 + (r - 1) * kSegU + (i % kSegU));
        };
        auto br = [&](int r, int i) -> std::uint32_t {
            if (r == 0) return back_c;
            if (r == kSegV) return fr(kSegV, i);
            return back_base + static_cast<std::uint32_t>((r - 1) * kSegU + (i % kSegU));
        };
        auto tri = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
            if (side < 0) std::swap(b, c);
            wing.indices.push_back(a); wing.indices.push_back(b); wing.indices.push_back(c);
        };
        for (int i = 0; i < kSegU; ++i)
        {
            const int in = (i + 1) % kSegU;
            tri(fr(0, 0), fr(1, in), fr(1, i));
            tri(br(0, 0), br(1, i), br(1, in));
        }
        for (int r = 1; r < kSegV; ++r)
        {
            for (int i = 0; i < kSegU; ++i)
            {
                const int in = (i + 1) % kSegU;
                tri(fr(r, i), fr(r, in), fr(r + 1, in));
                tri(fr(r, i), fr(r + 1, in), fr(r + 1, i));
                tri(br(r, i), br(r + 1, in), br(r, in));
                tri(br(r, i), br(r + 1, i), br(r + 1, in));
            }
        }
        recompute_smooth_normals(wing, v0, i0);

        // Bold rounded metallic outer border tube
        std::vector<Vec3> rim3;
        rim3.reserve(kSegU);
        for (int i = 0; i < kSegU; ++i)
            rim3.push_back(pt3(rim[static_cast<std::size_t>(i)], 0.0f));
        add_closed_tube(veins, rim3, rim_r, 10);

        // Sparkling VVS diamond studs along the scalloped outer edge (both front & back)
        for (int i = d_start; i <= d_end; i += diamond_stride)
        {
            const Vec2 p = anchor + (rim[static_cast<std::size_t>(i % kSegU)] - anchor) * 0.90f;
            const float dz = max_t * std::pow(1.0f - 0.81f, 0.50f) + 0.008f;
            cuban_add_diamond(ice, pt3(p, dz), {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                              {0.0f, 0.0f, 1.0f}, 0.044f, 0.028f);
            cuban_add_diamond(ice, pt3(p, -dz), {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
                              {0.0f, 0.0f, -1.0f}, 0.044f, 0.028f);
        }
    };

    // Forewing (clockwise in XY for +X)
    const std::vector<Vec2> fore = {
        {0.06f, 0.36f}, {0.62f, 1.08f}, {1.30f, 1.60f}, {2.08f, 1.76f},
        {2.58f, 1.48f}, {2.66f, 0.96f}, {2.34f, 0.44f}, {1.76f, 0.06f},
        {0.92f, -0.04f}, {0.06f, 0.00f},
    };
    emit_wing_lobe(fore, {1.16f, 0.72f}, 0.072f, 0.02f, 0.056f, 3, 18, 52);

    // Hindwing (slightly behind forewing for authentic overlap)
    const std::vector<Vec2> hind = {
        {0.06f, 0.00f}, {0.96f, -0.06f}, {1.76f, -0.26f}, {1.84f, -0.78f},
        {1.42f, -1.32f}, {0.84f, -1.62f}, {0.40f, -1.46f}, {0.16f, -0.94f},
        {0.06f, -0.44f},
    };
    emit_wing_lobe(hind, {0.82f, -0.68f}, 0.058f, -0.045f, 0.046f, 3, 16, 48);

    // Sculpted radiating Monarch vein ridges proud on both front & back of each wing
    auto emit_vein = [&](const std::vector<Vec2> &pts2, float max_t, float z_bias, float rad) {
        for (float zs : {-1.0f, 1.0f})
        {
            std::vector<Vec3> c3;
            c3.reserve(pts2.size());
            const std::size_t n = pts2.size();
            for (std::size_t i = 0; i < n; ++i)
            {
                const float u = static_cast<float>(i) / static_cast<float>(n - 1);
                const float dome = std::pow(std::max(1.0f - (0.15f + 0.80f * u) * (0.15f + 0.80f * u), 0.05f), 0.50f);
                c3.push_back({pts2[i].x * sx, pts2[i].y,
                              camber(pts2[i].x, pts2[i].y, z_bias) + zs * (max_t * dome + 0.012f)});
            }
            veins.add_tapered_spline(c3, 24, 7, rad);
        }
    };
    emit_vein({{0.18f, 0.28f}, {1.05f, 0.92f}, {2.05f, 1.48f}}, 0.072f, 0.02f, 0.030f);
    emit_vein({{0.20f, 0.22f}, {1.25f, 0.68f}, {2.36f, 1.02f}}, 0.072f, 0.02f, 0.028f);
    emit_vein({{0.20f, 0.16f}, {1.22f, 0.42f}, {2.14f, 0.52f}}, 0.072f, 0.02f, 0.026f);
    emit_vein({{0.20f, 0.10f}, {0.98f, 0.14f}, {1.62f, 0.12f}}, 0.072f, 0.02f, 0.024f);
    emit_vein({{0.18f, -0.18f}, {0.92f, -0.34f}, {1.58f, -0.58f}}, 0.058f, -0.045f, 0.025f);
    emit_vein({{0.18f, -0.26f}, {0.78f, -0.68f}, {1.24f, -1.14f}}, 0.058f, -0.045f, 0.025f);
    emit_vein({{0.16f, -0.34f}, {0.48f, -0.88f}, {0.68f, -1.36f}}, 0.058f, -0.045f, 0.022f);
}

void build_butterfly_body(MeshBuilder &body, MeshBuilder &ice)
{
    body.verts.clear(); body.indices.clear();
    ice.verts.clear(); ice.indices.clear();

    // Sleek sculpted abdomen -> pinched waist -> plump thorax -> smooth rounded head
    const std::vector<Vec2> prof = {
        {-1.18f, 0.008f}, {-1.04f, 0.075f}, {-0.76f, 0.128f}, {-0.46f, 0.122f},
        {-0.22f, 0.088f}, {-0.08f, 0.076f}, { 0.08f, 0.142f}, { 0.30f, 0.172f},
        { 0.52f, 0.156f}, { 0.64f, 0.104f}, { 0.70f, 0.102f}, { 0.76f, 0.132f},
        { 0.83f, 0.148f}, { 0.90f, 0.142f}, { 0.96f, 0.114f}, { 1.01f, 0.068f},
        { 1.03f, 0.006f},
    };
    add_lathe_y(body, prof, 24);

    // Delicate sweeping twin antennae with VVS diamond tips
    for (int s : {-1, 1})
    {
        const float fs = static_cast<float>(s);
        body.add_tapered_spline({{0.05f * fs, 0.92f, 0.05f},
                                 {0.20f * fs, 1.24f, 0.18f},
                                 {0.42f * fs, 1.56f, 0.24f},
                                 {0.54f * fs, 1.62f, 0.20f}}, 22, 7, 0.024f);
        cuban_add_diamond(ice, {0.54f * fs, 1.62f, 0.20f}, {1.0f, 0.0f, 0.0f},
                          {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.052f, 0.044f);
        cuban_add_diamond(ice, {0.54f * fs, 1.62f, 0.20f}, {1.0f, 0.0f, 0.0f},
                          {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, 0.052f, 0.044f);
    }
    // Dainty vertical diamond row along the thorax spine
    for (float y : {0.10f, 0.24f, 0.38f, 0.52f})
    {
        cuban_add_diamond(ice, {0.0f, y, 0.165f}, {1.0f, 0.0f, 0.0f},
                          {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.036f, 0.028f);
    }
}

// Sculpted plush 3D Ribbon Bow (hollow arched loops, swallowtail flowing tails, diamond knot brooch).
void build_ribbon_bow(MeshBuilder &mb, MeshBuilder &ice)
{
    mb.verts.clear(); mb.indices.clear();
    ice.verts.clear(); ice.indices.clear();

    auto sweep_ribbon = [&](const std::vector<Vec3> &ctrl, Vec3 width_ref, float w_start,
                            float w_peak, float w_end, float t_start, float t_peak, float t_end,
                            int seg_u, bool cap_end, bool swallowtail) {
        constexpr int kSegV = 16;
        const std::size_t n = ctrl.size();
        auto sample = [&](float u) -> Vec3 {
            const float f = clampf(u, 0.0f, 1.0f) * static_cast<float>(n - 1);
            const std::size_t i = std::min(static_cast<std::size_t>(f), n - 2);
            const float lt = f - static_cast<float>(i);
            const Vec3 p0 = (i == 0) ? ctrl[0] : ctrl[i - 1];
            const Vec3 p1 = ctrl[i];
            const Vec3 p2 = ctrl[i + 1];
            const Vec3 p3 = (i + 2 >= n) ? ctrl[n - 1] : ctrl[i + 2];
            return MeshBuilder::catmull_rom(p0, p1, p2, p3, lt);
        };
        const std::size_t v0 = mb.verts.size();
        const std::size_t i0 = mb.indices.size();
        for (int i = 0; i <= seg_u; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(seg_u);
            const Vec3 p = sample(u);
            const Vec3 tang = normalize(sample(std::min(u + 0.01f, 1.0f)) -
                                        sample(std::max(u - 0.01f, 0.0f)));
            Vec3 side = width_ref - tang * dot(width_ref, tang);
            if (length(side) < 1e-4f)
                side = cross(tang, Vec3{0.0f, 1.0f, 0.0f});
            side = normalize(side);
            const Vec3 norm = normalize(cross(tang, side));

            const float env = std::sin(u * kPi);
            const float hw = lerpf(w_start, w_end, u) + (w_peak - 0.5f * (w_start + w_end)) * env;
            const float ht = lerpf(t_start, t_end, u) + (t_peak - 0.5f * (t_start + t_end)) * env;
            const float notch_amt = swallowtail ? std::pow(clampf((u - 0.78f) / 0.22f, 0.0f, 1.0f), 1.4f) * 0.36f : 0.0f;

            for (int j = 0; j < kSegV; ++j)
            {
                const float a = static_cast<float>(j) / static_cast<float>(kSegV) * kTau;
                const float ca = std::cos(a);
                const float sa = std::sin(a);
                // Smooth superellipse pillowed satin ribbon cross-section (flat body, plump rolled edges)
                const float sx = (ca >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(ca), 0.72f);
                const float sy = (sa >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(sa), 0.78f);
                const float v_notch = notch_amt * (1.0f - std::fabs(sx));
                // Subtle convex silk cupping across the ribbon width
                const float cup = 0.06f * hw * (1.0f - sx * sx);
                const Vec3 pos = p + side * (sx * hw) + norm * (sy * ht + cup) - tang * v_notch;
                mb.verts.push_back({pos, norm, {u, static_cast<float>(j) / kSegV}});
            }
        }
        for (int i = 0; i < seg_u; ++i)
        {
            for (int j = 0; j < kSegV; ++j)
            {
                const int jn = (j + 1) % kSegV;
                const auto a = static_cast<std::uint32_t>(v0 + i * kSegV + j);
                const auto b = static_cast<std::uint32_t>(v0 + (i + 1) * kSegV + j);
                const auto c = static_cast<std::uint32_t>(v0 + (i + 1) * kSegV + jn);
                const auto d = static_cast<std::uint32_t>(v0 + i * kSegV + jn);
                mb.indices.push_back(a); mb.indices.push_back(b); mb.indices.push_back(c);
                mb.indices.push_back(a); mb.indices.push_back(c); mb.indices.push_back(d);
            }
        }
        if (cap_end)
        {
            const std::size_t last_ring = v0 + static_cast<std::size_t>(seg_u * kSegV);
            Vec3 cen = {0.0f, 0.0f, 0.0f};
            for (int j = 0; j < kSegV; ++j)
                cen = cen + mb.verts[last_ring + static_cast<std::size_t>(j)].pos;
            cen = cen * (1.0f / static_cast<float>(kSegV));
            const auto ci = static_cast<std::uint32_t>(mb.verts.size());
            mb.verts.push_back({cen, {0.0f, -1.0f, 0.0f}, {0.5f, 0.5f}});
            for (int j = 0; j < kSegV; ++j)
            {
                const int jn = (j + 1) % kSegV;
                mb.indices.push_back(ci);
                mb.indices.push_back(static_cast<std::uint32_t>(last_ring + j));
                mb.indices.push_back(static_cast<std::uint32_t>(last_ring + jn));
            }
        }
        recompute_smooth_normals(mb, v0, i0);
    };

    // 1. Left & right plush sculpted teardrop bow loops (full puffy satin ears, softly open)
    for (int s : {-1, 1})
    {
        const float fs = static_cast<float>(s);
        const std::vector<Vec3> loop_pts = {
            {0.02f * fs,  0.10f,  0.00f},
            {0.78f * fs,  0.96f,  0.10f},
            {1.82f * fs,  0.88f,  0.06f},
            {2.04f * fs,  0.14f, -0.02f},
            {1.48f * fs, -0.34f, -0.06f},
            {0.02f * fs, -0.10f, -0.02f},
        };
        sweep_ribbon(loop_pts, normalize({0.0f, 0.42f, 1.0f}), 0.24f, 0.74f, 0.24f,
                     0.10f, 0.28f, 0.10f, 52, false, false);
    }

    // 2. Left & right gently curled swallowtail ribbon tails (tucked cleanly into knot)
    const std::vector<Vec3> tail_l = {
        {-0.12f, -0.10f,  0.10f},
        {-0.54f, -0.92f,  0.26f},
        {-0.96f, -1.78f,  0.02f},
        {-1.20f, -2.44f,  0.14f},
    };
    const std::vector<Vec3> tail_r = {
        { 0.12f, -0.10f,  0.10f},
        { 0.58f, -0.94f,  0.22f},
        { 1.04f, -1.84f, -0.02f},
        { 1.26f, -2.54f,  0.12f},
    };
    sweep_ribbon(tail_l, {1.0f, 0.0f, 0.0f}, 0.20f, 0.36f, 0.48f, 0.072f, 0.078f, 0.060f,
                 38, true, true);
    sweep_ribbon(tail_r, {1.0f, 0.0f, 0.0f}, 0.20f, 0.36f, 0.48f, 0.072f, 0.078f, 0.060f,
                 38, true, true);

    // 3. Plush pillowed center wrap knot (superellipsoid)
    {
        const std::size_t v0 = mb.verts.size();
        const std::size_t i0 = mb.indices.size();
        constexpr int kLat = 18;
        constexpr int kLon = 32;
        const float rx = 0.42f, ry = 0.46f, rz = 0.56f;
        for (int i = 0; i <= kLat; ++i)
        {
            const float phi = -kPi * 0.5f + static_cast<float>(i) / static_cast<float>(kLat) * kPi;
            const float cp = std::cos(phi), sp = std::sin(phi);
            // Soft pinched silk waist at the center of the knot
            const float pinch = 1.0f - 0.10f * cp * cp;
            for (int j = 0; j < kLon; ++j)
            {
                const float th = static_cast<float>(j) / static_cast<float>(kLon) * kTau;
                const float ct = std::cos(th), st = std::sin(th);
                auto spow = [](float x, float e) { return (x >= 0.0f ? 1.0f : -1.0f) * std::pow(std::fabs(x), e); };
                const float x = rx * spow(cp, 0.72f) * spow(ct, 0.72f) * pinch;
                const float y = ry * spow(sp, 0.72f) + 0.04f;
                const float z = rz * spow(cp, 0.72f) * spow(st, 0.72f);
                mb.verts.push_back({{x, y, z}, normalize({x, y, z}),
                                    {static_cast<float>(j) / kLon, static_cast<float>(i) / kLat}});
            }
        }
        for (int i = 0; i < kLat; ++i)
        {
            for (int j = 0; j < kLon; ++j)
            {
                const int jn = (j + 1) % kLon;
                const auto a = static_cast<std::uint32_t>(v0 + i * kLon + j);
                const auto b = static_cast<std::uint32_t>(v0 + i * kLon + jn);
                const auto c = static_cast<std::uint32_t>(v0 + (i + 1) * kLon + jn);
                const auto d = static_cast<std::uint32_t>(v0 + (i + 1) * kLon + j);
                mb.indices.push_back(a); mb.indices.push_back(d); mb.indices.push_back(c);
                mb.indices.push_back(a); mb.indices.push_back(c); mb.indices.push_back(b);
            }
        }
        recompute_smooth_normals(mb, v0, i0);
    }

    // 4. Floral 7-stone VVS diamond brooch nestled on the front center of the knot
    const Vec3 bc = {0.0f, 0.04f, 0.558f};
    cuban_add_diamond(ice, bc, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
                      0.118f, 0.078f);
    for (int k = 0; k < 6; ++k)
    {
        const float a = static_cast<float>(k) / 6.0f * kTau;
        const Vec3 dp = {bc.x + std::cos(a) * 0.148f, bc.y + std::sin(a) * 0.148f, bc.z - 0.012f};
        const Vec3 n = normalize({std::cos(a) * 0.22f, std::sin(a) * 0.22f, 1.0f});
        cuban_add_diamond(ice, dp, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, n, 0.062f, 0.044f);
    }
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

    MeshBuilder cm_metal, cm_inlay, cm_ice;
    build_cuban_chain(cm_metal, cm_inlay, cm_ice);
    cuban_metal_mesh_.upload(cm_metal.verts, cm_metal.indices);
    cuban_inlay_mesh_.upload(cm_inlay.verts, cm_inlay.indices);
    cuban_ice_mesh_.upload(cm_ice.verts, cm_ice.indices);

    MeshBuilder bb, bbi, bwl, bwr, bvl, bvr, bil, bir;
    build_butterfly_body(bb, bbi);
    build_butterfly_wing_side(bwl, bvl, bil, -1);
    build_butterfly_wing_side(bwr, bvr, bir, 1);
    bfly_body_mesh_.upload(bb.verts, bb.indices);
    bfly_body_ice_mesh_.upload(bbi.verts, bbi.indices);
    bfly_wing_l_mesh_.upload(bwl.verts, bwl.indices);
    bfly_wing_r_mesh_.upload(bwr.verts, bwr.indices);
    bfly_vein_l_mesh_.upload(bvl.verts, bvl.indices);
    bfly_vein_r_mesh_.upload(bvr.verts, bvr.indices);
    bfly_ice_l_mesh_.upload(bil.verts, bil.indices);
    bfly_ice_r_mesh_.upload(bir.verts, bir.indices);

    MeshBuilder hm;
    build_puffy_heart(hm);
    heart_mesh_.upload(hm.verts, hm.indices);

    MeshBuilder bm, bi;
    build_ribbon_bow(bm, bi);
    bow_mesh_.upload(bm.verts, bm.indices);
    bow_ice_mesh_.upload(bi.verts, bi.indices);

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

bool Scene3D::init(int width, int height, const std::string &assets_root)
{
    (void)assets_root;
    if (!create_fbo(width, height))
        return false;
    if (!build_shaders())
        return false;
    glGenVertexArrays(1, &dummy_vao_);
    build_static_meshes();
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
    cuban_metal_mesh_.destroy();
    cuban_inlay_mesh_.destroy();
    cuban_ice_mesh_.destroy();
    bfly_body_mesh_.destroy();
    bfly_body_ice_mesh_.destroy();
    bfly_wing_l_mesh_.destroy();
    bfly_wing_r_mesh_.destroy();
    bfly_vein_l_mesh_.destroy();
    bfly_vein_r_mesh_.destroy();
    bfly_ice_l_mesh_.destroy();
    bfly_ice_r_mesh_.destroy();
    heart_mesh_.destroy();
    bow_mesh_.destroy();
    bow_ice_mesh_.destroy();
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
    auto record_bounds = [&](const std::vector<Vertex3D> &verts) {
        if (verts.empty())
        {
            text_half_w_ = 2.0f;
            text_half_h_ = 0.5f;
            text_center_x_ = 0.0f;
            text_center_y_ = 0.0f;
            text_half_d_ = 0.24f;
            return;
        }
        float min_x = verts[0].pos.x, max_x = verts[0].pos.x;
        float min_y = verts[0].pos.y, max_y = verts[0].pos.y;
        float min_z = verts[0].pos.z, max_z = verts[0].pos.z;
        for (const auto &v : verts)
        {
            min_x = std::min(min_x, v.pos.x);
            max_x = std::max(max_x, v.pos.x);
            min_y = std::min(min_y, v.pos.y);
            max_y = std::max(max_y, v.pos.y);
            min_z = std::min(min_z, v.pos.z);
            max_z = std::max(max_z, v.pos.z);
        }
        text_center_x_ = 0.5f * (min_x + max_x);
        text_center_y_ = 0.5f * (min_y + max_y);
        text_half_w_ = std::max(0.5f * (max_x - min_x), 0.10f);
        text_half_h_ = std::max(0.5f * (max_y - min_y), 0.08f);
        text_half_d_ = std::max(0.5f * (max_z - min_z), 0.04f);
    };

    const std::string custom_path = state.active_custom_font_path();
    if (!custom_path.empty())
    {
        std::vector<Vertex3D> verts;
        std::vector<std::uint32_t> indices;
        if (font3d::build_word_mesh(custom_path, state.word, state.extrude_depth, verts, indices))
        {
            record_bounds(verts);
            text_mesh_.upload(verts, indices);
            return;
        }
        hui::sys::log("[GRAPHIX] falling back to built-in font style for '%s'", state.word.c_str());
    }
    MeshBuilder mb;
    mb.build_word(state.word, state.font_style, state.extrude_depth);
    record_bounds(mb.verts);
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
    const float dancing_flag = (state.chain_diamonds == ChainDiamonds::dancing) ? 1.0f : 0.0f;
    glUniform4f(u_extra_params_, fin.metalness, fin.clearcoat, fin.env_intensity, dancing_flag);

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

    // 3. Root 3D Pivot Transform (translate before spin so unlocked objects rotate in place)
    Mat4 pivot = Mat4::translation({state.object_offset.x, state.object_offset.y, 0.0f}) *
                 Mat4::scaling(state.scale);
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

    if (state.subject == SubjectMode::text)
        draw_mesh(text_mesh_, pivot, MatRole::paint, state, {}, false);

    if (state.subject == SubjectMode::cuban)
    {
        const Mat4 cb = pivot * Mat4::translation({0.0f, -0.02f, 0.0f}) * Mat4::scaling(1.18f);
        draw_mesh(cuban_metal_mesh_, cb, MatRole::paint, state, {}, false);
        draw_mesh(cuban_inlay_mesh_, cb, MatRole::glass, state, {}, false);
        const bool has_diamonds = (state.chain_diamonds != ChainDiamonds::plain);
        if (has_diamonds)
            draw_mesh(cuban_ice_mesh_, cb, MatRole::diamond, state, {0.96f, 0.99f, 1.00f}, true);

        // Auto-fit the live 3D word (default "GRAPHIX" or user's custom text/font) inside the plaque.
        const float fit = std::min(1.04f / text_half_w_, 0.250f / text_half_h_);
        const float depth_scale = 0.052f / text_half_d_;
        const Mat4 pm = cb * Mat4::translation({0.0f, -1.29f, 0.300f}) *
                        Mat4::scaling({fit, fit, depth_scale}) *
                        Mat4::translation({-text_center_x_, -text_center_y_, 0.0f});
        draw_mesh(text_mesh_, pm, has_diamonds ? MatRole::iced_pave : MatRole::paint, state, {}, false);
    }

    if (state.subject == SubjectMode::butterfly)
    {
        const Mat4 bf = pivot * Mat4::translation({0.0f, -0.05f, 0.0f}) * Mat4::scaling(0.98f);
        draw_mesh(bfly_body_mesh_, bf, MatRole::paint, state, {}, false);
        draw_mesh(bfly_body_ice_mesh_, bf, MatRole::diamond, state, {0.96f, 0.99f, 1.00f}, true);
        const float flap = opts.seamless_loop
                               ? (0.28f + 0.18f * std::sin(loop_angle * 2.0f))
                               : (0.28f + 0.18f * std::sin(state.elapsed * 2.6f));
        const Mat4 wl = bf * Mat4::translation({-0.06f, 0.0f, 0.0f}) * Mat4::rotation_y(-flap) *
                        Mat4::translation({0.06f, 0.0f, 0.0f});
        const Mat4 wr = bf * Mat4::translation({0.06f, 0.0f, 0.0f}) * Mat4::rotation_y(flap) *
                        Mat4::translation({-0.06f, 0.0f, 0.0f});
        draw_mesh(bfly_wing_l_mesh_, wl, MatRole::paint, state, {}, false);
        draw_mesh(bfly_wing_r_mesh_, wr, MatRole::paint, state, {}, false);
        draw_mesh(bfly_vein_l_mesh_, wl, MatRole::rim, state, {}, false);
        draw_mesh(bfly_vein_r_mesh_, wr, MatRole::rim, state, {}, false);
        draw_mesh(bfly_ice_l_mesh_, wl, MatRole::diamond, state, {0.96f, 0.99f, 1.00f}, true);
        draw_mesh(bfly_ice_r_mesh_, wr, MatRole::diamond, state, {0.96f, 0.99f, 1.00f}, true);
    }

    if (state.subject == SubjectMode::heart)
    {
        const Mat4 hm = pivot * Mat4::translation({0.0f, -0.02f, 0.0f}) * Mat4::scaling(1.06f);
        draw_mesh(heart_mesh_, hm, MatRole::paint, state, {}, false);
    }

    if (state.subject == SubjectMode::bow)
    {
        const Mat4 bm = pivot * Mat4::translation({0.0f, 0.56f, 0.0f}) * Mat4::scaling(1.02f);
        draw_mesh(bow_mesh_, bm, MatRole::paint, state, {}, false);
        draw_mesh(bow_ice_mesh_, bm, MatRole::diamond, state, {0.96f, 0.99f, 1.00f}, true);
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
