// GRAPHIX - Native multi-format off-screen exporter (PNG, JPG, BMP, TGA, GIF, MP4).
// SPDX-License-Identifier: GPL-3.0-or-later

#include "graphix/exporter.hpp"

#include "core/save_file.hpp"
#include "graphix/storage_unlock.hpp"
#include "platform/ps5/system.hpp"

#define STBI_WRITE_NO_STDIO
#include "../../third_party/stb/stb_image_write.h"

extern "C"
{
#define H264E_SVC_API 0
#define H264E_MAX_THREADS 0
#define H264E_ENABLE_DENOISE 0
#include "minih264/minih264e.h"

#define MINIMP4_ONLY_MUX 1
#include "minimp4/minimp4.h"
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wpedantic"
#include "gif/gif.h"
#pragma GCC diagnostic pop

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace graphix
{

namespace
{

void stbi_append_cb(void *context, void *data, int size)
{
    if (size > 0 && context && data)
        static_cast<std::string *>(context)->append(static_cast<const char *>(data),
                                                    static_cast<std::size_t>(size));
}

int mp4_mem_write_cb(int64_t offset, const void *buffer, size_t size, void *token)
{
    auto *buf = static_cast<std::string *>(token);
    if (!buf || offset < 0)
        return 1;
    if (size == 0)
        return 0;
    const std::size_t uoff = static_cast<std::size_t>(offset);
    if (uoff > (128u << 20) || size > (128u << 20) || uoff + size > (128u << 20))
        return 1;
    if (uoff + size > buf->size())
        buf->resize(uoff + size, '\0');
    std::memcpy(buf->data() + uoff, buffer, size);
    return 0;
}

std::size_t next_nal_size(const std::uint8_t *buf, std::size_t size)
{
    std::size_t pos = 3;
    while (size > pos + 3)
    {
        if (buf[pos] == 0 && buf[pos + 1] == 0 && buf[pos + 2] == 1)
            return pos;
        if (buf[pos] == 0 && buf[pos + 1] == 0 && buf[pos + 2] == 0 && buf[pos + 3] == 1)
            return pos;
        ++pos;
    }
    return size;
}

std::string sanitize_stem(const std::string &raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw)
    {
        if (std::isalnum(c) || c == '_' || c == '-')
            out.push_back(static_cast<char>(c));
        else if (c == ' ' || c == '/')
        {
            if (!out.empty() && out.back() != '_')
                out.push_back('_');
        }
    }
    if (out.empty())
        out = "GRAPHIX";
    if (out.size() > 48)
        out.resize(48);
    return out;
}

bool file_exists(const std::string &path)
{
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0;
}

std::uint64_t file_size_bytes(const std::string &path)
{
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0)
        return 0;
    return static_cast<std::uint64_t>(st.st_size);
}

std::string strip_known_ext(const std::string &name)
{
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0)
        return name;
    std::string ext = name.substr(dot);
    for (char &c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" ||
        ext == ".gif" || ext == ".mp4")
        return name.substr(0, dot);
    return name;
}

std::string build_output_path(const std::string &dir, const StudioState &state, ExportFormat fmt)
{
    const char *ext = kExportFormatExts[static_cast<int>(fmt)];
    if (!state.export_filename.empty())
    {
        const std::string stem = sanitize_stem(strip_known_ext(state.export_filename));
        std::string candidate = dir + "/" + stem + ext;
        if (!file_exists(candidate))
            return candidate;
        for (int n = 2; n <= 999; ++n)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "_%03d", n);
            candidate = dir + "/" + stem + buf + ext;
            if (!file_exists(candidate))
                return candidate;
        }
        return dir + "/" + stem + ext;
    }

    std::string subj;
    if (state.subject == SubjectMode::cuban)
    {
        const std::string w = sanitize_stem(state.word);
        subj = (w == "GRAPHIX") ? "CUBAN_CHAIN" : ("CUBAN_" + w);
    }
    else if (state.subject == SubjectMode::butterfly)
        subj = "BUTTERFLY";
    else if (state.subject == SubjectMode::heart)
        subj = "HEART";
    else if (state.subject == SubjectMode::bow)
        subj = "RIBBON_BOW";
    else
        subj = sanitize_stem(state.word);
    std::string fin = sanitize_stem(kFinishes[state.finish_index].name);
    for (char &c : fin)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    const std::string prefix =
        (subj == "GRAPHIX") ? ("GRAPHIX_" + fin) : ("GRAPHIX_" + subj + "_" + fin);
    for (int n = 1; n <= 9999; ++n)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "_%03d", n);
        const std::string candidate = dir + "/" + prefix + buf + ext;
        if (!file_exists(candidate))
            return candidate;
    }
    return dir + "/" + prefix + ext;
}

