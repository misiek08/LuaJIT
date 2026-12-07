#!/bin/sh
# Usage: buildall.sh [srcdir]   (default: the tree containing this script)
#
# Cross-builds all targets twice: <target>-def with the default flags and
# <target>-55 with -DLUAJIT_ENABLE_LUA55COMPAT, into $XTEST_OUT/<target>-<v>.
# x64-nm2 is x64 with -DLUAJIT_NUMMODE=2 (dual-number mode).
# Env: TARGETS="x86 arm ..." (default: all), VARIANTS="55 def",
#      JOBS=4 (parallel builds), XTEST_OUT (default $TMPDIR/luajit-xtest).
# Output: one OK/FAILED line per build, see xbuild.sh.
. "$(dirname "$0")/xcommon.sh"

SRC=$(abspath "${1:-$XDIR/../..}")
JOBS=${JOBS:-4}
mkdir -p "$XTEST_OUT" || exit 2

one() {
  t=$1; v=$2; f=
  [ "$v" = 55 ] && f=-DLUAJIT_ENABLE_LUA55COMPAT
  tt=$t
  [ "$t" = x64-nm2 ] && { tt=x64; f="$f -DLUAJIT_NUMMODE=2"; }
  "$XDIR/xbuild.sh" "$SRC" "$tt" "$XTEST_OUT/$t-$v" $f 2>&1 |
    grep -E '^(OK|FAILED)|error' | head -n 3
}

n=0
for t in ${TARGETS:-$XTARGETS x64-nm2}; do
  for v in ${VARIANTS:-55 def}; do
    one "$t" "$v" &
    n=$((n + 1)); [ $((n % JOBS)) = 0 ] && wait
  done
done
wait
