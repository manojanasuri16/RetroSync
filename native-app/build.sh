#!/bin/sh
# Builds RetroSync Native (C++ Avkon app, S60 3rd Edition FP1 + FP2) and
# packages it as dist/RetroSync.sis.
#
#   sh native-app/build.sh            FP1 + FP2 builds, icon, signed SIS
#
# 0. builds the QR decoder library rsqrdecode.lib (quirc, see build_qrdecode)
# 1. compiles and links the app with the S60 3rd FP1 SDK (Symbian 9.2, N82)
#    -- this is the binary that ships: what links against 9.2 runs on 9.3 --
# 2. compiles and links it again with the FP2 SDK (Symbian 9.3, N79) as a check
#    (each in a scratch copy under build/, abld's per-SDK files stay out of
#    the source tree)
# 3. makes the icon (SVG-T in a MIF, native mifconv)
# 4. packs and signs the SIS with Ensymble simplesis (self-signed certificate,
#    platform dependency S60 3rd Edition 0x101F7961, any drive)
#
# Needs the toolchains next to the repository (../../symbian-sdk and
# ../../symbian-s60v3-toolchain) and Ensymble + Python 2.7 from
# ../../retrosend/tools (or TOOLS=...). The PC tests do not need any of
# that: sh native-app/tests/run.sh
set -e
cd "$(dirname "$0")"
HERE=$(pwd)
NOKIA=$(cd ../.. && pwd)
SDK=${SDK:-$NOKIA/symbian-sdk}
TC=${TC:-$NOKIA/symbian-s60v3-toolchain}
TOOLS=${TOOLS:-$NOKIA/retrosend/tools}
PY=${PY:-$TOOLS/mamba/py27/bin/python2}
ENS=${ENS:-$TOOLS/ensymble/src/ensymble.py}

VERSION=$(sed -n 's/^#define RS_VERSION "\([0-9.]*\)".*/\1/p' engine/rs_engine.h)
[ -n "$VERSION" ] || { echo "RS_VERSION not found in engine/rs_engine.h"; exit 1; }
echo "RetroSync Native $VERSION"

