#!/bin/sh
# Prints the hash that names the current set of CI images: it changes
# whenever one of the Dockerfiles they are built from changes.
#   images-hash.sh [SRC]
set -eu
D=${1:-.}/contrib/heraldvnc
cat "$D/mingw/Dockerfile" "$D/inno/Dockerfile" "$D/linux-dev/Dockerfile" \
    "$D/ci/Dockerfile" | sha256sum | cut -c1-12
