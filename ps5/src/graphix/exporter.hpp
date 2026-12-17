// GRAPHIX - Native multi-format off-screen exporter (PNG, JPG, BMP, TGA, GIF, MP4).
// Advances one frame per step() so audio & the frosted-glass progress overlay stay live.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "graphix/scene3d.hpp"
#include "graphix/state.hpp"

#include <GL/glcorearb.h>

#include <cstdint>
#include <string>
#include <vector>

namespace graphix
{

enum class ExportStepResult : int
{
    idle = 0,
    running = 1,
    finished = 2,
    failed = 3,
    cancelled = 4,
};

class Exporter
{
  public:
    Exporter() = default;
    Exporter(const Exporter &) = delete;
    Exporter &operator=(const Exporter &) = delete;
    ~Exporter();

    // Begins an export job (still or animated loop). Updates state.export_* fields.
    // Returns false if destination/FBO/encoder setup fails (populates state.last_export_error).
    bool start(Scene3D &scene, StudioState &state);

    // Renders & encodes one frame. Call once per main-loop tick while active().
    ExportStepResult step(Scene3D &scene, StudioState &state);

    // Cleanly aborts an active export and removes any temporary output file.
    void cancel(StudioState &state);

    bool active() const { return active_; }

    // Formats a byte count into a short human-readable string (e.g. "2.4 MB").
    static std::string format_bytes(std::uint64_t bytes);

  private:
    bool create_fbo(int w, int h);
    void destroy_fbo();
    void cleanup_encoder(bool remove_temp);
    bool write_still(const std::string &path, std::string *err_out);
    bool begin_gif(const std::string &tmp_path, std::string *err_out);
    bool write_gif_frame(std::string *err_out);
    bool finish_gif(std::string *err_out);
    bool begin_mp4(const std::string &tmp_path, std::string *err_out);
    bool write_mp4_frame(std::string *err_out);
    bool finish_mp4(std::string *err_out);
    void convert_rgba_to_i420();

    bool active_ = false;
    ExportFormat format_ = ExportFormat::png;
    int width_ = 0;
    int height_ = 0;
    int fps_ = 24;
    int total_frames_ = 1;
    int current_frame_ = 0;
    BgMode bg_mode_ = BgMode::oled;
    bool transparent_ = false;
    std::string final_path_;
    std::string temp_path_;
    StudioState snapshot_; // frozen studio parameters for deterministic loop frames

    GLuint fbo_ = 0;
    GLuint color_tex_ = 0;
    GLuint depth_rbo_ = 0;

    std::vector<std::uint8_t> read_buf_; // bottom-up RGBA from glReadPixels
    std::vector<std::uint8_t> rgba_;     // top-down RGBA (size width * height * 4)

    // GIF opaque handle (heap-allocated to keep gif.h out of this header)
    void *gif_writer_ = nullptr;

    // MP4 / H.264 opaque handles (heap-allocated to keep minih264e/minimp4 out of header)
    void *mp4_mux_ = nullptr;
    void *mp4_h264_ = nullptr;
    void *h264_enc_ = nullptr;
    void *h264_scratch_ = nullptr;
    std::string mp4_buf_; // in-memory mux target, flushed atomically via write_atomic
    std::vector<std::uint8_t> yuv_y_;
    std::vector<std::uint8_t> yuv_u_;
    std::vector<std::uint8_t> yuv_v_;
};

} // namespace graphix
