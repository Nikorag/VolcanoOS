#!/bin/sh -e
# Builds the launcher and everything that goes with it on a console into <dir>:
#   build.sh <dir>             /opt/volcano in the card image, the same folder in a VM, or a release bundle
# An update replaces that whole folder, so what belongs to the software goes here and not in image/.
# Needs a compiler, cmake and the -dev packages in image/stage-volcano/01-volcano/01-run-chroot.sh.
here="$(cd "$(dirname "$0")" && pwd)"
[ -n "$1" ] || { echo "usage: build.sh <dir>" >&2; exit 2; }
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cmake -S "$here/../.." -B "$work" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX="$1"
cmake --build "$work" -j"$(nproc)"
cmake --install "$work" --strip
"$here/egl/build.sh" "$1/lib/games"
install -d "$1/libexec"
install -m 755 "$here/session" "$here/screen" "$1/libexec/"
"$1/bin/ZontoVolcano" --version >"$1/VERSION"