std::string basename_of(const std::string &path)
{
    const std::size_t slash = path.rfind('/');
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

inline std::uint8_t clamp_u8(int v)
{
    return static_cast<std::uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

} // namespace

Exporter::~Exporter()
{
    cleanup_encoder(true);
    destroy_fbo();
}

std::string Exporter::format_bytes(std::uint64_t bytes)
{
    char buf[40];
    if (bytes >= (1024ull * 1024ull))
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    else if (bytes >= 1024ull)
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    else
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    return buf;
}

bool Exporter::create_fbo(int w, int h)
{
    destroy_fbo();
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);

    glGenTextures(1, &color_tex_);
    glBindTexture(GL_TEXTURE_2D, color_tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_tex_, 0);

    glGenRenderbuffers(1, &depth_rbo_);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_rbo_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_rbo_);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        destroy_fbo();
        return false;
    }
    return true;
}

void Exporter::destroy_fbo()
{
    if (depth_rbo_ != 0) glDeleteRenderbuffers(1, &depth_rbo_);
    if (color_tex_ != 0) glDeleteTextures(1, &color_tex_);
    if (fbo_ != 0) glDeleteFramebuffers(1, &fbo_);
    fbo_ = color_tex_ = depth_rbo_ = 0;
}

void Exporter::cleanup_encoder(bool remove_temp)
{
    if (gif_writer_)
    {
        auto *gw = static_cast<GifWriter *>(gif_writer_);
        if (gw->f)
            GifEnd(gw);
        delete gw;
        gif_writer_ = nullptr;
    }
    if (mp4_h264_)
    {
        auto *wr = static_cast<mp4_h26x_writer_t *>(mp4_h264_);
        mp4_h26x_write_close(wr);
        delete wr;
        mp4_h264_ = nullptr;
    }
    if (mp4_mux_)
    {
        auto *mux = static_cast<MP4E_mux_t *>(mp4_mux_);
        MP4E_close(mux);
        mp4_mux_ = nullptr;
    }
    mp4_buf_.clear();
    mp4_buf_.shrink_to_fit();
    if (h264_enc_)
    {
        std::free(h264_enc_);
        h264_enc_ = nullptr;
    }
    if (h264_scratch_)
    {
        std::free(h264_scratch_);
        h264_scratch_ = nullptr;
    }
    read_buf_.clear();
    read_buf_.shrink_to_fit();
    rgba_.clear();
    rgba_.shrink_to_fit();
    yuv_y_.clear();
    yuv_y_.shrink_to_fit();
    yuv_u_.clear();
    yuv_u_.shrink_to_fit();
    yuv_v_.clear();
    yuv_v_.shrink_to_fit();

    if (remove_temp && !temp_path_.empty())
        (void)::unlink(temp_path_.c_str());
    active_ = false;
}