# The QR decoder (quirc, C99, third_party/quirc) as a static library,
# rsqrdecode.lib, compiled here instead of through an .mmp: abld compiles .c
# files with g++ -x c and its C++-only warning flags, which makes cc1 warn
# for every C file. Same code generation flags as gcce.mk (armv5t, APCS,
# soft float, -O2 -fno-unit-at-a-time; quirc's maths in single precision,
# which halves the cost of software floating point); no C library: <stdlib.h> and friends
# come from engine/qr_libc, <limits.h>/<stddef.h>/<stdbool.h> from GCC.
build_qrdecode() {   # in build/<label>, PATH and EPOCROOT set
  gccinc=$(dirname "$(arm-none-symbianelf-gcc -print-libgcc-file-name)")/include
  mkdir -p qrobj
  for f in third_party/quirc/lib/quirc.c third_party/quirc/lib/decode.c \
           third_party/quirc/lib/identify.c third_party/quirc/lib/version_db.c \
           engine/qr_glue.c; do
    o=qrobj/$(basename "$f" .c).o
    echo "$f"
    # -Wno-missing-braces: quirc's "struct quirc_code flipped = {0};"
    arm-none-symbianelf-gcc -std=gnu99 -O2 -fno-unit-at-a-time -march=armv5t -mapcs \
      -msoft-float -fexceptions -pipe -Wall -Wno-missing-braces -nostdinc \
      -Iengine/qr_libc -I"$gccinc" -Ithird_party/quirc/lib -Iengine \
      -DNDEBUG -DQUIRC_FLOAT_TYPE=float -DQUIRC_FIXED_FITNESS -DQUIRC_MAX_GRIDS=8 -D__SYMBIAN32__ -D__GCCE__ -D__EPOC32__ -D__MARM__ -D__EABI__ \
      -D__MARM_ARMV5__ -c "$f" -o "$o" || return 1
  done
  for v in urel udeb; do
    mkdir -p "${EPOCROOT}epoc32/release/armv5/$v"
    rm -f "${EPOCROOT}epoc32/release/armv5/$v/rsqrdecode.lib"
    arm-none-symbianelf-ar rcs "${EPOCROOT}epoc32/release/armv5/$v/rsqrdecode.lib" \
      qrobj/*.o || return 1
  done
}

build_with() {   # $1 = label, $2 = EPOCROOT, $3 = PATH prefix
  label=$1
  rm -rf "build/$label"
  mkdir -p "build/$label"
  cp -r engine symbian third_party "build/$label/"
  (
    export EPOCROOT=$2
    export PATH=$3:$PATH
    cd "build/$label"
    build_qrdecode >"build.log" 2>&1 || echo "error: rsqrdecode.lib failed" >>"build.log"
    cd symbian/group
    bldmake bldfiles >>"../../build.log" 2>&1
    abld build gcce urel >>"../../build.log" 2>&1
  ) || true
  rel="$2epoc32/release/gcce/urel"
  z="$2epoc32/data/z"
  # abld does not always return an error code: look at what it produced
  if grep -qE "\*\*\*|error:|Error:|undefined reference" "build/$label/build.log" ||
     [ ! -f "$rel/retrosync_native.exe" ]; then
    echo "$label build failed:"
    grep -E "\*\*\*|error|Error|undefined|warning" "build/$label/build.log" | head -60
    exit 1
  fi
  mkdir -p "build/$label/out"
  cp "$rel/retrosync_native.exe" "$z/resource/apps/retrosync_native.rsc" \
     "$z/private/10003a3f/import/apps/retrosync_native_reg.rsc" "build/$label/out/"
  grep -iE "warning" "build/$label/build.log" | grep -v "^make" | head -20 || true
  echo "$label: $(ls -l build/$label/out/retrosync_native.exe | awk '{print $5}') bytes"
}

build_with fp1 "$TC/s60_31/" "$TC/gnupoc-bin:$TC/csl-gcc/bin"
build_with fp2 "$SDK/s60_32/" "$SDK/gnupoc-bin:$SDK/csl-gcc/bin"

# icon: the SVG-T goes into the MIF as is (S60 3rd renders plain SVG-T)
mkdir -p build/icon
"$SDK/csl-gcc/bin/mifconv" build/icon/retrosync_native_aif.mif /c32 \
  symbian/gfx/retrosync_native.svg >build/icon/mifconv.log 2>&1 || {
  cat build/icon/mifconv.log; exit 1; }

# certificate: self-signed, valid 2008-2037 (installs with the clock set back)
mkdir -p cert
if [ ! -f cert/retrosync_native_key.pem ]; then
  openssl req -x509 -newkey rsa:1024 -sha1 -nodes \
    -not_before 20080101000000Z -not_after 20371231000000Z \
    -subj "/CN=RetroSync/O=RetroSync" \
    -keyout cert/retrosync_native_key.pem -out cert/retrosync_native_cert.pem 2>/dev/null
  openssl rsa -in cert/retrosync_native_key.pem -traditional \
    -out cert/retrosync_native_key.pem 2>/dev/null
fi

# the package tree, exactly as it lands on the phone (!: = any drive)
rm -rf build/sis && mkdir -p build/sis/sys/bin build/sis/resource/apps \
  build/sis/private/10003a3f/import/apps
cp build/fp1/out/retrosync_native.exe build/sis/sys/bin/
cp build/fp1/out/retrosync_native.rsc build/sis/resource/apps/
cp build/icon/retrosync_native_aif.mif build/sis/resource/apps/
cp build/fp1/out/retrosync_native_reg.rsc build/sis/private/10003a3f/import/apps/

[ -x "$PY" ] || { echo "no Python 2.7 at $PY"; exit 1; }
[ -f "$ENS" ] || { echo "no Ensymble at $ENS"; exit 1; }
mkdir -p dist
"$PY" "$ENS" simplesis --uid=0xE7A3D5CC --version="$VERSION" \
  --caption="RetroSync" --vendor="RetroSync" \
  --cert=cert/retrosync_native_cert.pem --privkey=cert/retrosync_native_key.pem \
  build/sis dist/RetroSync.sis </dev/null >build/simplesis.log 2>&1 || {
  cat build/simplesis.log; exit 1; }
cp build/fp1/out/retrosync_native.exe dist/retrosync_native.exe
(cd dist && sha256sum RetroSync.sis > SHA256SUMS.txt)
ls -la dist
