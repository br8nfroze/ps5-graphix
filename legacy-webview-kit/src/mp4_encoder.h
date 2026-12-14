#ifndef GRAPHIX_MP4_ENCODER_H
#define GRAPHIX_MP4_ENCODER_H

#include <stddef.h>

typedef struct mp4_enc_session mp4_enc_session_t;

int mp4_enc_start(
    mp4_enc_session_t **out_sess,
    const char *output_path,
    int width,
    int height,
    int fps,
    char *err_buf,
    size_t err_size
);

int mp4_enc_write_i420(
    mp4_enc_session_t *sess,
    const unsigned char *i420_data,
    size_t i420_len,
    char *err_buf,
    size_t err_size
);

int mp4_enc_finish(
    mp4_enc_session_t *sess,
    long long *out_bytes,
    int *out_frames
);

void mp4_enc_cancel(mp4_enc_session_t *sess);

const char *mp4_enc_get_path(const mp4_enc_session_t *sess);

int mp4_enc_run_selftest(
    const char *dir_path,
    int width,
    int height,
    char *report_out,
    size_t report_cap
);

#endif
