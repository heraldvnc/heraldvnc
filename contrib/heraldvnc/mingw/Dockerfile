# MinGW-w64 cross-compile environment for the HeraldVNC Windows server and
# viewer (x64). Used by Forgejo CI (contrib/heraldvnc/ci) and for local builds
# (BUILDING-HERALDVNC.md).
FROM fedora:44
RUN dnf -y install --setopt=install_weak_deps=False \
      cmake make ninja-build git gettext curl \
      mingw64-gcc-c++ mingw64-zlib mingw64-libjpeg-turbo mingw64-pixman \
      mingw64-gnutls mingw64-nettle mingw64-gmp mingw64-gettext \
      mingw64-winpthreads-static mingw64-fltk \
    && dnf clean all

# GoogleTest is not packaged for MinGW on Fedora; build a pinned release
ARG GTEST_VERSION=1.17.0
RUN curl -fsSL https://github.com/google/googletest/releases/download/v${GTEST_VERSION}/googletest-${GTEST_VERSION}.tar.gz \
      | tar xz -C /tmp \
    && mingw64-cmake -G Ninja -S /tmp/googletest-${GTEST_VERSION} -B /tmp/gtest-build \
         -DBUILD_GMOCK=ON -DCMAKE_BUILD_TYPE=Release \
    && ninja -C /tmp/gtest-build install \
    && rm -rf /tmp/googletest-${GTEST_VERSION} /tmp/gtest-build

COPY build.sh /usr/local/bin/build.sh
WORKDIR /work
