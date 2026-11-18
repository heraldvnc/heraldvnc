#!/bin/sh
# Configure + build the HeraldVNC Windows server, then stage a runnable bundle.
# Usage (inside container): [EXTRA_CMAKE_ARGS=...] build.sh [Debug|Release]
set -e
TYPE=${1:-Debug}
SRC=/work/src BUILD=/work/build STAGE=/work/build/stage
[ -f $BUILD/build.ninja ] || mingw64-cmake -G Ninja -S $SRC -B $BUILD \
  -DCMAKE_BUILD_TYPE=$TYPE -DBUILD_VIEWER=OFF -DENABLE_NLS=ON \
  -DENABLE_GNUTLS=ON -DENABLE_NETTLE=ON -DENABLE_H264=OFF \
  -DCMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE=PRE_TEST $EXTRA_CMAKE_ARGS
ninja -C $BUILD

# Stage winvnc + tools + every non-system DLL they import (recursively)
rm -rf $STAGE && mkdir -p $STAGE
cp $BUILD/win/winvnc/*.exe $BUILD/win/vncconfig/*.exe $BUILD/win/setup/*.exe \
   $BUILD/win/wm_hooks/wm_hooks.dll $STAGE/
SYSROOT=/usr/x86_64-w64-mingw32/sys-root/mingw/bin
todo="$STAGE/*.exe $STAGE/*.dll"
while [ -n "$todo" ]; do
  next=""
  for f in $todo; do
    for d in $(x86_64-w64-mingw32-objdump -p $f | sed -n 's/.*DLL Name: //p'); do
      if [ -f $SYSROOT/$d ] && [ ! -f $STAGE/$d ]; then
        cp $SYSROOT/$d $STAGE/; next="$next $STAGE/$d"
      fi
    done
  done
  todo=$next
done
mkdir -p $STAGE/locale && cp -r $BUILD/po/*.mo $STAGE/locale/ 2>/dev/null || true

# Unit tests + their DLLs, runnable on the host with wine
mkdir -p $BUILD/test-bin
cp $BUILD/tests/unit/*.exe $BUILD/test-bin/ 2>/dev/null || true
for d in $SYSROOT/*.dll; do cp -n $d $BUILD/test-bin/; done
echo "Staged: $(ls $STAGE | wc -l) files in build/stage"
