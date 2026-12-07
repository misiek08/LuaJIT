#!/bin/sh
# Usage: xbuild.sh <srcdir> <target> <outdir> [extra XCFLAGS...]
#
# Copies <srcdir> (without .git, .claude and build products) to <outdir> and
# cross-builds <outdir>/src/luajit for <target> in the luajit-xtest container.
# Targets: x86 x64 arm armel ppc mips mipsel mips64 mips64el mips64r6el arm64
# Example: xbuild.sh . ppc /tmp/xt/ppc-55 -DLUAJIT_ENABLE_LUA55COMPAT
#
# Rebuilds incrementally if <outdir> was last built from the same srcdir with
# the same target and XCFLAGS; otherwise (or with XCLEAN=1) runs make clean.
# Env: XBUILD_MAKEARGS="CCDEBUG=-g ..." extra make arguments,
#      XTEST_IMAGE (default localhost/luajit-xtest).
# Output: compiler warnings/errors only, then "OK <target> ..." (exit 0)
#         or "FAILED ..." (exit 1). Full log in <outdir>/xbuild.log.
. "$(dirname "$0")/xcommon.sh"

[ $# -ge 3 ] || { sed -n '2,15s/^# \{0,1\}//p' "$0" >&2; exit 2; }
SRC=$(abspath "$1"); T=$2; OUT=$3; shift 3
xtarget "$T" || die "unknown target '$T' (one of: $XTARGETS)"
[ -f "$SRC/src/luajit.c" ] || die "not a LuaJIT source tree: $SRC"

if ! in_container; then
  mkdir -p "$OUT" || exit 2
  OUT=$(abspath "$OUT")
  case $OUT/ in "$SRC"/*) die "outdir must not be inside srcdir" ;; esac
  exec podman run --rm --init -e XTEST_IN_CONTAINER=1 -e XCLEAN -e XBUILD_MAKEARGS \
    $(mountargs "$OUT" "$XDIR:ro" "$SRC:ro") \
    "$XTEST_IMAGE" sh "$XDIR/xbuild.sh" "$SRC" "$T" "$OUT" "$@"
fi

# --- inside the container ---
rsync -a --delete --exclude /.git --exclude /.claude \
  --exclude '*.o' --exclude '*.a' --exclude '*.so' --exclude '*.so.*' \
  --exclude '*.dylib' --exclude '*.dSYM' \
  --exclude /src/luajit --exclude /src/luajit.h --exclude /src/luajit_relver.txt \
  --exclude /src/lj_vm.S \
  --exclude /src/lj_bcdef.h --exclude /src/lj_ffdef.h --exclude /src/lj_libdef.h \
  --exclude /src/lj_recdef.h --exclude /src/lj_folddef.h \
  --exclude /src/host/buildvm --exclude /src/host/minilua \
  --exclude /src/host/buildvm_arch.h --exclude /src/jit/vmdef.lua \
  --exclude /xbuild.log --exclude /.xbuild-stamp \
  "$SRC/" "$OUT/" || { echo "FAILED $T: rsync"; exit 1; }

MK="make -C $OUT/src --no-print-directory Q=@ E=@: TARGET_SYS=Linux BUILDMODE=static"
STAMP="$SRC|$T|$*|$XBUILD_MAKEARGS"
if [ -n "$XCLEAN" ] || [ "$(cat "$OUT/.xbuild-stamp" 2>/dev/null)" != "$STAMP" ]; then
  rm -f "$OUT/.xbuild-stamp"
  $MK CROSS="$CROSS" clean >/dev/null 2>&1
fi

t0=$(date +%s)
# -Wno-array-bounds for the host tools only: GCC 14 false positives in
# host/buildvm.c (dasm_mips.h relocmap) that are irrelevant for the target.
$MK -j"$(nproc)" HOST_CC="$HOSTCC" CROSS="$CROSS" XCFLAGS="$*" \
  HOST_CFLAGS=-Wno-array-bounds $XBUILD_MAKEARGS >"$OUT/xbuild.log" 2>&1
rc=$?
t1=$(date +%s)
if [ $rc -eq 0 ] && [ -x "$OUT/src/luajit" ]; then
  # One line per warning (full context in xbuild.log); drop the PPC linker
  # note "bss-plt forced due to lj_vm.o" (expected, lj_vm.S uses bss-plt).
  grep -E ': (warning|error):|undefined reference' "$OUT/xbuild.log" |
    grep -v -e 'bss-plt forced' -e 'statically linked applications requires'
  echo "$STAMP" >"$OUT/.xbuild-stamp"
  echo "OK $T ($((t1 - t0))s) XCFLAGS='$*' -> $OUT/src/luajit"
else
  grep -v -e 'statically linked applications requires' -e "in function \`.*':\$" \
    "$OUT/xbuild.log" | tail -n 40
  echo "FAILED $T ($((t1 - t0))s) XCFLAGS='$*', see $OUT/xbuild.log"
  exit 1
fi
