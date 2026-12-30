#!/usr/bin/env bash
# FFmpeg's decoders for BlackBerry 10 (QNX 8, armle-v7, softfp, NEON): the shell's MediaCodec and MediaPlayer
# (app/bb10/codec.c), where Windows 10 Mobile has Media Foundation. BB10 has no decoder that gives an app its pictures
# (mm-renderer draws them itself), so they are decoded here, in software, with FFmpeg's NEON code.
#
#   tools/build-ffmpeg-qnx.sh [FFMPEG_SOURCE]     -> build/ffmpeg-qnx/libffmpeg.a and its headers
#
# FFMPEG_SOURCE is FFmpeg 4.3.1's source (build/ffmpeg-src unless given; any 4.x should do). LGPL 2.1 or later, built
# without --enable-gpl. Only what the shell asks for: H.264, H.265, VP9, VP8, AAC, MP3/MP2, Vorbis, FLAC and PCM decoders,
# the MP4/MOV, Matroska/WebM, Ogg, MP3, AAC, WAV and FLAC demuxers, the file protocol.
#
# configure runs in WSL with Ubuntu's arm-linux-gnueabi-gcc (soft-float ABI, as BB10's: HAVE_VFP_ARGS 0), which only
# makes config.h and the lists; every object is then compiled by the BB10 NDK's qcc, four at once, its config.h made
# QNX's where QNX differs.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="${1:-$ROOT/build/ffmpeg-src}"
CFG="$ROOT/build/ffmpeg-cfg"
OUT="$ROOT/build/ffmpeg-qnx"
NDK="${BBNDK_ROOT:-C:/Users/User/bbndk-10.3.1}"
export QNX_HOST="$NDK/host_10_3_1_12/win32/x86"
export QNX_TARGET="$NDK/target_10_3_1_995/qnx6"
export QNX_CONFIGURATION="$NDK/bbndk-config"
export PATH="$QNX_HOST/usr/bin:$PATH"
[ -f "$SRC/configure" ] || { echo "no FFmpeg source at $SRC" >&2; exit 1; }

wslpath_of() { local p; p="$(cd "$1" && pwd)"; echo "/mnt/${p:1:1}${p:2}"; }

if [ ! -f "$CFG/config.h" ] || [ "$CFG/config.h" -ot "$0" ]; then
	rm -rf "$CFG"
	mkdir -p "$CFG"
	cat > "$CFG/run.sh" <<EOF
cd "\$(dirname "\$0")"
'$(wslpath_of "$SRC")/configure' --enable-cross-compile --arch=arm --cpu=armv7-a --target-os=linux \\
  --cross-prefix=arm-linux-gnueabi- --extra-cflags="-mfloat-abi=softfp -mfpu=neon -mthumb" \\
  --enable-neon --enable-pic --disable-programs --disable-doc --disable-everything --disable-network --disable-autodetect \\
  --disable-avdevice --disable-swscale --disable-swresample --disable-postproc --disable-avfilter --enable-pthreads \\
  --enable-decoder=h264,hevc,vp9,vp8,mp3float,mp3,mp2float,aac,vorbis,flac,pcm_s16le,pcm_s16be,pcm_u8,pcm_f32le \\
  --enable-parser=h264,hevc,aac,mpegaudio,vorbis,flac \\
  --enable-demuxer=mov,mp3,aac,ogg,matroska,wav,flac \\
  --enable-protocol=file --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb > configure.out 2>&1 || { tail configure.out; exit 1; }
