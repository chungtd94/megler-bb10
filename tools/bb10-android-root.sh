#!/usr/bin/env bash
# Puts the Android root -- what an app written in Java runs on: Android 9's libcore and its natives, Megler's framework,
# the platform's resources, ICU's data, the time zones, the fonts -- on the BlackBerry, as megler-player's --root:
#
#   tools/bb10-android-root.sh [--no-upload] FROM [DEVICE_DIR]
#
# --no-upload makes build/android-root.tar alone (the library app's BAR carries it and unpacks it at its first start,
# tools/build-library-qnx.sh). Android's System WebView (app/webview) goes in too, as on W10M; MEGLER_BB10_NO_WEBVIEW=1
# leaves it out (86 MB less).
#
# FROM is a root as Megler for Windows 10 Mobile puts one together (megler-w10m tools/dvm-android-root.sh: Android 9's
# files out of Google's emulator image, libcore's natives built for ARMv7 -- the same 32-bit ARM code here), or the folder
# android of its ARM package (a ZIP file, whose names have %2B for +). Its
# framework and libcore overlay are replaced by this repository's (tools/build-framework.sh, tools/build-libcore-overlay.sh),
# which go with this core's natives. DEVICE_DIR is
# /accounts/1000/shared/misc/megler/android unless given. The phone is reached as tools/bb10-ssh.sh says.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UPLOAD=1
[ "${1:-}" = --no-upload ] && { UPLOAD=0; shift; }
FROM="${1:?a folder laid out like the system folder of Android}"
TO="${2:-/accounts/1000/shared/misc/megler/android}"
STAGE="$ROOT/build/android-root"
for f in build/framework/megler-framework.dex build/libcore-overlay/megler-libcore.dex; do
  [ -f "$ROOT/$f" ] || { echo "no $f: run tools/build-framework.sh and tools/build-libcore-overlay.sh" >&2; exit 1; }
done
rm -rf "$STAGE"
mkdir -p "$STAGE"
# ART, Android's own runtime, which the core runs the apps on where the root has it (mg_artvm_set_root): its libraries, its boot image,
# the framework's, the WebView's and Google Play services' code compiled ahead of time (lib-art, framework/arm, framework/art,
# framework/oat, app/webview/oat, ready: 110 MB). That code is of the very DEX files it was compiled of, so it goes in only where this
# repository's framework and libcore overlay are FROM's, byte for byte; else ART would not take it, and is left out whole: the
# apps run on Megler's own VM then. (tools/android9-art-image.sh of the W10M repository makes the image.)
ART=1
NOART=""
[ -f "$FROM/lib-art/libart.so" ] && [ -f "$FROM/framework/arm/boot.oat" ] || ART=0
for f in framework/megler-framework.dex framework/megler-framework-classes2.dex libcore-overlay/megler-libcore.dex; do
  cmp -s "$ROOT/build/$f" "$FROM/framework/$(basename "$f")" || { ART=0; echo "(build/$f is not FROM's: its compiled code is of another)"; }
done
if [ $ART = 0 ]; then
  echo "(the root goes without ART: the apps run on Megler's own VM)"
  NOART="--exclude=./lib-art --exclude=./framework/arm --exclude=./framework/art --exclude=./framework/oat --exclude=./app/webview/oat --exclude=./ready"
fi
if [ "${MEGLER_BB10_NO_WEBVIEW:-0}" = 1 ]; then (cd "$FROM" && tar -cf - --exclude=./app $NOART .) | (cd "$STAGE" && tar -xf -)
else (cd "$FROM" && tar -cf - $NOART .) | (cd "$STAGE" && tar -xf -); fi
# (ART's libraries newer than FROM's, of the same boot image: build/lib-art, or where MEGLER_ART_LIBS says -- what tools/android9-art.sh of the W10M repository
# leaves in build/android9/lib-art, all four of one build. An app's image of its classes needs libdex2oat.so of 2026-12-27 or later.)
ARTLIBS="${MEGLER_ART_LIBS:-$ROOT/build/lib-art}"
if [ $ART = 1 ] && [ -f "$ARTLIBS/libart.so" ]; then
  cp "$ARTLIBS"/lib{art,dex2oat,dexfile,openjdkjvm}.so "$STAGE/lib-art/"
  echo "ART's libraries: $ARTLIBS's"
