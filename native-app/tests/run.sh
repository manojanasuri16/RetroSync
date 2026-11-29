#!/bin/sh
# Builds the portable C++ sync engine and the QR decoder for the PC (g++/gcc,
# no Symbian needed) and runs the tests:
#   - test_native.py: the engine end to end against the real pc/retrosyncd.py
#   - test_mirror.py: "delete on this phone when deleted on Android", against
#     retrosyncd and (when android/engine/build/libs/engine-all.jar is built)
#     the Android app's Kotlin server
#   - test_folders.py: choosing phone folders (paths, names, presets)
#   - test_qr.py: "Scan QR to pair" (quirc decoder + pairing payload parser)
#   sh native-app/tests/run.sh            all tests
#   sh native-app/tests/run.sh -k Conflicts
#   QR_ONLY=1 sh native-app/tests/run.sh  only the QR tests
#   SAN="-fsanitize=address,undefined -fno-omit-frame-pointer" sh native-app/tests/run.sh
#                                          the same under AddressSanitizer + UBSan
set -e
cd "$(dirname "$0")/.."
mkdir -p build/qr
CXX=${CXX:-g++}
CC=${CC:-gcc}
# -std=gnu++98 and no STL/libc++ features: the same sources build with GCCE 3.4
CXXFLAGS="-std=gnu++98 -O2 -g -Wall -Wextra -Wno-unused-parameter -fno-exceptions -fno-rtti ${SAN}"
QPROF="-DRS_QR_PROFILE"
if [ -z "$QR_ONLY" ]; then
  $CXX $CXXFLAGS -o build/rssync_cli \
    engine/rs_core.cpp engine/rs_engine.cpp engine/rs_config.cpp engine/rs_folders.cpp \
    pc/rs_posix.cpp pc/rssync_cli.cpp
fi
# quirc as on the phone: C99, only engine/qr_libc/ (the shims) and the
# compiler's own headers, no C library headers
QCFLAGS="-std=gnu99 -O2 -g -Wall -Wno-sign-compare -Wno-unused-parameter -DNDEBUG -DQUIRC_FLOAT_TYPE=float -DQUIRC_FIXED_FITNESS -DQUIRC_MAX_GRIDS=8 $QPROF ${SAN} \
  -Iengine/qr_libc -Ithird_party/quirc/lib"
for f in quirc decode identify version_db; do
  $CC $QCFLAGS -c third_party/quirc/lib/$f.c -o build/qr/$f.o
done
$CC $QCFLAGS -Wextra -c engine/qr_glue.c -o build/qr/qr_glue.o
$CXX $CXXFLAGS $QPROF -o build/rsqr_cli engine/qr_scan.cpp engine/qr_libc.cpp engine/rs_core.cpp \
  pc/rsqr_cli.cpp build/qr/quirc.o build/qr/decode.o build/qr/identify.o \
  build/qr/version_db.o build/qr/qr_glue.o
if [ -z "$QR_ONLY" ]; then
  python3 tests/test_native.py "$@"
  (cd tests && python3 test_mirror.py "$@")
  python3 tests/test_folders.py "$@"
fi
python3 tests/test_qr.py "$@"