make -n libavutil/libavutil.a libavcodec/libavcodec.a libavformat/libavformat.a > make-n.txt 2>&1
EOF
	MSYS_NO_PATHCONV=1 wsl.exe -- bash "$(wslpath_of "$CFG")/run.sh"
	# QNX is not the Linux configure looked at.
	sed -i 's/^#define HAVE_SCHED_GETAFFINITY 1/#define HAVE_SCHED_GETAFFINITY 0/; s/^#define HAVE_SYSCTL 1/#define HAVE_SYSCTL 0/; s/^#define HAVE_GETAUXVAL 1/#define HAVE_GETAUXVAL 0/; s/^#define HAVE_PRCTL 1/#define HAVE_PRCTL 0/; s/^#define HAVE_ASM_TYPES_H 1/#define HAVE_ASM_TYPES_H 0/; s/^#define HAVE_LINUX_PERF_EVENT_H 1/#define HAVE_LINUX_PERF_EVENT_H 0/; s/^#define HAVE_SYS_SOUNDCARD_H 1/#define HAVE_SYS_SOUNDCARD_H 0/; s/^#define CONFIG_LINUX_PERF 1/#define CONFIG_LINUX_PERF 0/; s/^#define CONFIG_ICONV 1/#define CONFIG_ICONV 0/' "$CFG/config.h"
fi
[ -f "$CFG/make-n.txt" ] || { echo "configure gave no object list" >&2; exit 1; }

mkdir -p "$OUT/obj"
LOG="$OUT/errors.log"
: > "$LOG"
QCC="$QNX_HOST/usr/bin/qcc.exe -V4.8.3,gcc_ntoarmv7le"
CF="-Wc,-std=gnu99 -D_QNX_SOURCE -D_ISOC99_SOURCE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -DHAVE_AV_CONFIG_H -DPIC -fPIC
 -mfpu=neon -mfloat-abi=softfp -mthumb -O2 -fomit-frame-pointer -fno-math-errno -fno-signed-zeros -fno-tree-vectorize -w
 -I$CFG -I$SRC -I$SRC/compat/atomics/gcc"
export QCC CF OUT LOG SRC CFG
# (object, source) of every compile make would run, the source relative to FFmpeg's tree.
grep -o -E -- '-c -o [^ ]+\.o src/[^ ]+\.(c|S)' "$CFG/make-n.txt" | sed 's/^-c -o //; s# src/# #' > "$OUT/objects.txt"
compile_one() {
	o="$OUT/obj/$(echo "$1" | sed 's#/#_#g')"
	s="$SRC/$2"
	if [ -f "$o" ] && [ "$o" -nt "$s" ] && [ "$o" -nt "$CFG/config.h" ]; then echo ok; return; fi
	if $QCC $CF -c "$s" -o "$o" 2> "$o.err"; then rm -f "$o.err"; echo ok; else { echo "== $2"; cat "$o.err"; } >> "$LOG"; rm -f "$o.err"; echo "FAIL $2"; fi
}
export -f compile_one
res=$(cat "$OUT/objects.txt" | xargs -P "${MEGLER_JOBS:-4}" -L1 bash -c 'compile_one "$0" "$1"')
echo "compiled $(printf '%s\n' "$res" | grep -c '^ok$') of $(grep -c . "$OUT/objects.txt")"
fails=$(printf '%s\n' "$res" | grep '^FAIL' || true)
if [ -n "$fails" ]; then printf '%s\n' "$fails" | sed -n 1,30p; echo "(errors: $LOG)"; exit 1; fi
rm -f "$OUT/libffmpeg.a"
"$QNX_HOST/usr/bin/ntoarmv7-ar.exe" rcs "$OUT/libffmpeg.a" "$OUT"/obj/*.o
# The headers the shell includes, with the generated ones.
rm -rf "$OUT/include"
for lib in libavutil libavcodec libavformat; do
	mkdir -p "$OUT/include/$lib"
	cp "$SRC/$lib"/*.h "$OUT/include/$lib/"
done
cp "$CFG/libavutil/avconfig.h" "$OUT/include/libavutil/" 2>/dev/null || true
cp "$CFG/libavutil/ffversion.h" "$OUT/include/libavutil/" 2>/dev/null || true
echo "built $OUT/libffmpeg.a ($(du -k "$OUT/libffmpeg.a" | cut -f1) KB)"