bool Exporter::start(Scene3D & /*scene*/, StudioState &state)
{
    if (active_)
        return false;

    state.last_export_error.clear();
    format_ = state.export_format;
    const ExportResDef res = export_res_def(format_, state.export_res_index);
    width_ = res.width;
    height_ = res.height;

    // Resolve background (transparent only valid for PNG/TGA)
    transparent_ = (state.export_bg == ExportBg::transparent && export_supports_alpha(format_));
    if (state.export_bg == ExportBg::match)
        bg_mode_ = state.bg_mode;
    else if (state.export_bg == ExportBg::oled)
        bg_mode_ = BgMode::oled;
    else if (state.export_bg == ExportBg::cybergrid)
        bg_mode_ = BgMode::cybergrid;
    else if (state.export_bg == ExportBg::chroma)
        bg_mode_ = BgMode::chroma;
    else
        bg_mode_ = BgMode::oled; // opaque fallback when Transparent picked for JPG/BMP/GIF/MP4

    std::string dir = state.export_dest_path();
    if (state.export_dest == ExportDest::usb && !storage::usb_mounted())
    {
        state.last_export_error = "No writable USB drive at /mnt/usb0";
        state.show_toast(state.last_export_error, 3.0f);
        return false;
    }
    if ((state.export_dest == ExportDest::liveshell || state.export_dest == ExportDest::usb) &&
        !state.storage_elevated)
    {
        state.last_export_error = "Storage locked — use Sandbox destination";
        state.show_toast(state.last_export_error, 3.0f);
        return false;
    }
    if (!storage::ensure_dir_tree(dir))
    {
        state.last_export_error = "Cannot create " + dir;
        state.show_toast(state.last_export_error, 3.0f);
        return false;
    }

    final_path_ = build_output_path(dir, state, format_);
    temp_path_ = final_path_ + ".tmp";

    if (export_is_animated(format_))
    {
        fps_ = export_fps_value(format_, state.export_fps_index);
        const int secs = kExportDurations[(state.export_duration_index % 3 + 3) % 3];
        total_frames_ = fps_ * secs;
    }
    else
    {
        fps_ = 1;
        total_frames_ = 1;
    }
    current_frame_ = 0;

    if (!create_fbo(width_, height_))
    {
        state.last_export_error = "GPU FBO alloc failed for " + std::string(res.label);
        state.show_toast(state.last_export_error, 3.0f);
        return false;
    }

    const std::size_t pixels_bytes =
        static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_) * 4u;
    read_buf_.resize(pixels_bytes);
    rgba_.resize(pixels_bytes);

    std::string err;
    if (format_ == ExportFormat::gif && !begin_gif(temp_path_, &err))
    {
        cleanup_encoder(true);
        destroy_fbo();
        state.last_export_error = err;
        state.show_toast(err, 3.0f);
        return false;
    }
    if (format_ == ExportFormat::mp4 && !begin_mp4(temp_path_, &err))
    {
        cleanup_encoder(true);
        destroy_fbo();
        state.last_export_error = err;
        state.show_toast(err, 3.0f);
        return false;
    }

    snapshot_ = state;
    snapshot_.panel_anim = 0.0f;
    snapshot_.panel_open = false;
    snapshot_.zen_mode = true;
    snapshot_.star_cursor_enabled = false;
    snapshot_.bg_mode = bg_mode_;

    active_ = true;
    state.export_active = true;
    state.export_frame = 0;
    state.export_total_frames = total_frames_;
    state.export_status_text = std::string("Preparing ") +
                               kExportFormatNames[static_cast<int>(format_)] + "...";
    hui::sys::log("[GRAPHIX] export start: %s (%dx%d, %d frames, %d fps, alpha=%d)",
                  final_path_.c_str(), width_, height_, total_frames_, fps_, transparent_ ? 1 : 0);
    return true;
}

