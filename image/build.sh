#!/usr/bin/env bash
# Build a flashable Volcano OS SD-card image (Raspberry Pi OS Lite + the launcher).
#
#   ./image/build.sh            -> image/out/<date>-volcano-os.img.xz
#
# Needs Docker (Docker Desktop on macOS, or any Linux box) and ~15 GB free disk.
# Podman works too if it runs as root: DOCKER=podman ./image/build.sh
# Settings via environment:
#   VOLCANO_COUNTRY   Wi-Fi regulatory country code        (default GB)
#   VOLCANO_TZ        timezone                             (default Europe/London)
#   VOLCANO_SSH       0 = leave the SSH server off         (default 1; login zonto / zonto)
#   PIGEN_REF         pi-gen branch/tag to build with      (default arm64: Debian 13, trixie)
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/.." && pwd)"
WORK="${WORK:-$HERE/work}"
OUT="$HERE/out"
PIGEN_REF="${PIGEN_REF:-arm64}"
COUNTRY="${VOLCANO_COUNTRY:-GB}"
TZONE="${VOLCANO_TZ:-Europe/London}"
SSH="${VOLCANO_SSH:-1}"

export DOCKER="${DOCKER:-docker}"  # pi-gen reads this too
command -v "$DOCKER" >/dev/null || { echo "$DOCKER is required (https://docs.docker.com/get-docker/)" >&2; exit 1; }
"$DOCKER" info >/dev/null 2>&1 || { echo "$DOCKER is installed but not running" >&2; exit 1; }

mkdir -p "$WORK" "$OUT"

# pi-gen looks for the word "rootless" in `docker info`, which podman prints even when it isn't.
if "$DOCKER" --version | grep -qi podman; then
  [ "$("$DOCKER" info --format '{{.Host.Security.Rootless}}')" = false ] || { echo "podman must run as root for this build" >&2; exit 1; }
  cat >"$WORK/podman-root" <<EOF
#!/bin/sh
case "\$1 \$3" in
  "info "*) exit 0 ;;
  "cp -")  # docker streams the folder under its own name; podman uses an absolute one
    n=\$(basename "\${2#*:}"); t=\$(mktemp -d) && mkdir "\$t/\$n" && podman cp "\$2/." "\$t/\$n/" && tar -C "\$t" -cf - "\$n"; r=\$?; rm -rf "\$t"; exit \$r ;;
esac
exec $(command -v "$DOCKER") "\$@"
EOF
  chmod +x "$WORK/podman-root"
  export DOCKER="$WORK/podman-root"
  # Podman mounts volumes "nodev"; the root filesystem is built in this one and needs device nodes.
  export PIGEN_DOCKER_OPTS="${PIGEN_DOCKER_OPTS:-} --volume volcano-pigen-work:/pi-gen/work:dev,exec,suid"
fi
# A checkout left from another branch would quietly build another Debian release.
if [ -d "$WORK/pi-gen/.git" ] && [ "$(cat "$WORK/pi-gen.ref" 2>/dev/null)" != "$PIGEN_REF" ]; then
  echo "$WORK/pi-gen was not checked out for '$PIGEN_REF'. Delete $WORK and run this again." >&2
  exit 1
fi
if [ ! -d "$WORK/pi-gen/.git" ]; then
  git clone --depth 1 --branch "$PIGEN_REF" https://github.com/RPi-Distro/pi-gen "$WORK/pi-gen"
  echo "$PIGEN_REF" >"$WORK/pi-gen.ref"
fi
PIGEN="$WORK/pi-gen"

# Our stage + a snapshot of the launcher source (tracked and untracked, minus ignored files).
rm -rf "$PIGEN/stage-volcano"
cp -R "$HERE/stage-volcano" "$PIGEN/stage-volcano"
SRC="$PIGEN/stage-volcano/01-volcano/files/volcano-src"
mkdir -p "$SRC"
git -C "$REPO" ls-files -z --cached --others --exclude-standard -- . ':(exclude)image' ':(exclude).github' \
  | tar -C "$REPO" --null -T - -cf - | tar -C "$SRC" -xf -
chmod +x "$PIGEN"/stage-volcano/prerun.sh "$PIGEN"/stage-volcano/01-volcano/*.sh

# Lite (stage0-2) is the base; only our stage exports an image.
touch "$PIGEN/stage2/SKIP_IMAGES" "$PIGEN/stage2/SKIP_NOOBS"

cat > "$PIGEN/config" <<EOF
IMG_NAME=volcano-os
# Debian 13. chiaki-ng's own build needs its newer C library; the launcher doesn't mind.
RELEASE=trixie
ENABLE_CLOUD_INIT=0
TARGET_HOSTNAME=volcano
LOCALE_DEFAULT=en_GB.UTF-8
KEYBOARD_KEYMAP=gb
KEYBOARD_LAYOUT="English (UK)"
TIMEZONE_DEFAULT=${TZONE}
WPA_COUNTRY=${COUNTRY}
FIRST_USER_NAME=volcano
# pi-gen wants a value here; the stage clears it again (the account ends up passwordless).
FIRST_USER_PASS=volcano
DISABLE_FIRST_BOOT_USER_RENAME=1
ENABLE_SSH=${SSH}
DEPLOY_COMPRESSION=xz
STAGE_LIST="stage0 stage1 stage2 stage-volcano"
EOF

echo ">> building with pi-gen ($PIGEN_REF); this takes a while (about 10 minutes on a recent computer, longer on an older one)"
( cd "$PIGEN" && ./build-docker.sh )

case "$DOCKER" in */podman-root) "$DOCKER" volume rm volcano-pigen-work >/dev/null || true ;; esac

IMG="$(ls -t "$PIGEN"/deploy/*volcano-os*.img.xz 2>/dev/null | head -n1 || true)"
[ -n "$IMG" ] || { echo "build finished but no image was found in $PIGEN/deploy" >&2; exit 1; }
cp "$IMG" "$OUT/"
echo
echo "Image:    $OUT/$(basename "$IMG")"
echo "Flash it: see image/README.md"
