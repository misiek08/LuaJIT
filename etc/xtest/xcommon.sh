# Shared helpers for xbuild.sh / xrun.sh (sourced, POSIX sh).
# Each script re-executes itself inside the container when run on the host.

XTEST_IMAGE=${XTEST_IMAGE:-localhost/luajit-xtest}
XDIR=$(cd "$(dirname "$0")" && pwd -P)
# Build dirs of buildall.sh and validate.sh. Must be outside the source tree.
[ -n "$XTEST_OUT" ] || { XTEST_OUT=${TMPDIR:-/tmp}; XTEST_OUT=${XTEST_OUT%/}/luajit-xtest; }

die() { echo "$(basename "$0"): $*" >&2; exit 2; }

XTARGETS="x86 x64 arm armel ppc mips mipsel mips64 mips64el mips64r6el arm64"

# xtarget <name>: sets CROSS, HOSTCC, QEMU, SYSROOT for a target.
# 32-bit targets need a 32-bit HOST_CC: a static i686 binary, run through
# the podman VM's qemu-i386 binfmt handler.
xtarget() {
  H32="i686-linux-gnu-gcc -static"; H64=gcc
  case $1 in
    x86)        CROSS=i686-linux-gnu-;                HOSTCC=$H32; QEMU=qemu-i386 ;;
    x64)        CROSS=x86_64-linux-gnu-;              HOSTCC=$H64; QEMU=qemu-x86_64 ;;
    arm)        CROSS=arm-linux-gnueabihf-;           HOSTCC=$H32; QEMU=qemu-arm ;;
    armel)      CROSS=arm-linux-gnueabi-;             HOSTCC=$H32; QEMU=qemu-arm ;;
    ppc)        CROSS=powerpc-linux-gnu-;             HOSTCC=$H32; QEMU=qemu-ppc ;;
    mips)       CROSS=mips-linux-gnu-;                HOSTCC=$H32; QEMU=qemu-mips ;;
    mipsel)     CROSS=mipsel-linux-gnu-;              HOSTCC=$H32; QEMU=qemu-mipsel ;;
    mips64)     CROSS=mips64-linux-gnuabi64-;         HOSTCC=$H64; QEMU=qemu-mips64 ;;
    mips64el)   CROSS=mips64el-linux-gnuabi64-;       HOSTCC=$H64; QEMU=qemu-mips64el ;;
    mips64r6el) CROSS=mipsisa64r6el-linux-gnuabi64-;  HOSTCC=$H64; QEMU="qemu-mips64el -cpu I6400" ;;
    arm64)      CROSS=;                               HOSTCC=$H64; QEMU= ;;  # native Linux
    *) return 1 ;;
  esac
  SYSROOT=/usr/${CROSS%-}
}

# abspath <existing path>: physical absolute path (resolves /tmp -> /private/tmp).
abspath() { (cd "$1" 2>/dev/null && pwd -P) || die "no such directory: $1"; }

in_container() { [ -n "$XTEST_IN_CONTAINER" ]; }

# mountargs <dir>[:ro]...: -v options for podman (same path inside), skipping
# dirs nested in another listed dir (first of duplicates wins: list rw first). Host paths must be shared with the
# podman VM (/Users, /private, /var/folders) and must not contain spaces.
mountargs() {
  seen=
  for a in "$@"; do
    d=${a%:ro}; o=; [ "$d" != "$a" ] && o=:ro
    case $d in *" "*) die "path with spaces not supported: $d" ;; esac
    case $d in /Users/*|/private/*|/var/folders/*) ;; *) die "not shared with the podman VM: $d" ;; esac
    skip=
    for b in "$@"; do   # covered by a parent mount that is rw (or we are ro)?
      e=${b%:ro}
      [ "$e" != "$d" ] && { [ "$e" = "$b" ] || [ -n "$o" ]; } &&
        case $d/ in "$e"/*) skip=1 ;; esac
    done
    [ -n "$skip" ] && continue
    case " $seen " in *" $d "*) continue ;; esac
    seen="$seen $d"; printf ' -v %s:%s%s' "$d" "$d" "$o"
  done
}