ExportStepResult Exporter::step(Scene3D &scene, StudioState &state)
{
    if (!active_)
        return ExportStepResult::idle;

    // Render clean centered frame into export FBO
    Scene3D::RenderOptions opts;
    opts.fbo = fbo_;
    opts.width = width_;
    opts.height = height_;
    opts.transparent = transparent_;
    opts.seamless_loop = export_is_animated(format_);
    opts.loop_phase =
        opts.seamless_loop ? (static_cast<float>(current_frame_) / static_cast<float>(total_frames_))
                           : 0.0f;
    scene.render_with_options(snapshot_, opts);

    // Read back RGBA and flip vertically into top-down layout
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, read_buf_.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

    const std::size_t row_bytes = static_cast<std::size_t>(width_) * 4u;
    for (int y = 0; y < height_; ++y)
    {
        const std::uint8_t *src = read_buf_.data() + static_cast<std::size_t>(height_ - 1 - y) * row_bytes;
        std::uint8_t *dst = rgba_.data() + static_cast<std::size_t>(y) * row_bytes;
        std::memcpy(dst, src, row_bytes);
    }

    std::string err;
    bool ok = true;
    if (!export_is_animated(format_))
    {
        ok = write_still(final_path_, &err);
        if (ok)
        {
            cleanup_encoder(false);
            destroy_fbo();
            const std::uint64_t sz = file_size_bytes(final_path_);
            state.export_active = false;
            state.export_frame = 1;
            state.last_export_path = final_path_;
            state.last_export_error.clear();
            state.export_status_text = "Saved " + basename_of(final_path_) + " (" + format_bytes(sz) + ")";
            state.show_toast("Saved " + basename_of(final_path_), 3.0f);
            hui::sys::log("[GRAPHIX] export done: %s (%llu bytes)",
                          final_path_.c_str(), static_cast<unsigned long long>(sz));
            return ExportStepResult::finished;
        }
    }
    else
    {
        if (format_ == ExportFormat::gif)
            ok = write_gif_frame(&err);
        else
            ok = write_mp4_frame(&err);

        if (ok)
        {
            ++current_frame_;
            state.export_frame = current_frame_;
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Encoding %s  %d / %d",
                          kExportFormatNames[static_cast<int>(format_)], current_frame_, total_frames_);
            state.export_status_text = msg;

            if (current_frame_ < total_frames_)
                return ExportStepResult::running;

            ok = (format_ == ExportFormat::gif) ? finish_gif(&err) : finish_mp4(&err);
            cleanup_encoder(!ok);
            destroy_fbo();
            if (ok)
            {
                const std::uint64_t sz = file_size_bytes(final_path_);
                state.export_active = false;
                state.last_export_path = final_path_;
                state.last_export_error.clear();
                state.export_status_text =
                    "Saved " + basename_of(final_path_) + " (" + format_bytes(sz) + ")";
                state.show_toast("Saved " + basename_of(final_path_), 3.2f);
                hui::sys::log("[GRAPHIX] export done: %s (%llu bytes)",
                              final_path_.c_str(), static_cast<unsigned long long>(sz));
                return ExportStepResult::finished;
            }
        }
    }

    cleanup_encoder(true);
    destroy_fbo();
    state.export_active = false;
    state.last_export_error = err.empty() ? "Export failed" : err;
    state.export_status_text = state.last_export_error;
    state.show_toast(state.last_export_error, 3.2f);
    hui::sys::log("[GRAPHIX] export failed: %s (%s)", final_path_.c_str(),
                  state.last_export_error.c_str());
    return ExportStepResult::failed;
}

void Exporter::cancel(StudioState &state)
{
    if (!active_)
        return;
    cleanup_encoder(true);
    destroy_fbo();
    state.export_active = false;
    state.export_status_text = "Export cancelled";
    state.show_toast("Export cancelled", 2.0f);
    hui::sys::log("[GRAPHIX] export cancelled");
}

