#!/usr/bin/env bash
# Install or update Music Studio on a Mac without the "Open Anyway" step (ADR-0067).
#
# Why this works: macOS only checks an app with Gatekeeper when the file carries the
# com.apple.quarantine flag, which web browsers add to every download. The build is
# ad-hoc signed, not notarised (Apple charges for that), so a flagged copy is refused
# until you press Open Anyway, and every new build is a new app to macOS. curl does not
# add the flag, and this script clears it, so the copy in Applications opens directly.
# It is the same reason an app you build on your own Mac never asks.
#
# Use:
#   curl -fsSL https://raw.githubusercontent.com/dcvizcayno/music-studio-daw/main/packaging/macos/install.sh | bash
#     downloads the newest main build from the "latest-build" release and installs it.
#   bash install.sh ~/Downloads/MusicStudio-macOS.dmg
#     installs a disk image you already downloaded (for example from an Actions run).
#
# Settings (environment variables, optional):
#   MS_INSTALL_DIR  where the app goes (default /Applications, else ~/Applications)
#   MS_NO_OPEN=1    do not launch the app afterwards
set -euo pipefail

REPO="dcvizcayno/music-studio-daw"
TAG="latest-build"
DMG_NAME="MusicStudio-macOS.dmg"
APP_NAME="Music Studio.app"

say() { printf '%s\n' "$*"; }
fail() { printf 'Music Studio install: %s\n' "$*" >&2; exit 1; }

[[ "$(uname -s)" == "Darwin" ]] || fail "this installer is for macOS."
for tool in hdiutil ditto xattr codesign; do
  command -v "$tool" >/dev/null 2>&1 || fail "$tool is missing."
done

work="$(mktemp -d -t musicstudio)"
mnt="$work/mount"
attached=0
# Detach first and never delete into a mounted image. Cleanup must not change the result.
cleanup() {
  if [[ "$attached" == "1" ]]; then
    hdiutil detach "$mnt" -quiet 2>/dev/null || hdiutil detach "$mnt" -force -quiet 2>/dev/null || true
  fi
  if [[ "$attached" == "1" ]] && mount | grep -qF "$(basename "$work")/mount"; then
    printf 'Music Studio install: could not detach %s, left in place\n' "$mnt" >&2
  else
    rm -rf "$work" 2>/dev/null || true
  fi
}
trap cleanup EXIT

if [[ $# -ge 1 ]]; then
  dmg="$1"
  [[ -f "$dmg" ]] || fail "no disk image at $dmg"
  say "Installing from $dmg"
else
  command -v curl >/dev/null 2>&1 || fail "curl is missing."
  base="https://github.com/$REPO/releases/download/$TAG"
  dmg="$work/$DMG_NAME"
  say "Downloading the newest build"
  curl -fL --retry 3 --progress-bar -o "$dmg" "$base/$DMG_NAME" \
    || fail "download failed. Check your connection, or pass a downloaded .dmg instead."
  curl -fsSL --retry 3 -o "$work/$DMG_NAME.sha256" "$base/$DMG_NAME.sha256" \
    || fail "could not download the checksum."
  want="$(awk '{print $1; exit}' "$work/$DMG_NAME.sha256")"
  have="$(shasum -a 256 "$dmg" | awk '{print $1}')"
  [[ -n "$want" && "$want" == "$have" ]] || fail "checksum mismatch, the download is damaged. Nothing was installed."
  say "Checksum OK"
fi

mkdir -p "$mnt"
hdiutil attach "$dmg" -nobrowse -readonly -noautoopen -mountpoint "$mnt" -quiet \
  || fail "could not open the disk image."
attached=1
src="$mnt/$APP_NAME"
[[ -d "$src" ]] || fail "the disk image has no $APP_NAME."
codesign --verify --deep --strict "$src" 2>/dev/null || fail "the app's signature does not verify. Nothing was installed."

dest_dir="${MS_INSTALL_DIR:-}"
if [[ -z "$dest_dir" ]]; then
  if [[ -w /Applications ]]; then dest_dir="/Applications"; else dest_dir="$HOME/Applications"; fi
fi
mkdir -p "$dest_dir"
dest="$dest_dir/$APP_NAME"

# Quit a running copy so its files can be replaced. Songs autosave and crash recovery
# keeps unsaved work, but say so instead of doing it silently.
if pgrep -x "Music Studio" >/dev/null 2>&1; then
  say "Quitting the running Music Studio"
  osascript -e 'tell application "Music Studio" to quit' >/dev/null 2>&1 || true
  for _ in 1 2 3 4 5 6 7 8 9 10; do
    pgrep -x "Music Studio" >/dev/null 2>&1 || break
    sleep 1
  done
  pgrep -x "Music Studio" >/dev/null 2>&1 && fail "Music Studio is still open. Quit it and run this again."
fi

# Copy to a temporary name first, so a failed copy never leaves you without an app.
staged="$dest_dir/.Music Studio.installing.app"
rm -rf "$staged"
ditto "$src" "$staged"
xattr -dr com.apple.quarantine "$staged" 2>/dev/null || true
codesign --verify --deep --strict "$staged" 2>/dev/null || { rm -rf "$staged"; fail "the copied app does not verify. Nothing was changed."; }
rm -rf "$dest"
mv "$staged" "$dest"

version="$("$dest/Contents/MacOS/Music Studio" --version 2>/dev/null | head -n 1 || true)"
say "Installed: $dest${version:+ ($version)}"

if [[ "${MS_NO_OPEN:-0}" != "1" ]]; then
  open "$dest"
fi
