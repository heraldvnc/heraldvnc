#!/bin/sh
# Runs fuzz targets built by build.sh one after another, each for its own
# number of seconds:
#   sh run.sh rfbserver=180 smsgreader=180 tcpfilter=120
# Targets and their corpora are in /work/build (FUZZ_DIR to change that),
# one corpus per target under corpus/, so a later run starts from what an
# earlier one found. A crash, a timeout or running out of memory in one
# target doesn't stop the others: the input that did it is kept in crashes/
# and the script exits non-zero at the end.
set -u
# Inputs that once found a bug, replayed first by every run (seeds/<target>/)
SEEDS=$(cd "$(dirname "$0")" && pwd)/seeds
DIR=${FUZZ_DIR:-/work/build}
cd "$DIR" || exit 1
mkdir -p corpus crashes

# The libraries are built with recoverable UBSan; make their reports fail too
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:print_stacktrace=1}"
export FUZZ_RSA_KEY="${FUZZ_RSA_KEY:-$DIR/rsakey.pem}"

failed=
for arg in "$@"; do
  t=${arg%%=*}
  secs=${arg#*=}
  case $t in
    rfbserver|smsgreader|cconnection) extra=-max_len=65536 ;;
    tcpfilter|agentprotocol) extra= ;;
    *) echo "run.sh: unknown target $t" >&2; failed="$failed $t"; continue ;;
  esac
  if [ ! -x "./${t}_fuzz" ]; then
    echo "run.sh: ${t}_fuzz not built" >&2
    failed="$failed $t"
    continue
  fi
  mkdir -p "corpus/$t"
  if [ -d "$SEEDS/$t" ]; then
    cp "$SEEDS/$t"/* "corpus/$t/" 2>/dev/null
  fi
  echo "== $t for $secs s"
  # shellcheck disable=SC2086
  if ! "./${t}_fuzz" -max_total_time="$secs" -timeout=30 -rss_limit_mb=2048 \
         $extra -print_final_stats=1 -artifact_prefix="crashes/$t-" \
         "corpus/$t"; then
    echo "== $t FAILED (input kept in $DIR/crashes)"
    failed="$failed $t"
  fi
done

if [ -n "$failed" ]; then
  echo "Failed:$failed"
  exit 1
fi
echo "All passed"
