#!/usr/bin/env bash
# Builds mg_tests for BlackBerry 10 (QNX, ARMv7) in the bb10-ndk Docker image, for hosts that are not Windows
# (tools/build-tests-qnx.sh is the Windows one: same sources, same flags, same link).
#
#   tools/build-tests-qnx-docker.sh
#
# Output: build/tests-qnx/mg_tests (the core's tests, and --dex2oat: Android 9's dex2oat run by the core).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
JOBS="${MEGLER_JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc)}"
docker run --rm -v "$ROOT:/src" -w /src -e JOBS="$JOBS" yamsergey/bb10-ndk:0.6 bash -c '
set -eo pipefail
source /root/bbndk/bbndk-env_10_3_1_995.sh >/dev/null 2>&1
set -u
QCC="qcc -V4.8.3,gcc_ntoarmv7le"
OBJ=build/tests-qnx/obj
LOG=build/tests-qnx/errors.log
mkdir -p "$OBJ"
: > "$LOG"
CF="-Wc,-std=gnu11 -Wc,-mfpu=neon -D_QNX_SOURCE -Icore/third_party/zlib -Icore/third_party/libxaac -Icore/third_party/libvpx -Icore/include -Icore/src -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-format-truncation"
if [ -f build/sqlite/sqlite3.c ] && [ -f build/sqlite/sqlite3.h ]; then CF="$CF -DMG_HAVE_SQLITE=1 -Ibuild/sqlite"; fi
if [ -f build/webp/src/dec/webp_dec.c ] && [ -f build/webp/src/webp/decode.h ]; then CF="$CF -DMG_HAVE_WEBP=1 -Ibuild/webp"; fi
find core/src core/tests -maxdepth 3 -name "*.c" ! -path "core/tests/guest/*" ! -path "core/src/host/win32/*" ! -name "mg_host_win32.c" | sort > build/tests-qnx/srcs.txt
find core/third_party/zlib -maxdepth 1 -name "*.c" ! -name "gz*.c" | sort >> build/tests-qnx/srcs.txt
compile_one() {
  s="$1"; o="$OBJ/${s//[\/.]/_}.o"
  case "$s" in core/third_party/*) f="-Wc,-std=gnu11 -D_QNX_SOURCE -Icore/third_party/zlib -O1 -w" ;; *) f="$CF" ;; esac
  if $QCC $f -c "$s" -o "$o" 2>"$o.err"; then echo built; else rm -f "$o"; echo "FAIL $s"; fi
  [ -s "$o.err" ] && cat "$o.err" >> "$LOG"
  rm -f "$o.err"
}
export -f compile_one
export QCC CF OBJ LOG
results=$(xargs -P "$JOBS" -I{} bash -c "compile_one {}" < build/tests-qnx/srcs.txt)
fails=$(printf "%s\n" "$results" | grep -c "^FAIL" || true)
printf "%s\n" "$results" | grep "^FAIL" | sed -n 1,60p
echo "compiled_ok=$(printf "%s\n" "$results" | grep -c "^built" || true) compile_fails=$fails"
if [ "$fails" -eq 0 ]; then
  { echo "INPUT("; ls "$PWD/$OBJ"/*.o; echo ")"; } > build/tests-qnx/objects.ld
  echo "linking..."
  if $QCC -Wl,--wrap,malloc -Wl,--wrap,calloc -Wl,--wrap,realloc -Wl,--wrap,free -Wl,--wrap,memalign -Wl,--wrap,posix_memalign -o build/tests-qnx/mg_tests build/tests-qnx/objects.ld -lm -lsocket 2>>"$LOG"; then
    echo "LINK_OK build/tests-qnx/mg_tests"
    ls -la build/tests-qnx/mg_tests
  else
    echo "LINK_FAIL (see $LOG)"
    tail -20 "$LOG"
    exit 1
  fi
else
  exit 1
fi
'