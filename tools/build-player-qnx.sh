#!/usr/bin/env bash
# Builds the Megler player for BlackBerry 10 (QNX 8, armle-v7): the core (core/src), the drawing stand-in for now
# (core/tests/mg_gfx_standin.c) and app/bb10, into build/player-qnx/megler-player.
set -u
ROOT="${BBNDK_ROOT:-C:/Users/User/bbndk-10.3.1}"
export QNX_HOST="$ROOT/host_10_3_1_12/win32/x86"
export QNX_TARGET="$ROOT/target_10_3_1_995/qnx6"
export QNX_CONFIGURATION="$ROOT/bbndk-config"
export PATH="$QNX_HOST/usr/bin:$PATH"
QCC="$QNX_HOST/usr/bin/qcc.exe -V4.8.3,gcc_ntoarmv7le"

HERE="$(cd "$(dirname "$0")/.." && pwd)"
cd "$HERE"
OUT=build/player-qnx
OBJ=$OUT/obj
LOG=$OUT/errors.log
mkdir -p "$OBJ"
: > "$LOG"

# (NEON: every BB10 phone has it -- the stand-in blends rows with it, mg_gfx_standin.c over_row.)
CF="-Wc,-std=gnu11 -Wc,-mfpu=neon -Iapp/bb10/openmax -Iapp/bb10/libjpeg-turbo -D_QNX_SOURCE -I$QNX_TARGET/usr/include/freetype2 -Icore/third_party/zlib -Icore/third_party/libxaac -Icore/third_party/libvpx -Icore/include -Icore/src -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare"
# SQLite is compiled into the core where its amalgamation is (build/sqlite/sqlite3.c, tools/sqlite-fetch.sh): a Java app's
# android.database.sqlite needs it.
if [ -f build/sqlite/sqlite3.c ] && [ -f build/sqlite/sqlite3.h ]; then
	CF="$CF -DMG_HAVE_SQLITE=1 -Ibuild/sqlite"
else
	echo "(no build/sqlite/sqlite3.c: the player is built without SQLite, and Java apps' databases do not open)"
fi

# libwebp's decoder where its sources are (build/webp/src, tools/webp-fetch.sh), as upstream's build has it: WebP
# pictures of a Java app's resources.
if [ -f build/webp/src/dec/webp_dec.c ] && [ -f build/webp/src/webp/decode.h ]; then
	CF="$CF -DMG_HAVE_WEBP=1 -Ibuild/webp"
else
	echo "(no build/webp/src: the core is built without its WebP decoder)"
fi
# FFmpeg's decoders (tools/build-ffmpeg-qnx.sh) for MediaCodec and MediaPlayer, where they are built.
FFLIB=""
# BearSSL (tools/build-bearssl-qnx.sh) for the player's HTTPS, where it is built: BB10's OpenSSL offers TLS 1.0 alone.
BRLIB=
if [ -f build/bearssl/qnx/libbearssl.a ]; then
	CF="$CF -DMG_HAVE_BEARSSL=1 -Ibuild/bearssl/bearssl-0.6/inc"
	BRLIB=build/bearssl/qnx/libbearssl.a
else
	echo "(no build/bearssl/qnx/libbearssl.a: the player's HTTPS is BB10's OpenSSL, TLS 1.0 -- tools/build-bearssl-qnx.sh)"
fi
# eSpeak NG (tools/build-espeak-qnx.sh) for a Java app's TextToSpeech (app/bb10/speech.c), where it is built.
ESLIB=
if [ -f build/espeak/qnx/libespeak-ng.a ]; then
	CF="$CF -DMG_HAVE_ESPEAK=1 -Ibuild/espeak/espeak-ng-1.52.0/src/include"
	ESLIB=build/espeak/qnx/libespeak-ng.a
else
	echo "(no build/espeak/qnx/libespeak-ng.a: the player is built without speech synthesis -- tools/build-espeak-qnx.sh)"
fi
if [ -f build/ffmpeg-qnx/libffmpeg.a ]; then
	CF="$CF -DMG_HAVE_FFMPEG=1 -Ibuild/ffmpeg-qnx/include"
	FFLIB=build/ffmpeg-qnx/libffmpeg.a
else
	echo "(no build/ffmpeg-qnx/libffmpeg.a: the player is built without video decoding -- tools/build-ffmpeg-qnx.sh)"
fi
# The core's objects are the tests' build's where they are up to date (tools/build-tests-qnx.sh: -O1); built here otherwise.
srcs=$(find core/src -maxdepth 3 -name '*.c' ! -path 'core/src/host/win32/*' ! -name 'mg_host_win32.c')
srcs="$srcs core/tests/mg_gfx_standin.c $(ls app/bb10/*.c)"
zsrcs=$(find core/third_party/zlib -maxdepth 1 -name '*.c' ! -name 'gz*.c')
# libjpeg-turbo, for app/bb10/jpeg.c: each of its files but those that others include.
JT=app/bb10/libjpeg-turbo
zsrcs="$zsrcs $(find $JT -name '*.c' ! -name 'jccolext.c' ! -name 'jdcolext.c' ! -name 'jdcol565.c' ! -name 'jdmrgext.c' ! -name 'jdmrg565.c' ! -name 'jstdhuff.c' ! -name 'jsimd_none.c') $JT/simd/jsimd_arm_neon.S"

