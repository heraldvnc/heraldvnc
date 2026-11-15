# Build environment for the fuzz targets that need the RFB libraries.
# See README.md.
FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y \
      clang llvm cmake ninja-build pkg-config openssl \
      libpixman-1-dev libjpeg-turbo8-dev zlib1g-dev \
      libgnutls28-dev nettle-dev libgmp-dev \
      libx11-dev libxext-dev libxtst-dev libxdamage-dev libxfixes-dev libxrandr-dev \
    && rm -rf /var/lib/apt/lists/*
