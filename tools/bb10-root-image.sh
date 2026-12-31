#!/usr/bin/env bash
# A root for tools/bb10-android-root.sh with ART's boot image, the framework's code and what is compiled against them made anew, out of another
# root (the folder android of a package of Megler's for Windows 10 Mobile): with other libraries of ART's than that root was made with, or
# another list of the classes the boot image holds.
#
#   tools/bb10-root-image.sh FROM TO
#
# FROM stays as it is; TO is made of it by hard links, so on the same disk, and holds the new files in place of the old.
#
#   MEGLER_W10M        the checkout of Megler for Windows 10 Mobile whose tools do it (../megler-w10m; build/local.env may say it, for this script and build-library-qnx.sh); its build/android9 has ART's
#                      libraries (lib-art: its tools/android9-art.sh), root (FROM) and root-art/framework (FROM's framework/art)
#   MEGLER_WSL_BUILD   where a test program of the core was built in WSL (tools/build-tests.sh arm --no-run) and an Android root is (android-root)
#   MEGLER_STAGE_APKS  a package's stage with bitgapps/ and platform-apps/: the code of Google Play services is compiled too (tools/android9-art-ready.sh);
#                      without, the phone compiles it at the first compile of an app, in half a minute
set -euo pipefail
FROM="$(cd "${1:?the root to start from}" && pwd)"
TO="${2:?the folder to make}"
[ -f "$(dirname "$0")/../build/local.env" ] && . "$(dirname "$0")/../build/local.env"
W="$(cd "${MEGLER_W10M:-$(dirname "$0")/../../megler-w10m}" && pwd)"
A9="$W/build/android9"
for f in "$FROM/framework/arm/boot.oat" "$A9/lib-art/libdex2oat.so" "$A9/root/framework/megler-libcore.dex" "$A9/root-art/framework/core-oj.jar"; do
  [ -f "$f" ] || { echo "no $f" >&2; exit 1; }
done
cmp -s "$FROM/framework/megler-framework.dex" "$A9/root/framework/megler-framework.dex" || { echo "$A9/root is another root than $FROM" >&2; exit 1; }
# (Its framework's classes ready made too, which the core has a place for here; and what apps' starts run of it all laid first.)
P="$W/tools/android9-art/profiles"
[ -n "${MEGLER_FRAMEWORK_RAN+said}" ] || { [ ! -f "$P/framework.ran" ] || export MEGLER_FRAMEWORK_RAN="$P/framework.ran"; }
MEGLER_FRAMEWORK_CLASSES="${MEGLER_FRAMEWORK_CLASSES-$W/tools/android9-art/framework-classes.txt}" bash "$W/tools/android9-art-image.sh"
rm -rf "$TO"
cp -al "$FROM" "$TO"
put() { rm -f "$2"; cp "$1" "$2"; }   # (a link's file is not written through)
for f in "$A9/lib-art/"*.so; do put "$f" "$TO/lib-art/$(basename "$f")"; done
for f in boot.art boot.oat boot.vdex boot.id; do put "$A9/image/arm/$f" "$TO/framework/arm/$f"; done
rm -f "$TO/framework/oat/arm/"*.art
for f in "$A9/image/oat/arm/"*.odex "$A9/image/oat/arm/"*.vdex "$A9/image/oat/arm/"*.art; do [ -f "$f" ] && put "$f" "$TO/framework/oat/arm/$(basename "$f")"; done
(cd "$A9/image/extra" && find . -type f ! -name .inputs) | while read -r f; do mkdir -p "$TO/$(dirname "$f")"; put "$A9/image/extra/$f" "$TO/$f"; done
rm -rf "$TO/ready" "$TO/profiles"
# (Which classes of Google Play services' go into the image beside their code, what of it is compiled and what lies first: measured, by the DEX files of the APK.)
if [ -d "$P" ]; then mkdir "$TO/profiles"; for f in "$P/"????????????????.prof "$P/"????????????????.ran; do [ ! -f "$f" ] || cp "$f" "$TO/profiles/"; done; fi
if [ -n "${MEGLER_STAGE_APKS:-}" ]; then
  STAGE="$(cd "$TO" && pwd).stage"   # (on a disk of the PC's: WSL reads it)
  mkdir -p "$STAGE"
  ln -s "$(cd "$TO" && pwd)" "$STAGE/android"
  for d in bitgapps platform-apps; do ln -s "$(cd "$MEGLER_STAGE_APKS/$d" && pwd)" "$STAGE/$d"; done
  MEGLER_READY_FLAGS="${MEGLER_READY_FLAGS-art-app-image}" bash "$W/tools/android9-art-ready.sh" "$STAGE" || echo "(some of the code was not made: the phone compiles it)"
  rm -f "$STAGE/android" "$STAGE/bitgapps" "$STAGE/platform-apps"; rmdir "$STAGE"
fi
echo "$TO: $(du -sh "$TO" | cut -f1); boot image $(sha256sum < "$TO/framework/arm/boot.id" | cut -c1-16)"
