#!/usr/bin/env bash
# The kit for people with a rooted BlackBerry 10 phone: the newest library of build/library-qnx, the scripts and the README of tools/kit-bb10, three of the tests' apps.
#
#   MEGLER_BB10_SOURCE=<where the source is> tools/kit-bb10.sh      build/kit-bb10/Megler-BB10-<version>.zip
#
# Megler is GPL-3.0: whoever gets the package is to be told where its source is. Without that address the kit is a draft, and called one.
# Nobody's key is in it (AutoRoot's id_rsa4x: everybody has their own copy).
set -euo pipefail
cd "$(dirname "$0")/.."
BAR="$(ls -t build/library-qnx/Megler_*_BB10.bar 2>/dev/null | head -1)"
[ -n "$BAR" ] || { echo "no build/library-qnx/Megler_*_BB10.bar: run tools/build-library-qnx.sh" >&2; exit 1; }
V="$(basename "$BAR" | sed 's/^Megler_//; s/_BB10.bar$//')"
SOURCE="${MEGLER_BB10_SOURCE:-}"
NAME="Megler-BB10-$V"
[ -n "$SOURCE" ] || { NAME="$NAME-draft"; SOURCE="(not said yet: this is a draft, not to be given to anybody)"; }
OUT="build/kit-bb10/$NAME"
rm -rf "$OUT" "$OUT.zip"
mkdir -p "$OUT/apks"
cp "$BAR" LICENSE docs/THIRD-PARTY.md "$OUT/"
# (The licences of what the package is made with go with it.)
cp -r docs/licenses "$OUT/licenses"
# (Windows PowerShell 5.1 takes a script without the mark for the PC's own code page.)
{ printf '\xef\xbb\xbf'; sed 's/\r$//; s/$/\r/' tools/kit-bb10/megler-bb10.ps1; } > "$OUT/megler-bb10.ps1"
{ printf '\xef\xbb\xbf'; sed "s/\r\$//; s|@VERSION@|$V|g; s|@SOURCE@|$SOURCE|g; s/\$/\r/" tools/kit-bb10/README.txt; } > "$OUT/README.txt"
for f in tools/kit-bb10/*.cmd; do sed 's/\r$//; s/$/\r/' "$f" > "$OUT/$(basename "$f")"; done
for a in hello demos sound; do
  if [ -f "build/guest/java/$a.apk" ]; then cp "build/guest/java/$a.apk" "$OUT/apks/megler-test-$a.apk"
  else echo "(no build/guest/java/$a.apk: tools/build-test-app.sh makes the tests' apps)"; fi
done
# (Neither a key nor anybody's name slips in.)
if grep -rlE "PRIVATE KEY" "$OUT" --exclude='*.bar' 2>/dev/null | grep -q .; then echo "a private key is in $OUT" >&2; exit 1; fi
ls -la "$OUT" "$OUT"/apks 2>/dev/null | awk '{print $5, $9}'
( cd build/kit-bb10 && powershell.exe -NoProfile -Command "Compress-Archive -Path '$NAME' -DestinationPath '$NAME.zip' -CompressionLevel Optimal -Force" )
ls -la "$OUT.zip" | awk '{print $5, $9}'