fi
# (eSpeak NG's data, for the player's speech synthesis: tools/build-espeak-qnx.sh.)
if [ -f "$ROOT/build/espeak/espeak-ng-data/phondata" ]; then cp -r "$ROOT/build/espeak/espeak-ng-data" "$STAGE/"
else echo "(no build/espeak/espeak-ng-data: the root goes without speech synthesis's data -- tools/build-espeak-qnx.sh)"; fi
# (PDFium, for the PDF files that apps show with Android's PdfRenderer: BlackBerry 10 has no reader of them for an app. tools/build-pdfium.sh.)
if [ -f "$ROOT/build/pdfium/libmegler_pdf.so" ]; then cp "$ROOT/build/pdfium/libmegler_pdf.so" "$STAGE/lib/"
else echo "(no build/pdfium/libmegler_pdf.so: PdfRenderer shows no PDF files -- tools/build-pdfium.sh)"; fi
# (The time zones, of now and not Android 9's of 2018, whatever FROM has: core/timezones, as libcore and the C library read them, and ICU's own put into its data.)
rm -f "$STAGE/usr/share/zoneinfo/tzdata" "$STAGE/usr/share/zoneinfo/tzlookup.xml"
cp "$ROOT/core/timezones/tzdata" "$ROOT/core/timezones/tzlookup.xml" "$STAGE/usr/share/zoneinfo/"
mv "$STAGE/usr/icu/icudt60l.dat" "$STAGE/usr/icu/icudt60l.dat.was"
(cd "$ROOT" && python tools/make-timezones.py icu build/android-root/usr/icu/icudt60l.dat.was core/timezones build/android-root/usr/icu/icudt60l.dat)
rm "$STAGE/usr/icu/icudt60l.dat.was"
# (Android's colour emoji, Android 10's NotoColorEmoji.ttf -- under the SIL Open Font License, as the root's other fonts -- out of the SDK's
# platforms/android-29: the phone's own font of them is of 2013 and has no flags. Windows 10 Mobile has one of its own.)
EMOJI="${MEGLER_EMOJI_FONT:-$(cygpath -u "${USERPROFILE:-$HOME}" 2>/dev/null || echo "$HOME")/Documents/platforms/android-29/data/fonts/NotoColorEmoji.ttf}"
if [ -f "$EMOJI" ]; then cp "$EMOJI" "$STAGE/fonts/NotoColorEmoji.ttf"
else echo "(no $EMOJI (MEGLER_EMOJI_FONT): the emoji are the phone's own)"; fi
cp "$ROOT"/build/framework/megler-framework*.dex "$ROOT"/build/framework/megler-stubs.{txt,hash} "$STAGE/framework/"
cp "$ROOT/build/libcore-overlay/megler-libcore.dex" "$STAGE/framework/"
echo "android root: $(du -sh "$STAGE" | cut -f1)"
# (Not by tar: the same files are to give the same tar, by which an update downloads what differs.)
(cd "$ROOT" && python tools/bb10-root-tar.py build/android-root build/android-root.tar)
[ $UPLOAD = 1 ] || { echo "build/android-root.tar made ($(du -sh "$ROOT/build/android-root.tar" | cut -f1)), not uploaded"; exit 0; }
echo "to the device's $TO"
"$ROOT/tools/bb10-ssh.sh" scp "$ROOT/build/android-root.tar" "$TO.tar"
"$ROOT/tools/bb10-ssh.sh" "rm -rf $TO && mkdir -p $TO && cd $TO && tar -xf $TO.tar && rm $TO.tar && du -sk $TO"
