#!/usr/bin/env bash
# bar-blocks (tools/bar-blocks.c), built for this computer where it is not yet, and run with these arguments (its files as they are called from the repository's root):
#
#   tools/bar-blocks.sh map <folder> <map> | pack <BAR> <new BAR> | parts <BAR> <old map>
#
# It takes a C compiler of this computer (cc, gcc or clang); on Windows, WSL's. Where there is none it says so and answers 3.
set -euo pipefail
cd "$(dirname "$0")/.."
case "$(uname -s)" in
MINGW*|MSYS*|CYGWIN*)
	command -v wsl.exe > /dev/null 2>&1 || { echo "bar-blocks: no WSL, whose C compiler it is built with" >&2; exit 3; }
	export MSYS_NO_PATHCONV=1
	exec wsl.exe --cd "$(pwd -W)" -e bash tools/bar-blocks.sh "$@" ;;
esac
CC="${CC:-$(command -v cc || command -v gcc || command -v clang || true)}"
[ -n "$CC" ] || { echo "bar-blocks: no C compiler" >&2; exit 3; }
Z=core/third_party/zlib
EXE="build/bar-blocks-$(uname -s)-$(uname -m)"
SRC="tools/bar-blocks.c app/bb10/blocks.c $Z/adler32.c $Z/compress.c $Z/crc32.c $Z/deflate.c $Z/inffast.c $Z/inflate.c $Z/inftrees.c $Z/trees.c $Z/zutil.c"
for s in $SRC app/bb10/blocks.h $Z/deflate.h; do
	[ "$EXE" -nt "$s" ] && continue
	mkdir -p build
	"$CC" -O2 -w -D_GNU_SOURCE -DHAVE_UNISTD_H -I$Z -o "$EXE" $SRC -lpthread || { echo "bar-blocks: did not build" >&2; exit 3; }
	break
done
exec "./$EXE" "$@"
