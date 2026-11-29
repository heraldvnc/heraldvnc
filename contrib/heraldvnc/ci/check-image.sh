#!/bin/sh
# Run as a job's first step: fails when the job's image was built from
# other Dockerfiles than the ones in this checkout.
#   check-image.sh SRC
set -eu
want=$(sh "$1/contrib/heraldvnc/ci/images-hash.sh" "$1")
have=$(cat /etc/heraldvnc-ci-hash 2>/dev/null || echo none)
if [ "$want" = "$have" ]; then
  echo "CI image is current ($have)"
  exit 0
fi
echo "::error::This job's image was built for $have, but the Dockerfiles here need $want."
echo "Rebuild the images on ci-runner from this commit:"
echo "  sudo sh contrib/heraldvnc/ci/build-images.sh"
exit 1