bool Exporter::write_still(const std::string &path, std::string *err_out)
{
    std::string encoded;
    encoded.reserve(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_));
    int ok = 0;

    if (format_ == ExportFormat::png)
    {
        stbi_write_png_compression_level = 6;
        ok = stbi_write_png_to_func(stbi_append_cb, &encoded, width_, height_, 4, rgba_.data(),
                                    width_ * 4);
    }
    else if (format_ == ExportFormat::jpg)
    {
        ok = stbi_write_jpg_to_func(stbi_append_cb, &encoded, width_, height_, 4, rgba_.data(), 92);
    }
    else if (format_ == ExportFormat::bmp)
    {
        ok = stbi_write_bmp_to_func(stbi_append_cb, &encoded, width_, height_, 4, rgba_.data());
    }
    else if (format_ == ExportFormat::tga)
    {
        stbi_write_tga_with_rle = 1;
        ok = stbi_write_tga_to_func(stbi_append_cb, &encoded, width_, height_, 4, rgba_.data());
    }

    if (!ok || encoded.empty())
    {
        if (err_out)
            *err_out = "Image encode failed";
        return false;
    }

    const std::string write_err = hui::save::write_atomic(path, encoded);
    if (!write_err.empty())
    {
        if (err_out)
            *err_out = write_err;
        return false;
    }
    if (path.rfind("/data/", 0) == 0)
        (void)::chmod(path.c_str(), 0666);
    return true;
}

bool Exporter::begin_gif(const std::string &tmp_path, std::string *err_out)
{
    auto *gw = new GifWriter{};
    const std::uint32_t delay_cs = static_cast<std::uint32_t>(std::max(2, (100 + fps_ / 2) / fps_));
    if (!GifBegin(gw, tmp_path.c_str(), static_cast<std::uint32_t>(width_),
                  static_cast<std::uint32_t>(height_), delay_cs, 8, false))
    {
        delete gw;
        if (err_out)
            *err_out = "Failed to open GIF file";
        return false;
    }
    gif_writer_ = gw;
    return true;
}

bool Exporter::write_gif_frame(std::string *err_out)
{
    auto *gw = static_cast<GifWriter *>(gif_writer_);
    const std::uint32_t delay_cs = static_cast<std::uint32_t>(std::max(2, (100 + fps_ / 2) / fps_));
    if (!gw || !GifWriteFrame(gw, rgba_.data(), static_cast<std::uint32_t>(width_),
                              static_cast<std::uint32_t>(height_), delay_cs, 8, false))
    {
        if (err_out)
            *err_out = "GIF frame encode failed";
        return false;
    }
    return true;
}

bool Exporter::finish_gif(std::string *err_out)
{
    auto *gw = static_cast<GifWriter *>(gif_writer_);
    const bool ok = (gw != nullptr) && GifEnd(gw);
    delete gw;
    gif_writer_ = nullptr;
    if (!ok)
    {
        if (err_out)
            *err_out = "GIF finalize failed";
        return false;
    }
    if (::rename(temp_path_.c_str(), final_path_.c_str()) != 0)
    {
        if (err_out)
            *err_out = std::string("rename: ") + std::strerror(errno);
        return false;
    }
    if (final_path_.rfind("/data/", 0) == 0)
        (void)::chmod(final_path_.c_str(), 0666);
    return true;
}

