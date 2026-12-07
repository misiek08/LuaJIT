#!/bin/sh
# Usage: validate.sh [<target>-<variant>...]
#
# Runs Lua test scripts with the JIT compiler on and off (-joff) on the cross
# builds in $XTEST_OUT/<target>-<variant> (made by buildall.sh) and compares
# the output, with addresses normalized, against the Linux arm64 build of the
# same variant and, if given, a native build. Variant "55" (any name
# containing "-55") is compared with the LUA55COMPAT references, anything
# else with the default build references.
# Default: every built <target>-<variant> in $XTEST_OUT, except x64 without
# GC64 (qemu-user ignores MAP_32BIT).
#
# The tests are the *.lua files in the current directory, or the names
# (without .lua) in $TESTS. Each test runs in the current directory.
# Env: TESTS, JOBS=3 (parallel targets), XRUN_TIMEOUT=60 (seconds per run),
#      NAT_55, NAT_def (native luajit binaries used as extra references),
#      XTEST_OUT (default $TMPDIR/luajit-xtest).
# Results: $XTEST_OUT/res/<name>/<test>.<jit|joff>, differences on stdout.
. "$(dirname "$0")/xcommon.sh"

R=$XTEST_OUT/res
XRUN_TIMEOUT=${XRUN_TIMEOUT:-60}; export XRUN_TIMEOUT

norm() { sed -e "s|$1|luajit|g" -e 's/0x[0-9a-f]*/ADDR/g' -e 's/builtin#[0-9]*/ADDR/g'; }

# runall <name> <luajit-path> <cmd...>: run all tests in both modes.
runall() {
  n=$1; b=$2; shift 2; o=$R/$n; rm -rf "$o"; mkdir -p "$o"
  "$@" -e 'print(jit.arch, jit.status())' >"$o/status" 2>&1
  for f in $TESTS; do
    for m in jit joff; do
      a=; [ $m = joff ] && a=-joff
      "$@" $a "$f.lua" >"$o/raw" 2>&1; rc=$?
      [ $rc -ne 0 ] && echo "[exit $rc]" >>"$o/raw"
      norm "$b" <"$o/raw" >"$o/$f.$m"
    done
  done
  rm -f "$o/raw"
}

if [ "$1" = "--job" ]; then
  tv=$2; t=${tv%%-*}
  runall "$tv" "$XTEST_OUT/$tv/src/luajit" \
    env XRUN_MERGE=1 "$XDIR/xrun.sh" "$t" "$XTEST_OUT/$tv"
  exit 0
fi

[ -n "$TESTS" ] || TESTS=$(ls *.lua 2>/dev/null | sed 's/\.lua$//')
[ -n "$TESTS" ] || die "no *.lua tests in $(pwd)"
export TESTS
if [ $# -eq 0 ]; then
  set -- $(cd "$XTEST_OUT" 2>/dev/null && ls -d *-* 2>/dev/null |
           grep -v -e '^res$' -e nogc64)
  [ $# -gt 0 ] || die "no builds in $XTEST_OUT (run buildall.sh first)"
fi
# The arm64 builds are the references, so run them for the needed variants.
for ref in arm64-55 arm64-def; do
  case " $* " in
  *" $ref "*) ;;
  *) case $ref in *-55) pat='*-55*' ;; *) pat='*' ;; esac
     need=
     for tv in "$@"; do
       case $tv in *-55*) [ "$pat" = '*-55*' ] && need=1 ;; *) [ "$pat" = '*' ] && need=1 ;; esac
     done
     [ -n "$need" ] && [ -x "$XTEST_OUT/$ref/src/luajit" ] && set -- "$ref" "$@" ;;
  esac
done

# Only compare against references from this run.
rm -rf "$R/native-55" "$R/native-def"
to=$(command -v timeout || command -v gtimeout)
[ -n "$to" ] && to="$to $XRUN_TIMEOUT"
[ -n "$NAT_55" ] && runall native-55 "$NAT_55" $to "$NAT_55"
[ -n "$NAT_def" ] && runall native-def "$NAT_def" $to "$NAT_def"
printf '%s\n' "$@" | xargs -P "${JOBS:-3}" -n 1 sh "$0" --job

# Report.
for tv in "$@"; do
  case $tv in *-55*) v=55 ;; *) v=def ;; esac
  printf '%-18s %s\n' "$tv" "$(tr '\t\n' '  ' <"$R/$tv/status")"
  for ref in native-$v arm64-$v; do
    [ "$ref" = "$tv" ] && continue
    [ -d "$R/$ref" ] || continue
    case $ref in arm64-*) case " $* " in *" $ref "*) ;; *) continue ;; esac ;; esac
    for f in $TESTS; do for m in jit joff; do
      if ! cmp -s "$R/$ref/$f.$m" "$R/$tv/$f.$m"; then
        echo "  DIFF vs $ref: $f.$m"
        diff "$R/$ref/$f.$m" "$R/$tv/$f.$m" | sed -n '1,12s/^/    /p'
      fi
    done; done
  done
done
