#!/bin/sh
# Compiles an installer script with Inno Setup under Wine.
#   build-installer.sh STAGEDIR OUTDIR [VERSION] [LABEL] [server|viewer]
# STAGEDIR is the folder build.sh stages (build/stage for the server,
# build/viewer-stage for the viewer: the exes, their DLLs, locale). The
# script is /work/src/release/winvnc.iss.in (server) or
# heraldvnc-viewer.iss.in (viewer) with its @VARS@ filled in. The viewer
# also gets a zip of the same files, for running it without installing.
set -eu
STAGE=${1:?stage folder}
OUT=${2:?output folder}
VERSION=${3:-0.0.0}
LABEL=${4:-local}
KIND=${5:-server}
SRC=/work/src
case $KIND in
  server) ISS=winvnc.iss.in NAME=heraldvnc-server-$VERSION ;;
  viewer) ISS=heraldvnc-viewer.iss.in NAME=heraldvnc-viewer-$VERSION ;;
  *) echo "server or viewer, not $KIND" >&2; exit 1 ;;
esac

# The prefix is read-only data in the image; Wine wants one the user owns
export HOME=${HOME:-/tmp}
[ -w "$HOME" ] || HOME=/tmp
export WINEPREFIX=$HOME/wineprefix
[ -d "$WINEPREFIX" ] || cp -a /opt/wineprefix "$WINEPREFIX"

WORK=$(mktemp -d)
sed -e "s|@HERALDVNC_VERSION@|$VERSION|g" -e "s|@BUILD@|$LABEL|g" \
    -e "s|@CMAKE_SOURCE_DIR@|$SRC|g" \
    $SRC/release/$ISS > $WORK/heraldvnc.iss

# Inno Setup's license goes with what it made (THIRD-PARTY-NOTICES.txt
# points to it)
mkdir -p "$STAGE/licenses/inno-setup"
cp "$WINEPREFIX/drive_c/InnoSetup/license.txt" "$STAGE/licenses/inno-setup/"

win() { winepath -w "$1" 2>/dev/null; }
mkdir -p "$OUT"
xvfb-run -a wine "C:\\InnoSetup\\ISCC.exe" \
  "/DStageDir=$(win "$STAGE")" "/DSrcDir=$(win "$SRC")" \
  "/O$(win "$OUT")" "/F$NAME" \
  "$(win $WORK/heraldvnc.iss)"
ls -l "$OUT"/$NAME.exe

if [ $KIND = viewer ]; then
  mkdir -p "$WORK/zip/HeraldVNC Viewer"
  cp -r "$STAGE"/. "$WORK/zip/HeraldVNC Viewer/"
  cp $SRC/LICENCE.TXT "$WORK/zip/HeraldVNC Viewer/"
  rm -f "$OUT/$NAME.zip"
  (cd "$WORK/zip" && zip -qr9 "$OUT/$NAME.zip" "HeraldVNC Viewer")
  ls -l "$OUT/$NAME.zip"
fi
