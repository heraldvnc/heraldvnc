#!/bin/sh
# Collects the complete source code of the third-party libraries a release
# ships, as the (L)GPL asks of whoever distributes them: the Fedora source
# package of every DLL in the staged bundles, and of the MinGW-w64 runtime
# linked into every program, in one tar with a README listing them.
#   third-party-source.sh OUT.tar VERSION STAGEDIR...
# Run it in the MinGW build image that built the bundles, so the source
# packages are exactly the installed builds. Each is fetched with dnf, which
# checks Fedora's signature; one that Fedora's mirrors no longer carry comes
# from Fedora's build system (Koji) instead, with its digests checked.
set -eu
OUT=${1:?output tar}
VERSION=${2:?version}
shift 2
[ $# -gt 0 ] || { echo "give the staged bundles" >&2; exit 1; }
SYSROOT=/usr/x86_64-w64-mingw32/sys-root/mingw/bin
KOJI=https://kojipkgs.fedoraproject.org/packages
NAME=heraldvnc-$VERSION-third-party-source
WORK=$(mktemp -d)
DIR=$WORK/$NAME
mkdir -p "$DIR"

# Source package <TAB> what it provides
for stage in "$@"; do
  for dll in "$stage"/*.dll; do
    b=$(basename "$dll")
    [ -f "$SYSROOT/$b" ] || continue  # HeraldVNC's own (wm_hooks.dll)
    printf '%s\t%s\n' "$(rpm -q --qf '%{SOURCERPM}' -f "$SYSROOT/$b")" "$b"
  done
done > "$WORK/map"
printf '%s\t%s\n' "$(rpm -q --qf '%{SOURCERPM}' mingw64-crt)" \
  "start-up code linked into every program" >> "$WORK/map"

for srpm in $(cut -f1 "$WORK/map" | sort -u); do
  nvr=${srpm%.src.rpm}
  (cd "$DIR" && dnf -q download --srpm "$nvr" >/dev/null 2>&1) || true
  if [ -f "$DIR/$srpm" ]; then
    rpm -K "$DIR/$srpm" | grep -q 'signatures OK' \
      || { echo "$srpm: bad signature" >&2; exit 1; }
  else
    r=${nvr##*-}; nv=${nvr%-*}; v=${nv##*-}; n=${nv%-*}
    echo "$srpm: not on the mirrors, taking it from Koji"
    curl -fsSL -o "$DIR/$srpm" "$KOJI/$n/$v/$r/src/$srpm"
    rpm -K --nosignature "$DIR/$srpm" | grep -q 'digests OK' \
      || { echo "$srpm: bad digests" >&2; exit 1; }
  fi
done

{
  echo "HeraldVNC $VERSION: source code of the third-party libraries"
  echo
  echo "These are the Fedora source packages of the libraries in HeraldVNC"
  echo "$VERSION's Windows downloads, as built for them (Fedora $(rpm -E %fedora),"
  echo "MinGW-w64). Each .src.rpm holds the upstream source and Fedora's"
  echo "changes and build instructions; 7-Zip opens it on Windows, rpm2cpio or"
  echo "bsdtar elsewhere. Their licenses are listed in THIRD-PARTY-NOTICES.txt"
  echo "in each download. HeraldVNC's own source is the tag heraldvnc-$VERSION"
  echo "at https://github.com/heraldvnc/heraldvnc."
  echo
  echo "Source package, what it provides:"
  sort -u "$WORK/map" | awk -F'\t' '
    $1 != last { if (last) print ""; printf "  %s\n    %s", $1, $2; last = $1; next }
    { printf ", %s", $2 }
    END { print "" }'
  echo
  echo "SHA-256:"
  (cd "$DIR" && sha256sum -- *.src.rpm | sed 's/^/  /')
} > "$DIR/README.txt"

tar --sort=name --owner=0 --group=0 --numeric-owner \
  ${SOURCE_DATE_EPOCH:+--mtime=@$SOURCE_DATE_EPOCH} \
  -cf "$OUT" -C "$WORK" "$NAME"
rm -rf "$WORK"
ls -l "$OUT"
