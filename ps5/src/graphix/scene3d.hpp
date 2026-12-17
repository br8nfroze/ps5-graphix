// GRAPHIX - OpenGL 4.6 Core 3D PBR scene renderer.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "graphix/math3d.hpp"
#include "graphix/state.hpp"

#include <GL/glcorearb.h>

#include <cstdint>
#include <string>
#include <vector>

namespace graphix
{

struct Vertex3D
{
    Vec3 pos;
    Vec3 normal;
    Vec2 uv;
};

enum class MatRole : int
{
    paint = 0,
    star = 1,
    glass = 2,
    carbon = 3,
    tire = 4,
    rim = 5,
    rotor = 6,
    caliper = 7,
    headlight = 8,
    taillight = 9,
    dark_rim = 10,
    copper = 11,
    amber = 12,
    plate = 13,
    diamond = 14,
    iced_pave = 15,
};

struct GlMesh
{
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLsizei index_count = 0;

    void upload(const std::vector<Vertex3D> &verts, const std::vector<std::uint32_t> &indices);
    void destroy();
};

struct ModelPart
{
    GlMesh mesh;
    MatRole role = MatRole::paint;
    int wheel_index = -1; // 0..3 for Wheel_FL/FR/RL/RR, -1 for static body parts
    Vec3 wheel_pivot = {};
};

class Scene3D
{
  public:
    Scene3D() = default;
    Scene3D(const Scene3D &) = delete;
    Scene3D &operator=(const Scene3D &) = delete;
    ~Scene3D();

    bool init(int width, int height, const std::string &assets_root);
    bool resize(int width, int height);
    void release();

    void rebuild_text(const StudioState &state);

    struct RenderOptions
    {
        GLuint fbo = 0;           // 0 = use internal Scene3D FBO
        int width = 0;
        int height = 0;
        bool transparent = false; // clear alpha=0, skip background & dust (PNG/TGA cutout)
        bool seamless_loop = false;
        float loop_phase = 0.0f;  // [0, 1) exact phase across a full seamless 360-deg loop
    };

    // Renders background + 3D studio into the off-screen color texture (with 24-bit depth).
    void render(const StudioState &state);

    // Renders into a caller-supplied FBO (used by Exporter for clean centered stills/loops).
    void render_with_options(const StudioState &state, const RenderOptions &opts);

    GLuint color_texture() const { return color_tex_; }

  private:
    bool create_fbo(int width, int height);
    void destroy_fbo();
    bool build_shaders();
    void build_static_meshes();
    void draw_mesh(const GlMesh &mesh, const Mat4 &model, MatRole role, const StudioState &state,
                   const Vec3 &color_override, bool use_override) const;

    int width_ = 0;
    int height_ = 0;
    GLuint fbo_ = 0;
    GLuint color_tex_ = 0;
    GLuint depth_rbo_ = 0;

    GLuint pbr_prog_ = 0;
    GLuint bg_prog_ = 0;
    GLuint dust_prog_ = 0;
    GLuint dummy_vao_ = 0;

    // Cached PBR uniform locations
    GLint u_proj_ = -1;
    GLint u_view_ = -1;
    GLint u_model_ = -1;
    GLint u_normal_mat_ = -1;
    GLint u_cam_pos_ = -1;
    GLint u_rim1_ = -1;
    GLint u_rim2_ = -1;
    GLint u_base_color_ = -1;
    GLint u_finish_params_ = -1;
    GLint u_extra_params_ = -1;

    // Background uniform locations
    GLint u_bg_mode_ = -1;
    GLint u_bg_time_ = -1;
    GLint u_bg_aspect_ = -1;
    GLint u_bg_accent_ = -1;

    // Dust uniform locations
    GLint u_dust_mvp_ = -1;
    GLint u_dust_time_ = -1;

    GlMesh text_mesh_;
    GlMesh rings_mesh_;
    GlMesh wings_mesh_;
    GlMesh star_mesh_;
    GlMesh cuban_metal_mesh_;
    GlMesh cuban_inlay_mesh_;
    GlMesh cuban_ice_mesh_;
    GlMesh bfly_body_mesh_;
    GlMesh bfly_wing_l_mesh_;
    GlMesh bfly_wing_r_mesh_;
    GlMesh bfly_vein_l_mesh_;
    GlMesh bfly_vein_r_mesh_;
    GlMesh bfly_ice_l_mesh_;
    GlMesh bfly_ice_r_mesh_;
    GlMesh bfly_body_ice_mesh_;
    GlMesh heart_mesh_;
    GlMesh bow_mesh_;
    GlMesh bow_ice_mesh_;
    float text_half_w_ = 2.0f;
    float text_half_h_ = 0.5f;
    float text_center_x_ = 0.0f;
    float text_center_y_ = 0.0f;
    float text_half_d_ = 0.24f;
    GLuint dust_vao_ = 0;
    GLuint dust_vbo_ = 0;
    GLsizei dust_count_ = 0;
};

} // namespace graphix
