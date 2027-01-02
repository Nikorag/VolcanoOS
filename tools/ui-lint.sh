#!/usr/bin/env bash
# Layout check. Renders every demo screen (and a number of interaction states) with
# --ui-lint and fails if a label doesn't fit its button, text runs off the screen or over
# other text, or nothing was drawn at all.
#
#   tools/ui-lint.sh [path/to/ZontoVolcano]
#   SHOTS=dir tools/ui-lint.sh    keep the pictures
#   JOBS=n    tools/ui-lint.sh    how many to render at once (default: 10)
set -uo pipefail

BIN="${1:-$(dirname "$0")/../build/ZontoVolcano}"
[ -x "$BIN" ] || { echo "binary not found: $BIN (build first: cmake --build build)" >&2; exit 2; }
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
OUT="${SHOTS:-$TMP/shots}"
mkdir -p "$OUT" "$TMP/fail"

# name | extra args
CASES=(
  "home|"
  "home-game-menu|--press x"
  "home-control-centre|--press start"
  "home-right|--press right,right,right"
  "apps|--screen apps"
  "apps-end|--screen apps --press right,right,right,down,down"
  "home-library|--press down,down"
  "saver|--screen saver"
  "signin|--screen signin"
  "signin-code|--screen signin-phone"
  "wifi|--screen wifi"
  "wifi-other|--screen wifi --press down,down,down,down,down,down,down"
  "wifi-menu|--screen wifi --press a"
  "bluetooth|--screen bluetooth"
  "bluetooth-menu|--screen bluetooth --press a"
  "sound|--screen sound"
  "display|--screen display"
  "display-end|--screen display --press down,down,down,down,down,down,down,down"
  "storage|--screen storage"
  "storage-menu|--screen storage --press a"
  "controllers|--screen controllers"
  "controllers-test|--screen controllers --press pad:plug,a,pad:+a,pad:righttrigger=1,pad:leftx=-0.8"
  "about|--screen about"
  "about-update|--screen about-update"
  "about-install|--screen about-update --press a"
  "about-ready|--screen about-ready"
  "about-flash|--screen about-flash"
  "low-power|--screen low-power"
  "low-power-about|--screen low-power-about"
  "low-power-game|--screen low-power-game"
  "game|--screen game"
  "game-achievements|--screen game-achievements"
  "game-boards|--screen game-boards"
  "game-notes|--screen game-notes"
  "game-servers|--screen game-servers"
  "store|--screen store"
  "product|--screen product"
  "product-buy|--screen product-buy"
  "inbox|--screen inbox"
  "downloads|--screen downloads"
  "panel|--screen panel"
  "achievements|--screen achievements"
  "social|--screen social"
  "social-menu|--screen social --press a"
  "profile|--screen profile"
  "jellyfin|--screen jellyfin"
  "jellyfin-grid|--screen jellyfin-grid"
  "jellyfin-detail|--screen jellyfin-detail"
  "jellyfin-users|--screen jellyfin-users"
  "jellyfin-movie|--screen jellyfin-movie"
  "jellyfin-setup|--screen jellyfin-setup"
  "jellyfin-code|--screen jellyfin-code"
  "jellyfin-password|--screen jellyfin-password"
  "chiaki|--screen chiaki"
  "chiaki-problem|--screen chiaki-problem"
  "chiaki-tile|--screen chiaki-tile"
  "chiaki-menu|--screen chiaki-menu"
  "chiaki-installing|--screen chiaki-tile --press a"
  "chiaki-installed|--screen chiaki-tile --press a,wait:4.2,x"
  "chiaki-panel|--screen chiaki-panel"
  "orbit|--screen orbit"
  "orbit-problem|--screen orbit-problem"
  "orbit-menu|--screen orbit-menu"
  "orbit-panel|--screen orbit-panel"
  "romm|--screen romm"
  "romm-setup|--screen romm-setup"
  "romm-error|--screen romm-error"
  "romm-problem|--screen romm-problem"
  "romm-tile|--screen romm-tile"
  "romm-menu|--screen romm-menu"
  "romm-panel|--screen romm-panel"
  "genki|--screen genki"
  "genki-problem|--screen genki-problem"
  "genki-menu|--screen genki-menu"
  "genki-panel|--screen genki-panel"
  "netflix|--screen netflix"
  "netflix-problem|--screen netflix-problem"
  "netflix-installing|--screen netflix-tile --press a"
  "netflix-panel|--screen netflix-panel"
  "prime-video|--screen prime-video"
  "disney-plus|--screen disney-plus"
)

# 16:9 (TV) and 16:10 (Steam Deck): narrower screens are where layouts collide.
SIZES=(1920x1080 1280x800)

one() {
  local size="$1" name="${2%%|*}" args="${2#*|}" id out code
  id="$name-$size"
  # shellcheck disable=SC2086
  out="$(VOS_DATA_DIR="$TMP/data-$id" "$BIN" --demo --windowed --size "$size" --ui-lint $args --shot "$OUT/$id.png" --shot-frame 130 2>&1)"
  code=$?
  if [ $code -eq 0 ]; then
    printf '  ok    %s\n' "$id"
  else
    : >"$TMP/fail/$id"
    printf '  FAIL  %s (exit %s)\n%s\n' "$id" "$code" "$(printf '%s\n' "$out" | grep -E 'UI LINT|blank|failed' | sort -u | sed 's/^/          /')"
  fi
}

n=0
for size in "${SIZES[@]}"; do
  for c in "${CASES[@]}"; do
    one "$size" "$c" &
    n=$((n + 1))
    [ $((n % ${JOBS:-10})) -eq 0 ] && wait
  done
done
wait
failed=$(find "$TMP/fail" -type f | wc -l | tr -d ' ')
echo "$n checked, $failed failed"
[ "$failed" -eq 0 ]
