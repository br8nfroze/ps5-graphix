#!/usr/bin/env bash
set -e

ROOT="$HOME/llvm18/root"
export LD_LIBRARY_PATH="$ROOT/usr/lib/x86_64-linux-gnu:$ROOT/usr/lib/llvm-18/lib:${LD_LIBRARY_PATH:-}"
export PATH="$ROOT/usr/lib/llvm-18/bin:/usr/bin:/bin"
export LLVM_CONFIG="$HOME/llvm18/my-llvm-config"

SDK="$HOME/ps5sdk/ps5-payload-sdk"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="$(cd "$SCRIPT_DIR/.." && pwd)"

echo "1. Compiling H.264 + MP4 encoder object..."
"$SDK/bin/prospero-clang" -c -O2 \
  -Wno-unused-function -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers \
  -I"$APP/src" "$APP/src/mp4_encoder.c" -o /tmp/mp4_encoder.o

echo "2. Compiling silent background HTTP daemon graphix.elf..."
"$SDK/bin/prospero-clang" -Wall -Wextra -O2 -pthread \
  -I"$APP/src" -o "$APP/graphix.elf" "$APP/src/main.c" /tmp/mp4_encoder.o -lpthread

echo "3. Compiling native PS5 deeplinkUri installer install_grfx_tile.elf..."
"$SDK/bin/prospero-clang" -Wall -Wextra -O2 \
  -o "$APP/install_grfx_tile.elf" "$APP/src/install_tile.c" \
  -lSceIpmi -lSceAppInstUtil -lSceUserService -lSceSystemService

rm -f /tmp/mp4_encoder.o

echo "=== BUILD SUCCESS ==="
ls -lh "$APP/graphix.elf" "$APP/install_grfx_tile.elf"
