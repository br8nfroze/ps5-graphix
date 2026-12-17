// GRAPHIX - Single-TU implementations for stb_image_write, stb_truetype, and minih264e.
// Compiled under src/third_party/ with warnings suppressed.
// SPDX-License-Identifier: GPL-3.0-or-later

#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../third_party/stb/stb_image_write.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "../../third_party/stb/stb_truetype.h"

#define H264E_SVC_API 0
#define H264E_MAX_THREADS 0
#define H264E_ENABLE_DENOISE 0
#define MINIH264_IMPLEMENTATION
#include "minih264/minih264e.h"