bool Exporter::begin_mp4(const std::string &tmp_path, std::string *err_out)
{
    (void)tmp_path;
    H264E_create_param_t par{};
    par.width = width_;
    par.height = height_;
    par.gop = fps_;
    par.const_input_flag = 1; // allows non-multiple-of-16 heights like 1080
    par.fine_rate_control_flag = 0;

    int sizeof_persist = 0;
    int sizeof_scratch = 0;
    const int sz_rc = H264E_sizeof(&par, &sizeof_persist, &sizeof_scratch);
    if (sz_rc != H264E_STATUS_SUCCESS || sizeof_persist <= 0 || sizeof_scratch <= 0)
    {
        if (err_out)
            *err_out = "H.264 sizing failed";
        return false;
    }

    if (::posix_memalign(&h264_enc_, 64, static_cast<std::size_t>(sizeof_persist)) != 0)
        h264_enc_ = nullptr;
    if (::posix_memalign(&h264_scratch_, 64, static_cast<std::size_t>(sizeof_scratch)) != 0)
        h264_scratch_ = nullptr;
    if (!h264_enc_ || !h264_scratch_)
    {
        if (err_out)
            *err_out = "Out of memory for H.264 encoder";
        return false;
    }
    std::memset(h264_enc_, 0, static_cast<std::size_t>(sizeof_persist));
    std::memset(h264_scratch_, 0, static_cast<std::size_t>(sizeof_scratch));

    if (H264E_init(static_cast<H264E_persist_t *>(h264_enc_), &par) != H264E_STATUS_SUCCESS)
    {
        if (err_out)
            *err_out = "H.264 init failed";
        return false;
    }

    mp4_buf_.clear();
    mp4_buf_.reserve(static_cast<std::size_t>(total_frames_) *
                     (width_ >= 1920 ? 60000u : 35000u));

    MP4E_mux_t *mux = MP4E_open(0, 0, &mp4_buf_, mp4_mem_write_cb);
    if (!mux)
    {
        if (err_out)
            *err_out = "MP4 mux open failed";
        return false;
    }
    mp4_mux_ = mux;

    auto *wr = new mp4_h26x_writer_t{};
    if (mp4_h26x_write_init(wr, mux, width_, height_, 0) != MP4E_STATUS_OK)
    {
        delete wr;
        if (err_out)
            *err_out = "MP4 H.264 track init failed";
        return false;
    }
    mp4_h264_ = wr;

    const std::size_t y_size = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    yuv_y_.resize(y_size);
    yuv_u_.resize(y_size / 4u);
    yuv_v_.resize(y_size / 4u);
    return true;
}

void Exporter::convert_rgba_to_i420()
{
    // BT.601 studio-range RGB -> YUV420p (matches standard PS5/browser/X decoders)
    const int w = width_;
    const int h = height_;
    const int cw = w / 2;
    for (int y = 0; y < h; y += 2)
    {
        const std::uint8_t *r0 = rgba_.data() + static_cast<std::size_t>(y) * w * 4u;
        const std::uint8_t *r1 = rgba_.data() + static_cast<std::size_t>(y + 1) * w * 4u;
        std::uint8_t *y0 = yuv_y_.data() + static_cast<std::size_t>(y) * w;
        std::uint8_t *y1 = yuv_y_.data() + static_cast<std::size_t>(y + 1) * w;
        std::uint8_t *u_row = yuv_u_.data() + static_cast<std::size_t>(y / 2) * cw;
        std::uint8_t *v_row = yuv_v_.data() + static_cast<std::size_t>(y / 2) * cw;
        for (int x = 0; x < w; x += 2)
        {
            const std::uint8_t *p00 = r0 + x * 4;
            const std::uint8_t *p01 = p00 + 4;
            const std::uint8_t *p10 = r1 + x * 4;
            const std::uint8_t *p11 = p10 + 4;

            y0[x]     = clamp_u8(((66 * p00[0] + 129 * p00[1] + 25 * p00[2] + 128) >> 8) + 16);
            y0[x + 1] = clamp_u8(((66 * p01[0] + 129 * p01[1] + 25 * p01[2] + 128) >> 8) + 16);
            y1[x]     = clamp_u8(((66 * p10[0] + 129 * p10[1] + 25 * p10[2] + 128) >> 8) + 16);
            y1[x + 1] = clamp_u8(((66 * p11[0] + 129 * p11[1] + 25 * p11[2] + 128) >> 8) + 16);

            const int ar = (p00[0] + p01[0] + p10[0] + p11[0] + 2) >> 2;
            const int ag = (p00[1] + p01[1] + p10[1] + p11[1] + 2) >> 2;
            const int ab = (p00[2] + p01[2] + p10[2] + p11[2] + 2) >> 2;
            u_row[x / 2] = clamp_u8(((-38 * ar - 74 * ag + 112 * ab + 128) >> 8) + 128);
            v_row[x / 2] = clamp_u8(((112 * ar - 94 * ag - 18 * ab + 128) >> 8) + 128);
        }
    }
}

