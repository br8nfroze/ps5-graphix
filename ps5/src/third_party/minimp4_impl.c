// GRAPHIX - Separate TU for minimp4 (avoids internal bs_t / nal_put_esc clash with minih264e).
// Compiled under src/third_party/ with warnings suppressed.
// SPDX-License-Identifier: GPL-3.0-or-later

#define _POSIX_C_SOURCE 200809L
#define MINIMP4_ONLY_MUX 1
#define MINIMP4_IMPLEMENTATION
#include "minimp4/minimp4.h"
