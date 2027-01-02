#!/bin/sh -e
# Makes what a console downloads to update itself (src/updater.cpp):
#   bundle.sh <output dir>     -> volcano-os-<version>-<arch>-image<n>.tar.gz
# <n> is the image level it needs (needs-image). Run it on Debian 13, like the card image, on the same kind of
# processor: the release workflow does that.
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:?usage: bundle.sh <output dir>}"
root="$(mktemp -d)"
trap 'rm -rf "$root"' EXIT
chmod 755 "$root"
"$here/build.sh" "$root"
name="volcano-os-$(cat "$root/VERSION")-$(uname -m)-image$(cat "$here/needs-image").tar.gz"
mkdir -p "$out"
tar -C "$root" --owner=0 --group=0 -czf "$out/$name" .
echo "$out/$name"
