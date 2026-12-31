#!/usr/bin/env bash
# Android's System WebView for the Android root, from AOSP's own server, into build/webview (not part of the repository):
#
#   tools/webview-fetch.sh [abi]      (from Git Bash or WSL; needs curl, tar, sha1sum and git)
#
#   abi: armeabi-v7a (the default, as below); arm64-v8a, x86 or x86_64 for desktop Windows' packages (docs/DESKTOP.md):
#   the same Chromium release's prebuilt for that processor, from the same commit's folder of its name, into
#   build/webview/<abi>/webview.apk.
#
#   build/webview/webview.apk         AOSP's prebuilt WebView for 32-bit ARM, Chromium 140.0.7339.15: the APK Android 16
#                                     (android-16.0.0_r4) builds into its image as /system/app/webview/webview.apk.
#                                     platform/external/chromium-webview at commit 27d78d3db63b (android-16.0.0_r4),
#                                     folder 140.0.7339.15/arm: 90,862,891 bytes, SHA-1 f898c8c95a3cd64119e135802c5fd85f1e388e3a
#                                     (git blob 47f7baac42e40925e84f859d200e713c6329354c). com.android.webview, versionCode
#                                     733901500, minSdkVersion 29, targetSdkVersion 36; lib/armeabi-v7a/libwebviewchromium.so
#                                     stored in it, its classes.dex, its resources a shared library's.
#                                     (128.0.6613.88, Android 15's, is the one the root had before: 86,760,206 bytes, SHA-1
#                                     7698153247712ffb3fbc230db993b7dc67759428, blob 54e5b6f82a2c5677264c2d10b496fd90c2afb923; 136.0.7103.129,
#                                     Android 16 QPR1: 90,519,040 bytes, SHA-1 f1a1dcf3c9259dfaa5504db3e6131896a8f2150c, blob
#                                     5b91211ceb4fb87097ed6ee448a9ffe3899649e1.)
#   build/webview/aosp/webkit/        frameworks/base/core/java/android/webkit at android-16.0.0_r1, the release that ships
#                                     that WebView: what core/framework-overlay/android/webkit was taken from, to compare.
#
# tools/dvm-android-root.sh puts the APK in the Android root as app/webview/webview.apk, which an app sees as
# /system/app/webview/webview.apk (docs/JAVA.md, "The WebView"). Why this WebView and not the Android 9 image's own (Chromium
# 66, built for 64-bit ARM alone, its bytecode only in the image's .vdex) is said there.
#
# What is there already is not fetched again (remove it to fetch it anew).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/webview"
BASE="https://android.googlesource.com/platform"
COMMIT=27d78d3db63b2dbe56d1136b7cefc502ca50548d
VERSION=140.0.7339.15
SHA1=f898c8c95a3cd64119e135802c5fd85f1e388e3a
TAG=android-16.0.0_r4
mkdir -p "$OUT"

fetch() { # url, file
  local try
  for try in 1 2 3 4; do
    if curl -s -S -L -f -m 1800 -o "$2" "$1"; then return 0; fi
    echo "    try $try failed, waiting" >&2
    sleep $((try * 20))
  done
  echo "cannot fetch $1" >&2
  exit 1
}

ABI="${1:-armeabi-v7a}"
if [ "$ABI" != armeabi-v7a ]; then
  # The same release built for the desktop's processors (docs/DESKTOP.md), each the one file of its folder there, into
  # build/webview/<abi>/webview.apk: checked against its git blob in that commit.
  case "$ABI" in
    arm64-v8a) FOLDER=arm64; BLOB=5d466d668c505ae2dbbf7b3a36ca0f57833b5506 ;;
    x86) FOLDER=x86; BLOB=9a4e1e886ae34ecb51aae58573d21b3a1714b406 ;;
    x86_64) FOLDER=x86_64; BLOB=0b8ea7c8f0961d1d84392830021673ec037f5215 ;;
    *) echo "usage: tools/webview-fetch.sh [armeabi-v7a|arm64-v8a|x86|x86_64]" >&2; exit 2 ;;
  esac
  DEST="$OUT/$ABI/webview.apk"
  mkdir -p "$OUT/$ABI"
  if [ -f "$DEST" ] && [ "$(git hash-object "$DEST")" = "$BLOB" ]; then
    echo "    have build/webview/$ABI/webview.apk (Chromium $VERSION)"
  else
    fetch "$BASE/external/chromium-webview/+archive/$COMMIT/$VERSION/$FOLDER.tar.gz" "$OUT/.fetch.tar.gz"
    rm -rf "$OUT/.unpack"
    mkdir -p "$OUT/.unpack"
    tar -xzf "$OUT/.fetch.tar.gz" -C "$OUT/.unpack"
    [ "$(git hash-object "$OUT/.unpack/webview.apk")" = "$BLOB" ] || { echo "the WebView APK fetched for $ABI is not the one expected" >&2; exit 1; }
    mv "$OUT/.unpack/webview.apk" "$DEST"
    rm -rf "$OUT/.unpack" "$OUT/.fetch.tar.gz"
    echo "    build/webview/$ABI/webview.apk: Chromium $VERSION, $(stat -c%s "$DEST") bytes"
  fi
  exit 0
fi

if [ -f "$OUT/webview.apk" ] && echo "$SHA1  $OUT/webview.apk" | sha1sum -c --quiet 2> /dev/null; then
  echo "    have build/webview/webview.apk (Chromium $VERSION)"
else
  # gitiles hands a folder over as a tar archive; the APK is the folder's one file.
  fetch "$BASE/external/chromium-webview/+archive/$COMMIT/$VERSION/arm.tar.gz" "$OUT/.fetch.tar.gz"
  rm -rf "$OUT/.unpack"
  mkdir -p "$OUT/.unpack"
  tar -xzf "$OUT/.fetch.tar.gz" -C "$OUT/.unpack"
  echo "$SHA1  $OUT/.unpack/webview.apk" | sha1sum -c --quiet || { echo "the WebView APK fetched is not the one expected" >&2; exit 1; }
  mv "$OUT/.unpack/webview.apk" "$OUT/webview.apk"
  rm -rf "$OUT/.unpack" "$OUT/.fetch.tar.gz"
  echo "    build/webview/webview.apk: Chromium $VERSION, $(stat -c%s "$OUT/webview.apk") bytes"
fi

if [ -f "$OUT/aosp/webkit/WebViewFactory.java" ]; then
  echo "    have build/webview/aosp/webkit"
else
  mkdir -p "$OUT/aosp/webkit"
  fetch "$BASE/frameworks/base/+archive/refs/tags/$TAG/core/java/android/webkit.tar.gz" "$OUT/.fetch.tar.gz"
  tar -xzf "$OUT/.fetch.tar.gz" -C "$OUT/aosp/webkit"
  rm -f "$OUT/.fetch.tar.gz"
  echo "    build/webview/aosp/webkit: android.webkit at $TAG, $(ls "$OUT/aosp/webkit" | wc -l) files"
fi
