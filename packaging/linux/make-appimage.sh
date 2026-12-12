#!/usr/bin/env bash
# Builds MusicStudio-Linux-x86_64.AppImage from a release build (ADR-0052).
# Usage: packaging/linux/make-appimage.sh <release folder> <output folder> <appimagetool>
# The release folder holds "Music Studio", Sounds/ and Licences/.
set -euo pipefail
src="$1"; out="$2"; tool="$3"
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
app="$work/MusicStudio.AppDir"

mkdir -p "$app/usr/lib/music-studio" "$app/usr/share/applications" "$app/usr/share/icons/hicolor/256x256/apps"
cp "$src/Music Studio" "$app/usr/lib/music-studio/"
cp -R "$src/Sounds" "$app/usr/lib/music-studio/"
test -s "$app/usr/lib/music-studio/Sounds/GeneralUser-GS.sf2"
cp -R "$src/Licences" "$app/usr/lib/music-studio/"
test -s "$app/usr/lib/music-studio/Licences/LICENSE.txt"
cp "$here/AppRun" "$app/AppRun"
chmod +x "$app/AppRun"
cp "$here/music-studio.desktop" "$app/"
cp "$here/music-studio.desktop" "$app/usr/share/applications/"
cp "$root/resources/icon/MusicStudio-256.png" "$app/music-studio.png"
cp "$app/music-studio.png" "$app/usr/share/icons/hicolor/256x256/apps/"
ln -s music-studio.png "$app/.DirIcon"

mkdir -p "$out"
# Extract-and-run: build machines (CI, containers) usually have no FUSE.
# MS_APPIMAGE_RUNTIME (optional): a pinned runtime file, so appimagetool does not download one.
runtime_args=()
if [[ -n "${MS_APPIMAGE_RUNTIME:-}" ]]; then
  test -s "$MS_APPIMAGE_RUNTIME"
  runtime_args=(--runtime-file "$MS_APPIMAGE_RUNTIME")
fi
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$tool" --no-appstream "${runtime_args[@]}" "$app" "$out/MusicStudio-Linux-x86_64.AppImage"
chmod +x "$out/MusicStudio-Linux-x86_64.AppImage"
