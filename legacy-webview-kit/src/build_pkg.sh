#!/usr/bin/env bash
set -e

export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
if [ ! -f "$HOME/libssl11/usr/lib/x86_64-linux-gnu/libssl.so.1.1" ]; then
  mkdir -p "$HOME/libssl11"
  curl -sL "http://security.ubuntu.com/ubuntu/pool/main/o/openssl/libssl1.1_1.1.1f-1ubuntu2.24_amd64.deb" -o /tmp/libssl11.deb
  dpkg-deb -x /tmp/libssl11.deb "$HOME/libssl11"
  rm -f /tmp/libssl11.deb
fi
export LD_LIBRARY_PATH="$HOME/libssl11/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
OO="$HOME/openorbis/OpenOrbis/PS4Toolchain"
export OO_PS4_TOOLCHAIN="$OO"
PKGTOOL="$OO/bin/linux/PkgTool.Core"
CREATE_GP4="$OO/bin/linux/create-gp4"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
STAGE="/tmp/graphix_pkg_stage"
OUT_DIR="/tmp/graphix_pkg_out"
CONTENT_ID="IV0000-GRFX00001_00-GRAPHIXSTUDIO001"
OUT_PKG="$APP_DIR/graphix_GRFX00001.pkg"

rm -rf "$STAGE" "$OUT_DIR"
mkdir -p "$STAGE/sce_sys/about" "$STAGE/sce_module" "$OUT_DIR"

# 1. Stage binary, modules, offline app0, and artwork (without param.json)
cp -f "$APP_DIR/eboot.bin" "$STAGE/eboot.bin"
cp -f "$APP_DIR/sce_module/libc.prx" "$STAGE/sce_module/libc.prx"
cp -f "$APP_DIR/sce_module/libSceFios2.prx" "$STAGE/sce_module/libSceFios2.prx"
cp -r "$APP_DIR/app0" "$STAGE/app0"
cp -f "$APP_DIR/sce_sys/icon0.png" "$STAGE/sce_sys/icon0.png"
cp -f "$APP_DIR/sce_sys/pic0.png" "$STAGE/sce_sys/pic1.png"
cp -f "$OO/samples/hello_world/sce_sys/about/right.sprx" "$STAGE/sce_sys/about/right.sprx"

cd "$STAGE"

# 2. Generate PS4/PS5 FPKG sce_sys/param.sfo
"$PKGTOOL" sfo_new sce_sys/param.sfo
"$PKGTOOL" sfo_setentry sce_sys/param.sfo APP_TYPE --type Integer --maxsize 4 --value 1
"$PKGTOOL" sfo_setentry sce_sys/param.sfo APP_VER --type Utf8 --maxsize 8 --value '01.00'
"$PKGTOOL" sfo_setentry sce_sys/param.sfo ATTRIBUTE --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry sce_sys/param.sfo CATEGORY --type Utf8 --maxsize 4 --value 'gd'
"$PKGTOOL" sfo_setentry sce_sys/param.sfo CONTENT_ID --type Utf8 --maxsize 48 --value "$CONTENT_ID"
"$PKGTOOL" sfo_setentry sce_sys/param.sfo DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry sce_sys/param.sfo SYSTEM_VER --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry sce_sys/param.sfo TITLE --type Utf8 --maxsize 128 --value 'graphix'
"$PKGTOOL" sfo_setentry sce_sys/param.sfo TITLE_ID --type Utf8 --maxsize 12 --value 'GRFX00001'
"$PKGTOOL" sfo_setentry sce_sys/param.sfo VERSION --type Utf8 --maxsize 8 --value '01.00'

# 3. Generate GP4 project (before pkg.gp4 exists) and build FPKG
FILES=$(find . -type f | sed 's|^\./||' | sort | tr '\n' ' ')
"$CREATE_GP4" -out pkg.gp4 --content-id="$CONTENT_ID" --files "$FILES"
python3 -c '
p = "pkg.gp4"
s = open(p).read()
s = s.replace("<rootdir>", "<rootdir>\n\t\t<dir targ_name=\"app0\">\n\t\t\t<dir targ_name=\"libs\">\n\t\t\t\t<dir targ_name=\"fonts\" />\n\t\t\t</dir>\n\t\t</dir>")
open(p, "w").write(s)
'
"$PKGTOOL" pkg_build pkg.gp4 "$OUT_DIR"

cp -f "$OUT_DIR/${CONTENT_ID}.pkg" "$OUT_PKG"
ls -lh "$OUT_PKG"
