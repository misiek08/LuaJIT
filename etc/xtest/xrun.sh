#!/bin/sh
# Usage: xrun.sh <target> <outdir> [luajit args...]
#
# Runs <outdir>/src/luajit (built by xbuild.sh for <target>) under the right
# qemu-user emulator in the luajit-xtest container. stdin/stdout/stderr and
# the exit status are passed through. LUA_PATH includes <outdir>/src/?.lua,
# so -jdump/-jv/-bl work.
# Runs in the current directory (must be below /Users, /private or
# /var/folders, see xcommon.sh), override with XRUN_CWD=<dir>.
# Env: XRUN_TIMEOUT=<seconds> kill luajit after that long (exit 124),
#      XRUN_MERGE=1 send stderr to stdout inside the container (deterministic
#        interleaving, like 2>&1 on a native run; podman's two streams are not),
#      XRUN_QEMU_ARGS="-cpu arm926" extra qemu options (e.g. ARMv5 for armel;
#        qemu defaults to its newest CPU model, mips64r6el uses -cpu I6400),
#      XTEST_IMAGE (default localhost/luajit-xtest).
# Example: xrun.sh ppc /tmp/xt/ppc-55 -joff test.lua
. "$(dirname "$0")/xcommon.sh"

[ $# -ge 2 ] || { sed -n '2,17s/^# \{0,1\}//p' "$0" >&2; exit 2; }
T=$1; OUT=$(abspath "$2"); shift 2
xtarget "$T" || die "unknown target '$T' (one of: $XTARGETS)"
CWD=$(abspath "${XRUN_CWD:-.}")

if ! in_container; then
  [ -x "$OUT/src/luajit" ] || die "no $OUT/src/luajit (run xbuild.sh first)"
  tty=; [ -t 0 ] && [ -t 1 ] && tty=-t
  exec podman run --rm -i $tty --init -e XTEST_IN_CONTAINER=1 -e XRUN_TIMEOUT -e XRUN_MERGE -e XRUN_QEMU_ARGS \
    -e XRUN_CWD="$CWD" $(mountargs "$OUT" "$CWD" "$XDIR:ro") -w "$CWD" \
    "$XTEST_IMAGE" sh "$XDIR/xrun.sh" "$T" "$OUT" "$@"
fi

# --- inside the container ---
cd "$CWD" || exit 2
[ -n "$XRUN_MERGE" ] && exec 2>&1
export LUA_PATH="$OUT/src/?.lua;;"
to=; [ -n "$XRUN_TIMEOUT" ] && to="timeout $XRUN_TIMEOUT"
if [ -n "$QEMU" ]; then
  exec $to $QEMU $XRUN_QEMU_ARGS -L "$SYSROOT" "$OUT/src/luajit" "$@"
else
  exec $to "$OUT/src/luajit" "$@"
fi
