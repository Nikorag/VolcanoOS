#!/bin/sh -e
# build.sh <output dir>: builds the libEGL.so.1 in egl.c. Needs only gcc.
src="$(cd "$(dirname "$0")" && pwd)"
out="$1"
real="/usr/lib/$(gcc -print-multiarch)/libEGL.so.1"
[ -e "$real" ] || { echo "no $real" >&2; exit 1; }
tmp="$(mktemp -d)"
# Link to the real library by its full path: by name it would find this one. The empty stand-in is only
# there to put that path into the result.
echo > "$tmp/empty.c"
gcc -shared -Wl,-soname,"$real" -o "$tmp/libreal.so" "$tmp/empty.c"
mkdir -p "$out"
gcc -O2 -Wall -Werror -shared -fPIC -fvisibility=hidden -Wl,-soname,libEGL.so.1 -Wl,--no-as-needed \
	-o "$out/libEGL.so.1" "$src/egl.c" "$tmp/libreal.so"
rm -rf "$tmp"
