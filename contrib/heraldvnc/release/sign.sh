#!/bin/sh
# Signs a release: checks SHA256SUMS against the files beside it, signs it
# with the release key (ssh-keygen -Y, namespace "file") and checks the
# signature with allowed_signers from this folder. Run it on the machine that
# holds the key, on the folder from CI's heraldvnc-release-windows-x64
# artifact; ssh-keygen asks for the key's passphrase.
#   sign.sh RELEASEDIR [KEY]
# Writes RELEASEDIR/SHA256SUMS.sig, to publish with the other files.
set -eu
DIR=${1:?release folder}
KEY=${2:-$HOME/Documents/projects/heraldvnc-release/heraldvnc-release_ed25519}
HERE=$(cd "$(dirname "$0")" && pwd)
ID=HeraldVNC-release

cd "$DIR"
[ -f SHA256SUMS ] || { echo "no SHA256SUMS in $DIR" >&2; exit 1; }
# Every file listed is there and matches, and nothing unlisted is here
sha256sum -c SHA256SUMS
for f in *; do
  case $f in SHA256SUMS|SHA256SUMS.sig) continue ;; esac
  grep -q "  $f\$" SHA256SUMS || { echo "$f is not in SHA256SUMS" >&2; exit 1; }
done

rm -f SHA256SUMS.sig
ssh-keygen -Y sign -f "$KEY" -n file SHA256SUMS
ssh-keygen -Y verify -f "$HERE/allowed_signers" -I $ID -n file \
  -s SHA256SUMS.sig < SHA256SUMS
echo "Signed: $DIR/SHA256SUMS.sig"
