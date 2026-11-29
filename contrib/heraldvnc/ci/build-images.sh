#!/bin/sh
# Builds the images the Forgejo CI jobs run in, on the runner's own Docker
# (jobs can't build images themselves: they get no Docker access).
# Run on ci-runner from a checkout of this repo:
#   sudo sh contrib/heraldvnc/ci/build-images.sh
set -eu
SRC=$(cd "$(dirname "$0")/../../.." && pwd)
D=$SRC/contrib/heraldvnc
HASH=$(sh "$D/ci/images-hash.sh" "$SRC")
for base in mingw inno linux-dev; do
  docker build -t "heraldvnc-$base" "$D/$base"
  name=${base%-dev}
  docker build -t "heraldvnc-ci-$name:local" \
    --build-arg BASE="heraldvnc-$base" --build-arg HASH="$HASH" "$D/ci"
done
docker image prune -f >/dev/null
echo "CI images built for $HASH:"
docker images --format '  {{.Repository}}:{{.Tag}} {{.Size}}' 'heraldvnc-ci-*'
