#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

export PATH="${DOTNET_ROOT:-$HOME/.dotnet}:${PS5_PAYLOAD_SDK:-$HOME/ps5sdk/ps5-payload-sdk}/bin:$PATH"
SDK_ROOT="${SHARPPROSPERO_ROOT:-$REPO_ROOT/../SharpProspero}"
PROJ_DIR="$SCRIPT_DIR"
PROJ_FILE="$PROJ_DIR/GraphixApp.csproj"
OUT_DIR="$PROJ_DIR/out/module"
CONFIG="Release"
RID="linux-x64"
OBJ_FILE="$PROJ_DIR/obj/$CONFIG/net10.0/$RID/native/GraphixApp.o"
SUPPORT_DIR="$PROJ_DIR/obj/$CONFIG/net10.0/$RID/runtime-support"
BINDGEN="$SDK_ROOT/tools/SharpProspero.Bindings.Generator/SharpProspero.Bindings.Generator.csproj"
LLVM_ROOT="${LLVM18_ROOT:-$HOME/llvm18/root}"

echo "== 1. Compile (NativeAOT -> ELF object) =="
rm -f "$OBJ_FILE"
set +e
PUB_LOG=$(dotnet publish "$PROJ_FILE" -c "$CONFIG" -r "$RID" -p:SharpProsperoRoot="$SDK_ROOT" --nologo 2>&1)
set -e
if [ ! -f "$OBJ_FILE" ]; then
  echo "$PUB_LOG"
  echo "ERROR: $OBJ_FILE was not produced!"
  exit 1
fi
echo "  OK: $(ls -lh "$OBJ_FILE")"

echo "== 2. Gather NativeAOT runtime archives =="
mkdir -p "$SUPPORT_DIR"
NATIVE_DIR=$(find "${NUGET_PACKAGES:-$HOME/.nuget/packages}/microsoft.netcore.app.runtime.nativeaot.linux-x64" -type d -name native 2>/dev/null | sort -V | tail -n 1)
if [ -z "$NATIVE_DIR" ]; then
  echo "ERROR: Could not find NativeAOT runtime pack in ~/.nuget/packages"
  exit 1
fi
echo "  Runtime pack: $NATIVE_DIR"
for n in libbootstrapper.o libRuntime.WorkstationGC.a libRuntime.VxsortDisabled.a \
         libeventpipe-disabled.a libstandalonegc-disabled.a libaotminipal.a libstdc++compat.a \
         libSystem.Native.a libz.a libbrotlienc.a libbrotlidec.a libbrotlicommon.a \
         libSystem.IO.Compression.Native.a; do
  [ -f "$NATIVE_DIR/$n" ] && cp -f "$NATIVE_DIR/$n" "$SUPPORT_DIR/$n"
done

cat > /tmp/compat_net10.c << 'EOF'
#include <stddef.h>
void *calloc(size_t nmemb, size_t size);
void free(void *ptr);

void *__dso_handle = (void *)0;
void *__sched_cpualloc(size_t count) {
  size_t bytes = (count + 63) / 8;
  if (bytes < 128) bytes = 128;
  return calloc(1, bytes);
}
void __sched_cpufree(void *set) { free(set); }
int __isoc99_fscanf(void *stream, const char *fmt, ...) { (void)stream; (void)fmt; return -1; }
int fgetc(void *stream) { (void)stream; return -1; }
unsigned int getegid(void) { return 0; }
int seteuid(unsigned int uid) { (void)uid; return 0; }
EOF
LD_LIBRARY_PATH="$LLVM_ROOT/usr/lib/x86_64-linux-gnu:$LLVM_ROOT/usr/lib/llvm-18/lib:${LD_LIBRARY_PATH:-}" \
  "$LLVM_ROOT/usr/bin/clang-18" -target x86_64-unknown-freebsd -O2 -fPIC -c /tmp/compat_net10.c -o "$SUPPORT_DIR/compat_net10.o"

echo "== 3. Link (SharpProspero -> eboot.bin) =="
mkdir -p "$OUT_DIR"
dotnet msbuild "$PROJ_FILE" /t:ProsperoLink \
  /p:Configuration="$CONFIG" \
  /p:ProsperoObjectFile="$OBJ_FILE" \
  /p:ProsperoRuntimePack="$SUPPORT_DIR" \
  /p:OutputPath="$OUT_DIR/" \
  /p:SharpProsperoRoot="$SDK_ROOT" \
  /nologo

echo "== 4. Copy sce_sys + generate icon0.dds/pic0.dds =="
rm -rf "$OUT_DIR/sce_sys"
cp -r "$PROJ_DIR/sce_sys" "$OUT_DIR/sce_sys"
dotnet run --no-build --project "$BINDGEN" -c "$CONFIG" -- sceassets --folder "$OUT_DIR/sce_sys"

echo "== 5. Check modules & validate param.json & sysver =="
dotnet run --no-build --project "$BINDGEN" -c "$CONFIG" -- modules --module "$OUT_DIR/eboot.bin" --folder "$OUT_DIR/sce_module" || true
dotnet run --no-build --project "$BINDGEN" -c "$CONFIG" -- param --folder "$OUT_DIR" --apply
dotnet run --no-build --project "$BINDGEN" -c "$CONFIG" -- sysver --folder "$OUT_DIR" --policy match --apply || true

echo "== 6. Sign eboot.bin into PS5 SELF container =="
dotnet run --no-build --project "$BINDGEN" -c "$CONFIG" -- self --sign --in "$OUT_DIR/eboot.bin" --out "$OUT_DIR/eboot.bin"
if [ -d "$OUT_DIR/sce_module" ]; then
  for m in "$OUT_DIR/sce_module"/*.prx "$OUT_DIR/sce_module"/*.sprx; do
    [ -f "$m" ] && dotnet run --no-build --project "$BINDGEN" -c "$CONFIG" -- self --sign --in "$m" --out "$m"
  done
fi

echo "== 7. Stage bgm.wav & bundled web/ UI =="
cp -f "$PROJ_DIR/bgm.wav" "$OUT_DIR/bgm.wav"
rm -rf "$OUT_DIR/web"
mkdir -p "$OUT_DIR/web/libs"
cp -f "$REPO_ROOT/ps5-app/app0/index.html" "$OUT_DIR/web/index.html"
for f in "$REPO_ROOT/ps5-app/app0/libs"/*; do
  base=$(basename "$f")
  [ "$base" = "bgm.mp3" ] && continue
  cp -rf "$f" "$OUT_DIR/web/libs/$base"
done

echo "=== NATIVE PS5 BUILD SUCCESS ==="
ls -lh "$OUT_DIR" "$OUT_DIR/sce_sys"
