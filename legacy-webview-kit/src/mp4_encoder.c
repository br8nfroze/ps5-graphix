#include "mp4_encoder.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef __BYTE_ORDER
#define __BYTE_ORDER __BYTE_ORDER__
#endif
#ifndef __BIG_ENDIAN
#define __BIG_ENDIAN __ORDER_BIG_ENDIAN__
#endif
#ifndef __LITTLE_ENDIAN
#define __LITTLE_ENDIAN __ORDER_LITTLE_ENDIAN__
#endif

#define H264E_MAX_THREADS 0
#define H264E_SVC_API 0
#define MINIH264_IMPLEMENTATION
#include "minih264e.h"

#if __BYTE_ORDER == __BIG_ENDIAN
#error "minih264e must compile in little-endian mode on PS5 x86_64"
#endif

#define MINIMP4_IMPLEMENTATION
#define bs_t minimp4_bs_t
#define nal_put_esc minimp4_nal_put_esc
#include "minimp4.h"

struct mp4_enc_session {
    int width;
    int height;
    int fps;
    int frame_count;
    unsigned frame_duration_90k;
    int desired_frame_bytes;
    char output_path[768];
    FILE *fout;
    H264E_persist_t *enc;
    H264E_scratch_t *scratch;
    unsigned char *aligned_yuv;
    size_t aligned_yuv_cap;
    MP4E_mux_t *mux;
    mp4_h26x_writer_t mp4wr;
};

static void set_err(char *err_buf, size_t err_size, const char *msg) {
    if (err_buf && err_size > 0) {
        snprintf(err_buf, err_size, "%s", msg ? msg : "unknown error");
    }
}

static int mp4_write_callback(int64_t offset, const void *buffer, size_t size, void *token) {
    FILE *f = (FILE *)token;
    if (!f) return -1;
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0) return -1;
    if (size == 0) return 0;
    return fwrite(buffer, 1, size, f) != size;
}

const char *mp4_enc_get_path(const mp4_enc_session_t *sess) {
    return sess ? sess->output_path : "";
}

int mp4_enc_start(
    mp4_enc_session_t **out_sess,
    const char *output_path,
    int width,
    int height,
    int fps,
    char *err_buf,
    size_t err_size
) {
    if (!out_sess || !output_path || output_path[0] == '\0') {
        set_err(err_buf, err_size, "invalid output path");
        return -1;
    }
    if (width < 320 || width > 1920 || (width & 1) != 0 ||
        height < 240 || height > 1080 || (height & 1) != 0) {
        set_err(err_buf, err_size, "width/height must be even and within 320x240..1920x1080");
        return -1;
    }
    if (fps < 15 || fps > 60) {
        set_err(err_buf, err_size, "fps must be between 15 and 60");
        return -1;
    }
    if (strlen(output_path) >= sizeof(((mp4_enc_session_t *)0)->output_path)) {
        set_err(err_buf, err_size, "output path too long");
        return -1;
    }

    mp4_enc_session_t *sess = (mp4_enc_session_t *)calloc(1, sizeof(mp4_enc_session_t));
    if (!sess) {
        set_err(err_buf, err_size, "out of memory allocating session");
        return -1;
    }

    sess->width = width;
    sess->height = height;
    sess->fps = fps;
    sess->frame_duration_90k = (unsigned)(90000 / fps);
    snprintf(sess->output_path, sizeof(sess->output_path), "%s", output_path);

    int bitrate = (width >= 1920)
        ? (fps >= 50 ? 14000000 : 10000000)
        : (fps >= 50 ? 9000000 : 6000000);
    sess->desired_frame_bytes = bitrate / (8 * fps);

    sess->fout = fopen(output_path, "wb");
    if (!sess->fout) {
        char msg[256];
        snprintf(msg, sizeof(msg), "cannot open %s (%s)", output_path, strerror(errno));
        set_err(err_buf, err_size, msg);
        free(sess);
        return -1;
    }

    H264E_create_param_t par;
    memset(&par, 0, sizeof(par));
    par.width = width;
    par.height = height;
    par.gop = fps;
    par.vbv_size_bytes = bitrate / 8;
    par.const_input_flag = 1;
    par.fine_rate_control_flag = 0;
    par.enableNEON = 0;

    int sizeof_persist = 0;
    int sizeof_scratch = 0;
    int h_err = H264E_sizeof(&par, &sizeof_persist, &sizeof_scratch);
    if (h_err != H264E_STATUS_SUCCESS || sizeof_persist <= 0 || sizeof_scratch <= 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "H264E_sizeof failed (%d)", h_err);
        set_err(err_buf, err_size, msg);
        fclose(sess->fout);
        unlink(output_path);
        free(sess);
        return -1;
    }

    if (posix_memalign((void **)&sess->enc, 64, (size_t)sizeof_persist) != 0) sess->enc = NULL;
    if (posix_memalign((void **)&sess->scratch, 64, (size_t)sizeof_scratch) != 0) sess->scratch = NULL;
    if (!sess->enc || !sess->scratch) {
        set_err(err_buf, err_size, "out of memory allocating H264 buffers");
        free(sess->enc);
        free(sess->scratch);
        fclose(sess->fout);
        unlink(output_path);
        free(sess);
        return -1;
    }

    h_err = H264E_init(sess->enc, &par);
    if (h_err != H264E_STATUS_SUCCESS) {
        char msg[128];
        snprintf(msg, sizeof(msg), "H264E_init failed (%d)", h_err);
        set_err(err_buf, err_size, msg);
        free(sess->enc);
        free(sess->scratch);
        fclose(sess->fout);
        unlink(output_path);
        free(sess);
        return -1;
    }

    sess->mux = MP4E_open(0, 0, sess->fout, mp4_write_callback);
    if (!sess->mux) {
        set_err(err_buf, err_size, "MP4E_open failed");
        free(sess->enc);
        free(sess->scratch);
        fclose(sess->fout);
        unlink(output_path);
        free(sess);
        return -1;
    }

    if (mp4_h26x_write_init(&sess->mp4wr, sess->mux, width, height, 0) != MP4E_STATUS_OK) {
        set_err(err_buf, err_size, "mp4_h26x_write_init failed");
        MP4E_close(sess->mux);
        free(sess->enc);
        free(sess->scratch);
        fclose(sess->fout);
        unlink(output_path);
        free(sess);
        return -1;
    }

    *out_sess = sess;
    return 0;
}