# Compiled MEGLER_JOBS at once (4 by default: the PC this is built on powers off under more), each object again only when its
# source or a header it hangs on is newer: the core's objects on the core's headers alone; the player's on the player's too.
newest() { find "$@" -name '*.h' -printf '%T@ %p\n' 2>/dev/null | sort -rn | head -1 | cut -d' ' -f2-; }
# What the loader's patcher is, core/src/ld and core/src/arm: what one Megler found of a library is good for the next while they are the same (mg_ld_text.c, record_build).
PATCHER_SUM=0x$(cat core/src/ld/* core/src/arm/* | tr -d '\r' | sha256sum | cut -c1-8)u
if [ "$(cat $OUT/patcher.sum 2>/dev/null)" != "$PATCHER_SUM" ]; then rm -f "$OBJ/core_src_ld_mg_ld_text_c.o"; echo "$PATCHER_SUM" > $OUT/patcher.sum; fi
export PATCHER_SUM
NEW_CORE="$(newest core/src core/include)"; NEW_APP="$(newest core/src core/include app/bb10)"
export QCC CF OBJ LOG
compile_one() {
	s=$1; o="$OBJ/${s//[\/.]/_}.o"
	case "$s" in core/third_party/zlib/*) f="-Wc,-std=gnu11 -D_QNX_SOURCE -Icore/third_party/zlib -O2 -w" ;;
	app/bb10/libjpeg-turbo/*) f="-Wc,-mfpu=neon -D_QNX_SOURCE -Iapp/bb10/libjpeg-turbo -Iapp/bb10/libjpeg-turbo/simd -O2 -w" ;;
	core/src/ld/mg_ld_text.c) f="$CF -DMG_PATCHER_SUM=$PATCHER_SUM" ;; *) f=$CF ;; esac
	if $QCC $f -c "$s" -o "$o" 2>"$o.err"; then echo built; else rm -f "$o"; echo "FAIL $s"; fi
	[ -s "$o.err" ] && cat "$o.err" >> "$LOG"
	rm -f "$o.err"
}
export -f compile_one
todo=(); nok=0
for s in $srcs $zsrcs; do
	o="$OBJ/${s//[\/.]/_}.o"
	case "$s" in core/third_party/zlib/*|app/bb10/libjpeg-turbo/*) h=$s ;; app/*) h=$NEW_APP ;; *) h=$NEW_CORE ;; esac
	if [ -f "$o" ] && [ "$o" -nt "$s" ] && [ "$o" -nt "$h" ]; then nok=$((nok+1)); else todo+=("$s"); fi
done
results=""
[ ${#todo[@]} -gt 0 ] && results=$(printf '%s\n' "${todo[@]}" | xargs -P "${MEGLER_JOBS:-4}" -I{} bash -c 'compile_one {}')
built=$(printf '%s\n' "$results" | grep -c '^built$'); nok=$((nok+built))
fails=$(printf '%s\n' "$results" | grep -c '^FAIL')
printf '%s\n' "$results" | grep '^FAIL' | tee -a "$LOG" | head -60
echo "compiled_ok=$nok (built now $built) compile_fails=$fails"
# (Said as a compiler says it, and the script fails: a build that went no further looked like one that had nothing to say.)
if [ "$fails" -gt 0 ]; then
	grep -E ' error: ' "$LOG" | head -20
	exit 1
fi
if [ "$fails" -eq 0 ]; then
	# (The objects by a linker script: since the core has libvpx their names are more than the 32,767 characters Windows takes.)
	# (And the program's own heap in the C library's place for all that is linked here: core/src/host/mg_heap_qnx.c.)
	WRAP="-Wl,--wrap,malloc -Wl,--wrap,calloc -Wl,--wrap,realloc -Wl,--wrap,free -Wl,--wrap,memalign -Wl,--wrap,posix_memalign"
	{ echo "INPUT("; ls "$(cygpath -m "$PWD")/$OBJ"/*.o; echo ")"; } > $OUT/objects.ld
	if $QCC $WRAP -o $OUT/megler-player $OUT/objects.ld $FFLIB $ESLIB $BRLIB -lssl -lcrypto -lscreen -lbps -lasound -laudio_manager -lwifi -lbtapi -lgif -lfreetype -lcamapi -lclipboard -lm -lsocket 2>>"$LOG"; then
		echo "LINK_OK $OUT/megler-player"
		# MEGLER_COUNT_CALLS=1: a second player beside it that counts what it asks of the system (probe/hostcalls.h).
		if [ -n "${MEGLER_COUNT_CALLS:-}" ]; then
			$QCC $CF -Iprobe -DMG_COUNT_CALLS=1 -c core/src/host/mg_host_posix.c -o $OUT/mg_host_posix.calls.o 2>>"$LOG" &&
				sed "s|[^ ]*/core_src_host_mg_host_posix_c.o|$(cygpath -m "$PWD")/$OUT/mg_host_posix.calls.o|" $OUT/objects.ld > $OUT/objects.calls.ld &&
				$QCC $WRAP -o $OUT/megler-player.calls $OUT/objects.calls.ld $FFLIB $ESLIB $BRLIB -lssl -lcrypto -lscreen -lbps -lasound -laudio_manager -lwifi -lbtapi -lgif -lfreetype -lcamapi -lclipboard -lm -lsocket 2>>"$LOG" &&
				echo "LINK_OK $OUT/megler-player.calls"
		fi
	else
		echo "LINK_FAIL (see $LOG)"; tail -20 "$LOG"
	fi
fi
