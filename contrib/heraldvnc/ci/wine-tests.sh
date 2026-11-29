#!/bin/sh
# Runs every unit test program in a folder under Wine (in the Inno Setup
# image, which has Wine and Xvfb) and fails if any of them does.
#   wine-tests.sh TESTDIR
set -u
export HOME=${HOME:-/tmp}; [ -w "$HOME" ] || HOME=/tmp
export WINEPREFIX=$HOME/wineprefix
[ -d "$WINEPREFIX" ] || cp -a /opt/wineprefix "$WINEPREFIX"
cd "$1" || exit 1
failed=""
for t in *.exe; do
  out=$(xvfb-run -a timeout 120 wine "$t" --gtest_brief=1 2>&1); code=$?
  if [ $code -ne 0 ]; then failed="$failed $t"; echo "FAIL $t (exit $code)"; echo "$out" | tail -15; else echo "ok   $t: $(echo "$out" | grep -E 'PASSED|tests' | tail -1)"; fi
done
[ -z "$failed" ] || { echo "Failed:$failed"; exit 1; }
