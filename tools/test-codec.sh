#!/bin/bash
# tools/test-codec.c, in WSL or on Linux: its films made with ffmpeg (libx264), and FFmpeg 4.3's libraries as the player has them, where they were installed:
#
#   tools/test-codec.sh [FFmpeg 4.3's libraries and headers: ~/fftest/out] [a folder to work in]
#
# (./configure --prefix=~/fftest/out --disable-asm --disable-everything --enable-decoder=h264,vp9,vp8 --enable-parser=h264 --enable-demuxer=mov,ivf --enable-protocol=file --enable-bsf=h264_mp4toannexb; make install)
set -e
cd "$(dirname "$0")/.."
FF=${1:-$HOME/fftest/out}; W=${2:-/tmp/megler-codec}
mkdir -p "$W"
film() { [ -s "$W/$1.mp4" ] || ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=$2:rate=30" -frames:v "$3" -c:v libx264 -pix_fmt yuv420p "${@:4}" "$W/$1.mp4"; }
film plain 192x128 150 -g 60 -bf 0 -preset veryfast
film b-frames 208x144 130 -g 50 -keyint_min 50 -sc_threshold 0 -bf 3 -preset fast
film refs 176x144 100 -g 45 -keyint_min 45 -sc_threshold 0 -bf 5 -refs 4 -preset slow -x264-params b-pyramid=normal
vpx() { [ -s "$W/$1.ivf" ] || ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=$2:rate=30" -frames:v "$3" -c:v "$4" -pix_fmt "$5" -g 40 -deadline good -cpu-used 5 -lag-in-frames 12 -auto-alt-ref 1 "${@:6}" "$W/$1.ivf"; }
vpx nine 320x568 100 libvpx-vp9 yuv420p -b:v 400k
vpx nine-odd 177x143 90 libvpx-vp9 yuv420p -b:v 200k
vpx nine-tiles 1080x608 60 libvpx-vp9 yuv420p -b:v 1500k -tile-columns 2 -frame-parallel 1
vpx nine-ten 176x144 50 libvpx-vp9 yuv420p10le -b:v 200k -profile:v 2
vpx nine-444 176x144 20 libvpx-vp9 yuv444p -b:v 200k -profile:v 1
vpx nine-lossless 176x144 20 libvpx-vp9 yuv420p -lossless 1
vpx eight 320x568 90 libvpx yuv420p -b:v 400k
vpx eight-odd 177x143 90 libvpx yuv420p -b:v 200k -slices 2
gcc -std=gnu11 -O1 -g -Wall -Wno-unused-function -Wno-deprecated-declarations ${SANITIZE--fsanitize=address,undefined} -Itools/pc -Iapp/bb10 -Icore/include -I"$FF/include" -o "$W/test-codec" tools/test-codec.c \
    -L"$FF/lib" -lavformat -lavcodec -lavutil -lm -lpthread
for f in plain b-frames refs; do "$W/test-codec" "$W/$f.mp4" & done; "$W/test-codec" "$W"/*.ivf &
for j in $(jobs -p); do wait "$j" || bad=1; done
[ -z "$bad" ]
