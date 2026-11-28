#!/bin/sh
# Builds the phone package from the Python sources.
#
#   dist/RetroSync.sis        the app (needs Python for S60 1.4.5 installed)
#   dist/retrosync.py         the app as a script, for the Python Script Shell
#   dist/rssync.py            its engine module, next to it
#   dist/SHA256SUMS.txt
#
# Run tools/setup.sh once first: it downloads the SIS packager (Ensymble) and
# a private Python 2.7 for it. Nothing is installed system-wide.
#
#   ./build_sis.sh
#   TOOLS=/path/to/tools ./build_sis.sh        use a tools/ copy from elsewhere
set -e
cd "$(dirname "$0")"

TOOLS=${TOOLS:-../tools}
PY=${PY:-$TOOLS/mamba/py27/bin/python2}
ENS=${ENS:-$TOOLS/ensymble/src/ensymble.py}

[ -x "$PY" ] || { echo "no Python 2.7 at $PY -- run tools/setup.sh first"; exit 1; }
[ -f "$ENS" ] || { echo "no Ensymble at $ENS -- run tools/setup.sh first"; exit 1; }

VERSION=$(sed -n 's/^VERSION = u"\([0-9.]*\)".*/\1/p' retrosync.py | head -1)
[ -n "$VERSION" ] || { echo "VERSION not found in retrosync.py"; exit 1; }
echo "building RetroSync $VERSION"
mkdir -p build dist cert

# Self-signed certificate, valid far enough that the app also installs when the
# phone's clock is set back to 2009 (Nokia's own runtime certificate expired).
if [ ! -f cert/retrosync_key.pem ]; then
  if ! openssl req -x509 -newkey rsa:1024 -sha1 -nodes \
      -not_before 20080101000000Z -not_after 20371231000000Z \
      -subj "/CN=RetroSync/O=RetroSync" \
      -keyout cert/retrosync_key.pem -out cert/retrosync_cert.pem 2>/dev/null; then
    openssl req -x509 -newkey rsa:1024 -sha1 -nodes -days 7300 \
      -subj "/CN=RetroSync/O=RetroSync" \
      -keyout cert/retrosync_key.pem -out cert/retrosync_cert.pem
  fi
  openssl rsa -in cert/retrosync_key.pem -traditional -out cert/retrosync_key.pem
fi

# The installed app is split into modules (less memory at start-up than one
# big file), plus the tiny starter that shows any loading error on screen.
rm -rf build/app && mkdir -p build/app
cp launcher.py build/app/default.py
cp retrosync.py build/app/retrosync_app.py
cp rssync.py build/app/rssync.py
for f in build/app/*.py; do
  python3 tools/check_py22.py "$f" >/dev/null || {
    echo "Python 2.2 check failed for $f:"; python3 tools/check_py22.py "$f"; exit 1; }
done
echo "Python 2.2 check: OK"

# Memory card or phone memory: retrosync_rscfix.exe, run once by the installer,
# puts appuifw's resource file on the app's drive (native/build.sh builds it).
EXTRAS=""
if [ -f ../native/out/retrosync_rscfix.exe ]; then
  mkdir -p build/app/root/sys/bin build/app/root/resource/retrosync
  cp ../native/out/retrosync_rscfix.exe build/app/root/sys/bin/
  cp rscfix/appuifwmodule.rsc build/app/root/resource/retrosync/
  EXTRAS="--extrasdir=root"
  echo "including retrosync_rscfix.exe (any-drive install)"
else
  echo "WARNING: ../native/out/retrosync_rscfix.exe not built (native/build.sh):"
  echo "         the app will only start on the same drive as Python for S60"
fi

$PY tools/py2sis_rscfix.py "$(dirname $ENS)" \
  --uid=0xE7A3D5CA --appname=RetroSync --version="$VERSION" \
  --caption=RetroSync --shortcaption=RetroSync --vendor=RetroSync \
  --icon=icon.svg \
  --caps=NetworkServices+LocalServices+ReadUserData+WriteUserData+UserEnvironment \
  --heapsize=4k,8M \
  --cert=cert/retrosync_cert.pem --privkey=cert/retrosync_key.pem \
  $EXTRAS build/app dist/RetroSync-app-only.sis </dev/null >build/py2sis.log 2>&1 || {
    echo "py2sis failed:"; tail -20 build/py2sis.log; exit 1; }
grep "rscfix" build/py2sis.log || true

# THE package: dist/RetroSync.sis = RetroSync + the Python for S60 1.4.5 runtime
# (Nokia, Apache 2.0, embedded unmodified with its own UID, version and
# signatures; the installer skips it if the same version is already installed).
# dist/RetroSync-app-only.sis is the app alone, for phones that have Python.
PYS60_SIS=${PYS60_SIS:-$(cd .. && pwd)/phone-installs/PythonForS60_1_4_5_3rdEd.sis}
[ -f "$PYS60_SIS" ] || { echo "missing $PYS60_SIS (Python for S60 1.4.5 runtime, set PYS60_SIS)"; exit 1; }
$PY "$ENS" mergesis --cert=cert/retrosync_cert.pem --privkey=cert/retrosync_key.pem \
  dist/RetroSync-app-only.sis "$PYS60_SIS" dist/RetroSync.sis </dev/null >build/mergesis.log 2>&1 || {
    cat build/mergesis.log; exit 1; }
echo "built dist/RetroSync.sis (app + Python for S60 runtime)"

# For the Python Script Shell: both files, side by side.
cp retrosync.py rssync.py dist/
(cd dist && sha256sum RetroSync.sis RetroSync-app-only.sis > SHA256SUMS.txt)
ls -la dist
