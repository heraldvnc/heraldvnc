#!/bin/sh
# Compiles the installer script with Inno Setup under Wine.
#   build-installer.sh STAGEDIR OUTDIR [VERSION] [LABEL]
# STAGEDIR is the folder build.sh stages (the exes, their DLLs, locale);
# the script is /work/src/release/winvnc.iss.in with its @VARS@ filled in.
set -eu
STAGE=${1:?stage folder}
OUT=${2:?output folder}
VERSION=${3:-0.0.0}
LABEL=${4:-local}
SRC=/work/src

# The prefix is read-only data in the image; Wine wants one the user owns
export HOME=${HOME:-/tmp}
[ -w "$HOME" ] || HOME=/tmp
export WINEPREFIX=$HOME/wineprefix
[ -d "$WINEPREFIX" ] || cp -a /opt/wineprefix "$WINEPREFIX"

WORK=$(mktemp -d)
sed -e "s|@HERALDVNC_VERSION@|$VERSION|g" -e "s|@BUILD@|$LABEL|g" \
    -e "s|@CMAKE_SOURCE_DIR@|$SRC|g" \
    $SRC/release/winvnc.iss.in > $WORK/heraldvnc.iss

win() { winepath -w "$1" 2>/dev/null; }
mkdir -p "$OUT"
xvfb-run -a wine "C:\\InnoSetup\\ISCC.exe" \
  "/DStageDir=$(win "$STAGE")" "/DSrcDir=$(win "$SRC")" \
  "/O$(win "$OUT")" "/Fheraldvnc-server-$VERSION" \
  "$(win $WORK/heraldvnc.iss)"
ls -l "$OUT"/heraldvnc-server-$VERSION.exe