int mp4_enc_write_i420(
    mp4_enc_session_t *sess,
    const unsigned char *i420_data,
    size_t i420_len,
    char *err_buf,
    size_t err_size
) {
    if (!sess || !i420_data) {
        set_err(err_buf, err_size, "no active export session");
        return -1;
    }

    size_t y_size = (size_t)sess->width * (size_t)sess->height;
    size_t expected = y_size + (y_size / 2);
    if (i420_len != expected) {
        char msg[128];
        snprintf(msg, sizeof(msg), "unexpected I420 frame size (%zu != %zu)", i420_len, expected);
        set_err(err_buf, err_size, msg);
        return -1;
    }

    const unsigned char *src = i420_data;
    uintptr_t align_mask = (uintptr_t)src | (uintptr_t)(src + y_size) | (uintptr_t)(src + y_size + (y_size / 4));
    if ((align_mask & 15) != 0) {
        if (!sess->aligned_yuv || sess->aligned_yuv_cap < expected) {
            free(sess->aligned_yuv);
            sess->aligned_yuv = NULL;
            sess->aligned_yuv_cap = 0;
            if (posix_memalign((void **)&sess->aligned_yuv, 64, expected) != 0 || !sess->aligned_yuv) {
                set_err(err_buf, err_size, "out of memory allocating aligned YUV buffer");
                return -1;
            }
            sess->aligned_yuv_cap = expected;
        }
        memcpy(sess->aligned_yuv, i420_data, expected);
        src = sess->aligned_yuv;
    }

    H264E_io_yuv_t yuv;
    memset(&yuv, 0, sizeof(yuv));
    yuv.yuv[0] = (unsigned char *)src;
    yuv.yuv[1] = (unsigned char *)(src + y_size);
    yuv.yuv[2] = (unsigned char *)(src + y_size + (y_size / 4));
    yuv.stride[0] = sess->width;
    yuv.stride[1] = sess->width / 2;
    yuv.stride[2] = sess->width / 2;

    H264E_run_param_t rp;
    memset(&rp, 0, sizeof(rp));
    rp.encode_speed = 6;
    rp.desired_frame_bytes = sess->desired_frame_bytes;
    rp.qp_min = 16;
    rp.qp_max = 36;
    rp.desired_nalu_bytes = 0;

    unsigned char *coded_data = NULL;
    int sizeof_coded_data = 0;
    int h_err = H264E_encode(sess->enc, sess->scratch, &rp, &yuv, &coded_data, &sizeof_coded_data);
    if (h_err != H264E_STATUS_SUCCESS || !coded_data || sizeof_coded_data <= 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "H264E_encode failed (%d)", h_err);
        set_err(err_buf, err_size, msg);
        return -1;
    }

    int m_err = mp4_h26x_write_nal(&sess->mp4wr, coded_data, sizeof_coded_data, sess->frame_duration_90k);
    if (m_err != MP4E_STATUS_OK) {
        char msg[128];
        snprintf(msg, sizeof(msg), "mp4_h26x_write_nal failed (%d)", m_err);
        set_err(err_buf, err_size, msg);
        return -1;
    }

    sess->frame_count++;
    return 0;
}

int mp4_enc_finish(
    mp4_enc_session_t *sess,
    long long *out_bytes,
    int *out_frames
) {
    if (!sess) return -1;

    int frames = sess->frame_count;
    mp4_h26x_write_close(&sess->mp4wr);
    int close_err = MP4E_close(sess->mux);
    fflush(sess->fout);
    fclose(sess->fout);

    long long bytes = 0;
    struct stat st;
    if (stat(sess->output_path, &st) == 0) {
        bytes = (long long)st.st_size;
    }

    if (out_bytes) *out_bytes = bytes;
    if (out_frames) *out_frames = frames;

    free(sess->aligned_yuv);
    free(sess->enc);
    free(sess->scratch);
    free(sess);
    return (close_err == MP4E_STATUS_OK) ? 0 : -1;
}

