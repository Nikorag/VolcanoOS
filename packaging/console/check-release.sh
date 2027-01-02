#!/bin/sh -e
# check-release.sh v0.3.0: stops a release that consoles would get wrong. Run by the release workflow.
cd "$(dirname "$0")/../.."
tag="${1:?usage: check-release.sh <tag>}"
fail() { echo "$*" >&2; exit 1; }
level() { git show "$1:image/stage-volcano/01-volcano/files/volcano-image" 2>/dev/null || echo 0; }

version="$(sed -n 's/^project(ZontoVolcano VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
[ "$tag" = "v$version" ] || fail "The tag is $tag but CMakeLists.txt says $version. Consoles go by the version the software reports."

image="$(level HEAD)"
needs="$(cat packaging/console/needs-image)"
[ "$needs" -le "$image" ] || fail "packaging/console/needs-image is $needs, but the card image in this release is only at level $image."

# The system around the software changed: new cards need a new number, so that software can ask for it.
last="$(git describe --tags --abbrev=0 --match 'v*' HEAD^ 2>/dev/null || true)"
if [ -n "$last" ] && ! git diff --quiet "$last" HEAD -- image/stage-volcano && [ "$image" -le "$(level "$last")" ]; then
	fail "image/stage-volcano changed since $last. Raise the number in its files/volcano-image, and if this software
doesn't work on cards without that change, put the same number in packaging/console/needs-image."
fi
echo "Volcano OS $version, for cards at image level $needs or newer"
