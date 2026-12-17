#!/bin/sh
# Configure + build the HeraldVNC Windows server and viewer, then stage each
# as a runnable bundle: build/stage (the server, for the installer) and
# build/viewer-stage (the viewer, a separate download; stripped in Release).
# Usage (inside container): [EXTRA_CMAKE_ARGS=...] build.sh [Debug|Release]
set -e
TYPE=${1:-Debug}
SRC=/work/src BUILD=/work/build STAGE=/work/build/stage
[ -f $BUILD/build.ninja ] || mingw64-cmake -G Ninja -S $SRC -B $BUILD \
  -DCMAKE_BUILD_TYPE=$TYPE -DBUILD_VIEWER=ON -DENABLE_NLS=ON \
  -DENABLE_GNUTLS=ON -DENABLE_NETTLE=ON -DENABLE_H264=OFF \
  -DCMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE=PRE_TEST $EXTRA_CMAKE_ARGS
ninja -C $BUILD

# addLocale DIR: the translations, where gettext looks for them:
# DIR/locale/<lang>/LC_MESSAGES/<domain>.mo, with the domain the programs bind
# (DEFAULT_TEXT_DOMAIN in common/core/i18n.h)
DOMAIN=$(sed -n 's/^#define DEFAULT_TEXT_DOMAIN "\(.*\)"$/\1/p' $SRC/common/core/i18n.h)
[ -n "$DOMAIN" ] || { echo "no DEFAULT_TEXT_DOMAIN in common/core/i18n.h" >&2; exit 1; }
addLocale() {
  n=0
  for mo in $BUILD/po/*.mo; do
    [ -f "$mo" ] || continue
    lang=$(basename $mo .mo)
    mkdir -p $1/locale/$lang/LC_MESSAGES
    cp $mo $1/locale/$lang/LC_MESSAGES/$DOMAIN.mo
    n=$((n+1))
  done
  [ $n -gt 0 ] || { echo "no translations in $BUILD/po" >&2; exit 1; }
}

SYSROOT=/usr/x86_64-w64-mingw32/sys-root/mingw/bin
# addDlls DIR: copy every non-system DLL the programs in DIR import
# (recursively)
addDlls() {
  todo="$1/*.exe $(ls $1/*.dll 2>/dev/null || true)"
  while [ -n "$todo" ]; do
    next=""
    for f in $todo; do
      for d in $(x86_64-w64-mingw32-objdump -p $f | sed -n 's/.*DLL Name: //p'); do
        if [ -f $SYSROOT/$d ] && [ ! -f $1/$d ]; then
          cp $SYSROOT/$d $1/; next="$next $1/$d"
        fi
      done
    done
    todo=$next
  done
}

# Stage winvnc + tools + their DLLs
rm -rf $STAGE && mkdir -p $STAGE
cp $BUILD/win/winvnc/*.exe $BUILD/win/vncconfig/*.exe $BUILD/win/setup/*.exe \
   $BUILD/win/wm_hooks/wm_hooks.dll $STAGE/
addDlls $STAGE
addLocale $STAGE

# Stage the viewer + its DLLs. Release strips them: Fedora's libstdc++ alone
# carries 27 MB of debug sections
VSTAGE=$BUILD/viewer-stage
rm -rf $VSTAGE && mkdir -p $VSTAGE
cp $BUILD/vncviewer/heraldvnc-viewer.exe $VSTAGE/
addDlls $VSTAGE
addLocale $VSTAGE
[ "$TYPE" = Release ] && x86_64-w64-mingw32-strip --strip-unneeded $VSTAGE/*.exe $VSTAGE/*.dll

# The third-party notices and license texts, in both bundles (and so in the
# installers and the viewer zip)
VERSION=$(sed -n 's/^set(HERALDVNC_VERSION \(.*\))$/\1/p' $SRC/CMakeLists.txt)
python3 $SRC/contrib/heraldvnc/release/notices.py $STAGE server "$VERSION" $SRC
python3 $SRC/contrib/heraldvnc/release/notices.py $VSTAGE viewer "$VERSION" $SRC

# Unit tests + their DLLs, runnable on the host with wine
mkdir -p $BUILD/test-bin
cp $BUILD/tests/unit/*.exe $BUILD/test-bin/ 2>/dev/null || true
for d in $SYSROOT/*.dll; do cp -n $d $BUILD/test-bin/; done
echo "Staged: $(ls $STAGE | wc -l) files in build/stage, $(ls $VSTAGE | wc -l) in build/viewer-stage"
