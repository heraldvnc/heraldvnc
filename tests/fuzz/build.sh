#!/bin/sh
# Builds the RFB libraries with ASan, UBSan and libFuzzer coverage, then the
# fuzz targets. Source at /work/src (read only), output in /work/build.
# run.sh runs them.
set -e
SAN="-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined,fuzzer-no-link"
cmake -S /work/src -B /work/build/libs -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS="$SAN" -DCMAKE_CXX_FLAGS="$SAN" \
  -DBUILD_VIEWER=OFF -DENABLE_NLS=OFF -DENABLE_PAM=OFF -DENABLE_H264=OFF -DENABLE_WAYLAND=OFF \
  -DENABLE_GNUTLS=ON -DENABLE_NETTLE=ON -DBUILD_TESTS=OFF
ninja -C /work/build/libs -j${JOBS:-2} rfbserver rfbclient rfb rdr network core
L=/work/build/libs/common
for t in rfbserver smsgreader tcpfilter cconnection; do
  side=rfbserver
  [ $t = cconnection ] && side=rfbclient
  clang++ -g -O1 -fno-omit-frame-pointer \
    -fsanitize=address,undefined,fuzzer -fno-sanitize-recover=undefined \
    -I/work/src/common -I/work/build/libs \
    /work/src/tests/fuzz/${t}_fuzz.cxx \
    $L/rfb/lib$side.a $L/rfb/librfb.a $L/network/libnetwork.a $L/rdr/librdr.a $L/core/libcore.a \
    $(pkg-config --libs gnutls nettle hogweed pixman-1 libjpeg zlib) -lgmp \
    -o /work/build/${t}_fuzz
done
# The agent pipe's parser needs none of the libraries
clang++ -g -O1 -fno-omit-frame-pointer \
  -fsanitize=address,undefined,fuzzer -fno-sanitize-recover=undefined \
  -I/work/src/common \
  /work/src/tests/fuzz/agentprotocol_fuzz.cxx /work/src/common/herald/AgentProtocol.cxx \
  -o /work/build/agentprotocol_fuzz
[ -f /work/build/rsakey.pem ] || openssl genrsa -traditional -out /work/build/rsakey.pem 2048 2>/dev/null
echo built
