#!/usr/bin/env bash
# Ownership-checked uninstaller for Mr. Vocal Studio Desktop Edition on macOS.
#
# Removes ONLY validated Mr. Vocal Studio bundles from canonical system locations:
#   - /Applications/Mr. Vocal Studio.app
#   - /Library/Audio/Plug-Ins/VST3/Mr. Vocal Studio.vst3
#   - /Library/Audio/Plug-Ins/Components/Mr. Vocal Studio.component
# and forgets their pkgutil receipts.
#
# Preserves all user data (presets, sessions, recordings, preferences) under:
#   ~/Library/Application Support/Danyel OZ/Mr. Vocal Studio
#
# Usage:
#   sudo bash packaging/vocal-studio/macos/uninstall.sh [--yes] [--dry-run] [--root <dir>]
set -euo pipefail

DRY_RUN=0
ASSUME_YES=0
TARGET_ROOT=""

say() { printf '[mvs-uninstall] %s\n' "$*"; }
warn() { printf '[mvs-uninstall] WARNING: %s\n' "$*" >&2; }
fail() { printf '[mvs-uninstall] ERROR: %s\n' "$*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
  case "$1" in
    --dry-run) DRY_RUN=1; shift ;;
    --yes|-y) ASSUME_YES=1; shift ;;
    --root) TARGET_ROOT="$2"; shift 2 ;;
    -h|--help)
      sed -n '2,16p' "$0"
      exit 0
      ;;
    *) fail "Unknown argument: $1" ;;
  esac
done

[[ "$(uname -s)" == "Darwin" ]] || fail "uninstall.sh is for macOS only."

# Trim trailing slash on custom root (empty string means system root /).
TARGET_ROOT="${TARGET_ROOT%/}"

APP_PATH="${TARGET_ROOT}/Applications/Mr. Vocal Studio.app"
VST3_PATH="${TARGET_ROOT}/Library/Audio/Plug-Ins/VST3/Mr. Vocal Studio.vst3"
AU_PATH="${TARGET_ROOT}/Library/Audio/Plug-Ins/Components/Mr. Vocal Studio.component"

RECEIPTS=(
  "com.danyeloz.mrvocalstudio.pkg.app"
  "com.danyeloz.mrvocalstudio.pkg.vst3"
  "com.danyeloz.mrvocalstudio.pkg.au"
)

if pgrep -x "Mr. Vocal Studio" >/dev/null 2>&1; then
  warn "Mr. Vocal Studio is currently running. Please quit it before uninstalling."
  if [[ "$ASSUME_YES" != "1" ]]; then
    fail "Aborting while Mr. Vocal Studio is running."
  fi
fi

validate_bundle_ownership() {
  local path="$1"
  local expected_suffix="$2"

  [[ -e "$path" ]] || return 1
  if [[ -L "$path" ]]; then
    warn "Refusing to remove symlink at $path"
    return 1
  fi
  [[ -d "$path" ]] || { warn "Refusing to remove non-bundle path: $path"; return 1; }

  local info_plist="$path/Contents/Info.plist"
  if [[ ! -f "$info_plist" ]]; then
    warn "Refusing to remove $path: missing Contents/Info.plist"
    return 1
  fi

  local bundle_id bundle_name
  bundle_id="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$info_plist" 2>/dev/null || true)"
  bundle_name="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleName' "$info_plist" 2>/dev/null || true)"

  if [[ "$bundle_id" == com.danyeloz.mrvocalstudio* || "$bundle_name" == "Mr. Vocal Studio" ]]; then
    case "$path" in
      *"$expected_suffix") return 0 ;;
      *) warn "Unexpected path $path"; return 1 ;;
    esac
  fi

  warn "Refusing to remove $path: ownership check failed (CFBundleIdentifier='${bundle_id}', CFBundleName='${bundle_name}')"
  return 1
}

remove_validated_bundle() {
  local path="$1"
  local expected_suffix="$2"

  if [[ ! -e "$path" ]]; then
    say "Not installed: $path"
    return 0
  fi

  if ! validate_bundle_ownership "$path" "$expected_suffix"; then
    return 0
  fi

  if [[ "$DRY_RUN" == "1" ]]; then
    say "[dry-run] Would remove: $path"
    return 0
  fi

  rm -rf -- "$path"
  say "Removed: $path"
}

if [[ "$ASSUME_YES" != "1" && "$DRY_RUN" != "1" ]]; then
  printf 'This will remove Mr. Vocal Studio app and plug-ins while preserving user data.\n'
  printf 'Continue? [y/N] '
  read -r reply
  case "$reply" in
    y|Y|yes|YES) ;;
    *) say "Cancelled."; exit 0 ;;
  esac
fi

if [[ "$DRY_RUN" != "1" && -z "$TARGET_ROOT" && "$EUID" -ne 0 ]]; then
  fail "Removing system-wide bundles and pkgutil receipts requires root privileges. Re-run with sudo."
fi

remove_validated_bundle "$APP_PATH" "/Applications/Mr. Vocal Studio.app"
remove_validated_bundle "$VST3_PATH" "/Library/Audio/Plug-Ins/VST3/Mr. Vocal Studio.vst3"
remove_validated_bundle "$AU_PATH" "/Library/Audio/Plug-Ins/Components/Mr. Vocal Studio.component"

VOLUME_ARG=()
if [[ -n "$TARGET_ROOT" ]]; then
  VOLUME_ARG=(--volume "$TARGET_ROOT")
fi

for receipt in "${RECEIPTS[@]}"; do
  if pkgutil ${VOLUME_ARG[@]+"${VOLUME_ARG[@]}"} --pkg-info "$receipt" >/dev/null 2>&1; then
    if [[ "$DRY_RUN" == "1" ]]; then
      say "[dry-run] Would forget receipt: $receipt"
    else
      pkgutil ${VOLUME_ARG[@]+"${VOLUME_ARG[@]}"} --forget "$receipt" >/dev/null
      say "Forgot receipt: $receipt"
    fi
  fi
done

say "Preserved user data (presets, sessions, recordings, preferences): ~/Library/Application Support/Danyel OZ/Mr. Vocal Studio"
