#!/usr/bin/env bash
# Build Music Studio on this Mac and install it in Applications, in one command (ADR-0071).
#
# What it does:
#   1. Updates this copy of the repository to the newest main (skipped with --no-pull).
#   2. Builds incrementally in build-local/: only files that changed since the last run are
#      compiled again, and ccache (if installed) reuses earlier results across branches.
#   3. Ad-hoc signs the app, checks the signature and installs it. An app built on your own
#      Mac never carries the quarantine flag, so it opens without "Open Anyway".
#
# Use (from anywhere):
#   bash tools/build/build-macos.sh            update, build, install, open
#   bash tools/build/build-macos.sh --test     also build and run the test suite first
#   bash tools/build/build-macos.sh --no-pull  build the files exactly as they are now
#   bash tools/build/build-macos.sh --lto      release-grade link-time optimisation (slower)
#   bash tools/build/build-macos.sh --clean    delete build-local/ and start fresh
#
# Settings (environment variables, optional):
#   MS_INSTALL_DIR  where the app goes (default /Applications, else ~/Applications)
#   MS_NO_OPEN=1    do not launch the app afterwards
#
# First time: install the tools in docs/BUILDING.md (Xcode Command Line Tools, CMake, Ninja).
set -euo pipefail

APP_NAME="Music Studio.app"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build="$root/build-local"

say() { printf '%s\n' "$*"; }
fail() { printf 'Music Studio build: %s\n' "$*" >&2; exit 1; }

pull=1 tests=0 lto=OFF clean=0
for arg in "$@"; do
  case "$arg" in
    --no-pull) pull=0 ;;
    --test) tests=1 ;;
    --lto) lto=ON ;;
    --clean) clean=1 ;;
    -h|--help) sed -n '2,22p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) fail "unknown option $arg (try --help)" ;;
  esac
done

[[ "$(uname -s)" == "Darwin" ]] || fail "this script is for macOS."
xcode-select -p >/dev/null 2>&1 || fail "the Xcode Command Line Tools are missing. Run: xcode-select --install"
for tool in git cmake ninja codesign ditto; do
  command -v "$tool" >/dev/null 2>&1 || fail "$tool is missing. See docs/BUILDING.md (brew install cmake ninja)."
done

started=$(date +%s)

# 1. Newest main. Refuses to touch uncommitted changes rather than guess what to do with them.
if [[ "$pull" == "1" ]]; then
  cd "$root"
  [[ -z "$(git status --porcelain --untracked-files=no)" ]] \
    || fail "this copy has uncommitted changes. Commit or stash them, or run with --no-pull."
  say "Updating to the newest main"
  git fetch --quiet origin main || fail "could not reach GitHub. Run with --no-pull to build offline."
  if [[ "$(git rev-parse --abbrev-ref HEAD)" != "main" ]]; then
    git checkout --quiet main || fail "could not switch to main."
  fi
  git merge --quiet --ff-only origin/main \
    || fail "local main has commits that are not on GitHub. Resolve that, or run with --no-pull."
fi
commit="$(git -C "$root" rev-parse --short=7 HEAD)"
say "Building commit $commit"

# 2. Configure (once; later runs only refresh settings) and build.
[[ "$clean" == "1" ]] && rm -rf "$build"
launcher=()
if command -v ccache >/dev/null 2>&1; then
  launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
else
  say "Tip: brew install ccache makes rebuilds after switching branches much faster."
fi
test_flag=OFF
[[ "$tests" == "1" ]] && test_flag=ON
cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DMS_LTO="$lto" -DMS_BUILD_TESTS="$test_flag" -DMS_BUILD_ID="$commit" ${launcher[@]+"${launcher[@]}"} \
  || fail "configure failed. Run again with --clean; if it still fails, see docs/BUILDING.md."

if [[ "$tests" == "1" ]]; then
  cmake --build "$build" || fail "build failed."
  ctest --test-dir "$build" --output-on-failure --parallel "$(sysctl -n hw.ncpu)" \
    || fail "tests failed. Nothing was installed."
else
  cmake --build "$build" --target MusicStudio || fail "build failed."
fi

src="$build/src/app/MusicStudio_artefacts/Release/$APP_NAME"
[[ -d "$src" ]] || fail "the build did not produce $APP_NAME."
codesign --force --deep -s - "$src" >/dev/null 2>&1 || fail "ad-hoc signing failed."
codesign --verify --deep --strict "$src" 2>/dev/null || fail "the signature does not verify. Nothing was installed."

# 3. Install: same steps as packaging/macos/install.sh (quit, stage, verify, swap).
dest_dir="${MS_INSTALL_DIR:-}"
if [[ -z "$dest_dir" ]]; then
  if [[ -w /Applications ]]; then dest_dir="/Applications"; else dest_dir="$HOME/Applications"; fi
fi
mkdir -p "$dest_dir"
dest="$dest_dir/$APP_NAME"

if pgrep -x "Music Studio" >/dev/null 2>&1; then
  say "Quitting the running Music Studio"
  osascript -e 'tell application "Music Studio" to quit' >/dev/null 2>&1 || true
  for _ in 1 2 3 4 5 6 7 8 9 10; do
    pgrep -x "Music Studio" >/dev/null 2>&1 || break
    sleep 1
  done
  pgrep -x "Music Studio" >/dev/null 2>&1 && fail "Music Studio is still open. Quit it and run this again."
fi

staged="$dest_dir/.Music Studio.installing.app"
rm -rf "$staged"
ditto "$src" "$staged"
xattr -dr com.apple.quarantine "$staged" 2>/dev/null || true
codesign --verify --deep --strict "$staged" 2>/dev/null || { rm -rf "$staged"; fail "the copied app does not verify. Nothing was changed."; }
rm -rf "$dest"
mv "$staged" "$dest"

version_file="$(mktemp -t musicstudio-version)"
"$dest/Contents/MacOS/Music Studio" --version "$version_file" >/dev/null 2>&1 || true
version="$(head -n 1 "$version_file" 2>/dev/null || true)"
rm -f "$version_file"
say "Installed: $dest${version:+ ($version)} in $(( $(date +%s) - started )) s"

if [[ "${MS_NO_OPEN:-0}" != "1" ]]; then
  open "$dest"
fi