bool Exporter::write_mp4_frame(std::string *err_out)
{
    convert_rgba_to_i420();

    H264E_io_yuv_t yuv{};
    yuv.yuv[0] = yuv_y_.data();
    yuv.yuv[1] = yuv_u_.data();
    yuv.yuv[2] = yuv_v_.data();
    yuv.stride[0] = width_;
    yuv.stride[1] = width_ / 2;
    yuv.stride[2] = width_ / 2;

    const int bitrate_bps = (width_ >= 1920) ? 10'000'000 : 6'000'000;
    H264E_run_param_t run{};
    run.encode_speed = 6; // fast & crisp baseline H.264
    run.frame_type = (current_frame_ == 0) ? H264E_FRAME_TYPE_KEY : H264E_FRAME_TYPE_DEFAULT;
    run.desired_frame_bytes = bitrate_bps / (8 * std::max(fps_, 1));
    run.qp_min = 16;
    run.qp_max = 28;

    unsigned char *coded = nullptr;
    int coded_size = 0;
    const int rc = H264E_encode(static_cast<H264E_persist_t *>(h264_enc_),
                                static_cast<H264E_scratch_t *>(h264_scratch_), &run, &yuv, &coded,
                                &coded_size);
    if (rc != H264E_STATUS_SUCCESS || !coded || coded_size <= 0)
    {
        if (err_out)
            *err_out = "H.264 frame encode failed";
        return false;
    }

    auto *wr = static_cast<mp4_h26x_writer_t *>(mp4_h264_);
    const unsigned dur_90k = static_cast<unsigned>(90000 / std::max(fps_, 1));
    const std::uint8_t *p = coded;
    std::size_t rem = static_cast<std::size_t>(coded_size);
    while (rem >= 4)
    {
        const std::size_t nsz = next_nal_size(p, rem);
        if (nsz < 4)
        {
            ++p;
            --rem;
            continue;
        }
        const int mrc = mp4_h26x_write_nal(wr, p, static_cast<int>(nsz), dur_90k);
        if (mrc != MP4E_STATUS_OK)
        {
            const int ntype = (nsz > 4) ? (p[4] & 31) : -1;
            hui::sys::log("[GRAPHIX] mp4_h26x_write_nal rc=%d frame=%d nsz=%zu ntype=%d buf=%zu",
                          mrc, current_frame_, nsz, ntype, mp4_buf_.size());
            if (err_out)
            {
                char eb[64];
                std::snprintf(eb, sizeof(eb), "MP4 mux err %d (f%d)", mrc, current_frame_);
                *err_out = eb;
            }
            return false;
        }
        p += nsz;
        rem -= nsz;
    }
    return true;
}

bool Exporter::finish_mp4(std::string *err_out)
{
    if (mp4_h264_)
    {
        auto *wr = static_cast<mp4_h26x_writer_t *>(mp4_h264_);
        mp4_h26x_write_close(wr);
        delete wr;
        mp4_h264_ = nullptr;
    }
    bool ok = true;
    if (mp4_mux_)
    {
        auto *mux = static_cast<MP4E_mux_t *>(mp4_mux_);
        ok = (MP4E_close(mux) == MP4E_STATUS_OK);
        mp4_mux_ = nullptr;
    }
    if (!ok || mp4_buf_.empty())
    {
        if (err_out)
            *err_out = "MP4 finalize failed";
        return false;
    }
    const std::string write_err = hui::save::write_atomic(final_path_, mp4_buf_);
    if (!write_err.empty())
    {
        if (err_out)
            *err_out = write_err;
        return false;
    }
    if (final_path_.rfind("/data/", 0) == 0)
        (void)::chmod(final_path_.c_str(), 0666);
    return true;
}

} // namespace graphix