void mp4_enc_cancel(mp4_enc_session_t *sess) {
    if (!sess) return;
    mp4_h26x_write_close(&sess->mp4wr);
    if (sess->mux) MP4E_close(sess->mux);
    if (sess->fout) fclose(sess->fout);
    if (sess->output_path[0] != '\0') unlink(sess->output_path);
    free(sess->aligned_yuv);
    free(sess->enc);
    free(sess->scratch);
    free(sess);
}

static bool buf_has_fourcc(const unsigned char *buf, size_t len, const char *fourcc) {
    if (!buf || len < 4) return false;
    for (size_t i = 0; i + 4 <= len; i++) {
        if (memcmp(buf + i, fourcc, 4) == 0) return true;
    }
    return false;
}

int mp4_enc_run_selftest(
    const char *dir_path,
    int width,
    int height,
    char *report_out,
    size_t report_cap
) {
    if (!dir_path || dir_path[0] == '\0') {
        snprintf(report_out, report_cap, "FAIL stage=dir err=empty dir");
        return -1;
    }

    char test_path[768];
    if (strcmp(dir_path, "/") == 0) {
        snprintf(test_path, sizeof(test_path), "/.graphix_selftest.mp4");
    } else {
        snprintf(test_path, sizeof(test_path), "%s/.graphix_selftest.mp4", dir_path);
    }

    size_t y_size = (size_t)width * (size_t)height;
    size_t frame_len = y_size + (y_size / 2);
    unsigned char *yuv = NULL;
    if (posix_memalign((void **)&yuv, 64, frame_len) != 0 || !yuv) {
        snprintf(report_out, report_cap, "FAIL stage=alloc err=oom");
        return -1;
    }

    mp4_enc_session_t *sess = NULL;
    char err_buf[256] = {0};
    if (mp4_enc_start(&sess, test_path, width, height, 30, err_buf, sizeof(err_buf)) != 0) {
        free(yuv);
        snprintf(report_out, report_cap, "FAIL stage=start err=%s", err_buf);
        return -1;
    }

    for (int f = 0; f < 3; f++) {
        memset(yuv, 24 + f * 48, y_size);
        memset(yuv + y_size, 110 + f * 12, y_size / 4);
        memset(yuv + y_size + (y_size / 4), 140 - f * 10, y_size / 4);
        if (mp4_enc_write_i420(sess, yuv, frame_len, err_buf, sizeof(err_buf)) != 0) {
            mp4_enc_cancel(sess);
            free(yuv);
            snprintf(report_out, report_cap, "FAIL stage=frame_%d err=%s", f, err_buf);
            return -1;
        }
    }
    free(yuv);

    long long bytes = 0;
    int frames = 0;
    if (mp4_enc_finish(sess, &bytes, &frames) != 0) {
        unlink(test_path);
        snprintf(report_out, report_cap, "FAIL stage=finish err=MP4E_close failed");
        return -1;
    }

    if (bytes <= 4096 || bytes > 4 * 1024 * 1024) {
        unlink(test_path);
        snprintf(report_out, report_cap, "FAIL stage=size err=unexpected size %lld", bytes);
        return -1;
    }

    FILE *fp = fopen(test_path, "rb");
    if (!fp) {
        unlink(test_path);
        snprintf(report_out, report_cap, "FAIL stage=readback err=%s", strerror(errno));
        return -1;
    }
    unsigned char *file_buf = (unsigned char *)malloc((size_t)bytes);
    if (!file_buf) {
        fclose(fp);
        unlink(test_path);
        snprintf(report_out, report_cap, "FAIL stage=readback err=oom");
        return -1;
    }
    size_t nread = fread(file_buf, 1, (size_t)bytes, fp);
    fclose(fp);
    unlink(test_path);

    bool has_ftyp = buf_has_fourcc(file_buf, nread, "ftyp");
    bool has_mdat = buf_has_fourcc(file_buf, nread, "mdat");
    bool has_moov = buf_has_fourcc(file_buf, nread, "moov");
    bool has_avc1 = buf_has_fourcc(file_buf, nread, "avc1");
    bool has_avcC = buf_has_fourcc(file_buf, nread, "avcC");
    free(file_buf);

    if (!has_ftyp || !has_mdat || !has_moov || !has_avc1 || !has_avcC) {
        snprintf(
            report_out, report_cap,
            "FAIL stage=boxes ftyp=%d mdat=%d moov=%d avc1=%d avcC=%d bytes=%lld",
            has_ftyp, has_mdat, has_moov, has_avc1, has_avcC, bytes
        );
        return -1;
    }

    snprintf(
        report_out, report_cap,
        "OK frames=%d bytes=%lld boxes=ftyp,mdat,moov,avc1,avcC",
        frames, bytes
    );
    return 0;
}
