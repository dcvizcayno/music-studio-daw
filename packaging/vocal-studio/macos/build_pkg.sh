#!/usr/bin/env bash
# Build Mr. Vocal Studio Desktop Edition macOS Universal 2 selectable PKG installer.
#
# Verifies Universal 2 slices (arm64 + x86_64) and minos 11.0 on all 3 bundles,
# embeds LICENSE.txt and THIRD_PARTY_NOTICES.md inside each bundle, signs nested
# code inside-out, builds 3 non-relocatable component PKGs, and assembles a
# selectable distribution PKG via productbuild.
#
# Usage:
#   packaging/vocal-studio/macos/build_pkg.sh \
#     --app <path/to/Mr. Vocal Studio.app> \
#     --vst3 <path/to/Mr. Vocal Studio.vst3> \
#     --au <path/to/Mr. Vocal Studio.component> \
#     --version 0.1.0 \
#     --output-dir package
#
# Optional signing & notarization environment variables:
#   APPLE_SIGNING_IDENTITY    Developer ID Application identity
#   APPLE_INSTALLER_IDENTITY  Developer ID Installer identity
#   APPLE_KEYCHAIN_PATH       Path to temporary keychain containing signing certs
#   APPLE_ID                  Apple ID for notarytool
#   APPLE_TEAM_ID             Apple Team ID for notarytool
#   APPLE_APP_PASSWORD        App-specific password for notarytool
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="${MVS_REPO_ROOT:-$(cd "$SCRIPT_DIR/../../.." && pwd)}"

APP_SRC="${MVS_APP_BUNDLE:-}"
VST3_SRC="${MVS_VST3_BUNDLE:-}"
AU_SRC="${MVS_AU_BUNDLE:-}"
VERSION="${MVS_VERSION:-}"
OUTPUT_DIR="${MVS_OUTPUT_DIR:-$REPO_ROOT/package}"

say() { printf '[mvs-pkg] %s\n' "$*"; }
fail() { printf '[mvs-pkg] ERROR: %s\n' "$*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
  case "$1" in
    --app) APP_SRC="$2"; shift 2 ;;
    --vst3) VST3_SRC="$2"; shift 2 ;;
    --au) AU_SRC="$2"; shift 2 ;;
    --version) VERSION="$2"; shift 2 ;;
    --output-dir) OUTPUT_DIR="$2"; shift 2 ;;
    --repo-root) REPO_ROOT="$2"; shift 2 ;;
    -h|--help)
      sed -n '2,25p' "$0"
      exit 0
      ;;
    *) fail "Unknown argument: $1" ;;
  esac
done

[[ "$(uname -s)" == "Darwin" ]] || fail "build_pkg.sh must run on macOS."

for tool in lipo vtool plutil codesign pkgbuild productbuild shasum; do
  command -v "$tool" >/dev/null 2>&1 || fail "Required tool missing: $tool"
done

if [[ -z "$VERSION" ]]; then
  VERSION="$(sed -nE 's/^set\(MVS_DESKTOP_VERSION "([0-9]+\.[0-9]+\.[0-9]+)".*/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -n 1)"
  [[ -n "$VERSION" ]] || VERSION="1.0.0"
fi

[[ -d "$APP_SRC" ]] || fail "App bundle not found: ${APP_SRC:-<unset>}"
[[ -d "$VST3_SRC" ]] || fail "VST3 bundle not found: ${VST3_SRC:-<unset>}"
[[ -d "$AU_SRC" ]] || fail "AU bundle not found: ${AU_SRC:-<unset>}"

LICENSE_SRC="$REPO_ROOT/LICENSE"
NOTICES_SRC="$REPO_ROOT/THIRD_PARTY_NOTICES.md"
ENTITLEMENTS_APP="$SCRIPT_DIR/entitlements_app.plist"
ENTITLEMENTS_PLUGIN="$SCRIPT_DIR/entitlements_plugin.plist"
DIST_XML="$SCRIPT_DIR/distribution.xml"
RESOURCES_DIR="$SCRIPT_DIR/resources"

[[ -s "$LICENSE_SRC" ]] || fail "LICENSE file not found at $LICENSE_SRC"
[[ -s "$NOTICES_SRC" ]] || fail "THIRD_PARTY_NOTICES.md not found at $NOTICES_SRC"
[[ -f "$ENTITLEMENTS_APP" ]] || fail "Missing $ENTITLEMENTS_APP"
[[ -f "$ENTITLEMENTS_PLUGIN" ]] || fail "Missing $ENTITLEMENTS_PLUGIN"
[[ -f "$DIST_XML" ]] || fail "Missing $DIST_XML"

plutil -lint "$ENTITLEMENTS_APP"
plutil -lint "$ENTITLEMENTS_PLUGIN"

verify_universal_and_minos() {
  local bundle="$1"
  local label="$2"
  local info_plist="$bundle/Contents/Info.plist"
  [[ -f "$info_plist" ]] || fail "$label missing Info.plist: $info_plist"
  plutil -lint "$info_plist"

  local exec_name
  exec_name="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$info_plist")"
  [[ -n "$exec_name" ]] || fail "$label Info.plist missing CFBundleExecutable"
  local bin="$bundle/Contents/MacOS/$exec_name"
  [[ -f "$bin" ]] || fail "$label binary not found: $bin"

  local lipo_out
  lipo_out="$(lipo -info "$bin")"
  say "$label lipo: $lipo_out"
  grep -q 'arm64' <<<"$lipo_out" || fail "$label binary missing arm64 slice"
  grep -q 'x86_64' <<<"$lipo_out" || fail "$label binary missing x86_64 slice"

  local vtool_out
  vtool_out="$(vtool -show-build "$bin")"
  local minos_count=0
  local minos_val
  while IFS= read -r minos_val; do
    [[ -z "$minos_val" ]] && continue
    minos_count=$((minos_count + 1))
    if [[ "$minos_val" != "11.0" ]]; then
      fail "$label binary has minos $minos_val (expected 11.0)"
    fi
  done < <(awk '/minos/ {print $2}' <<<"$vtool_out")

  if [[ "$minos_count" -lt 2 ]]; then
    fail "$label binary expected minos 11.0 on both slices, found $minos_count minos entries"
  fi
  say "$label verified: Universal 2 (arm64 + x86_64), minos 11.0"
}

verify_universal_and_minos "$APP_SRC" "Standalone App"
verify_universal_and_minos "$VST3_SRC" "VST3 Plug-in"
verify_universal_and_minos "$AU_SRC" "AU Plug-in"

WORK_DIR="$(mktemp -d "${RUNNER_TEMP:-/tmp}/mvs-pkg.XXXXXX")"
cleanup() {
  rm -rf "$WORK_DIR" || true
}
trap cleanup EXIT

STAGE_APP_ROOT="$WORK_DIR/root-app"
STAGE_VST3_ROOT="$WORK_DIR/root-vst3"
STAGE_AU_ROOT="$WORK_DIR/root-au"
STAGE_RESOURCES="$WORK_DIR/resources"
COMP_PKG_DIR="$WORK_DIR/components"
mkdir -p "$STAGE_APP_ROOT" "$STAGE_VST3_ROOT" "$STAGE_AU_ROOT" "$STAGE_RESOURCES" "$COMP_PKG_DIR" "$OUTPUT_DIR"

STAGED_APP="$STAGE_APP_ROOT/Mr. Vocal Studio.app"
STAGED_VST3="$STAGE_VST3_ROOT/Mr. Vocal Studio.vst3"
STAGED_AU="$STAGE_AU_ROOT/Mr. Vocal Studio.component"

ditto "$APP_SRC" "$STAGED_APP"
ditto "$VST3_SRC" "$STAGED_VST3"
ditto "$AU_SRC" "$STAGED_AU"

embed_licences() {
  local bundle="$1"
  local lic_dir="$bundle/Contents/Resources/Licences"
  mkdir -p "$lic_dir"
  cp -f "$LICENSE_SRC" "$lic_dir/LICENSE.txt"
  cp -f "$NOTICES_SRC" "$lic_dir/THIRD_PARTY_NOTICES.md"
  test -s "$lic_dir/LICENSE.txt" || fail "Failed to copy LICENSE.txt into $bundle"
  test -s "$lic_dir/THIRD_PARTY_NOTICES.md" || fail "Failed to copy THIRD_PARTY_NOTICES.md into $bundle"
}

embed_licences "$STAGED_APP"
embed_licences "$STAGED_VST3"
embed_licences "$STAGED_AU"

KEYCHAIN_ARGS=()
if [[ -n "${APPLE_KEYCHAIN_PATH:-}" ]]; then
  KEYCHAIN_ARGS=(--keychain "$APPLE_KEYCHAIN_PATH")
fi

IS_SIGNED_CODE=0
if [[ -n "${APPLE_SIGNING_IDENTITY:-}" ]]; then
  IS_SIGNED_CODE=1
  say "Signing bundles inside-out with Developer ID Application identity."
else
  say "WARNING: UNSIGNED_QA build - APPLE_SIGNING_IDENTITY not set; using ad-hoc codesign fallback."
fi

sign_bundle_inside_out() {
  local bundle="$1"
  local entitlements="$2"

  # Sign nested Mach-O libraries/plugins/frameworks from deepest path outward first.
  local nested_items=()
  while IFS= read -r item; do
    [[ -n "$item" ]] && nested_items+=("$item")
  done < <(
    find "$bundle/Contents" \
      \( -name '*.dylib' -o -name '*.so' -o -name '*.framework' -o -name '*.xpc' -o -name '*.appex' \) \
      -print 2>/dev/null | awk '{print length, $0}' | sort -rn | cut -d' ' -f2-
  )

  if [[ "$IS_SIGNED_CODE" == "1" ]]; then
    if [[ ${#nested_items[@]} -gt 0 ]]; then
      for nested in "${nested_items[@]}"; do
        codesign --force --options runtime --timestamp \
          ${KEYCHAIN_ARGS[@]+"${KEYCHAIN_ARGS[@]}"} \
          --sign "$APPLE_SIGNING_IDENTITY" "$nested"
      done
    fi
    codesign --force --options runtime --timestamp \
      --entitlements "$entitlements" \
      ${KEYCHAIN_ARGS[@]+"${KEYCHAIN_ARGS[@]}"} \
      --sign "$APPLE_SIGNING_IDENTITY" "$bundle"
  else
    if [[ ${#nested_items[@]} -gt 0 ]]; then
      for nested in "${nested_items[@]}"; do
        codesign --force --sign - "$nested"
      done
    fi
    codesign --force --sign - "$bundle"
  fi

  codesign --verify --deep --strict --verbose=2 "$bundle"
}

sign_bundle_inside_out "$STAGED_APP" "$ENTITLEMENTS_APP"
sign_bundle_inside_out "$STAGED_VST3" "$ENTITLEMENTS_PLUGIN"
sign_bundle_inside_out "$STAGED_AU" "$ENTITLEMENTS_PLUGIN"

build_component_pkg() {
  local root_dir="$1"
  local identifier="$2"
  local install_loc="$3"
  local out_pkg="$4"
  local comp_plist="$WORK_DIR/${identifier}.plist"

  pkgbuild --analyze --root "$root_dir" "$comp_plist"
  # Ensure BundleIsRelocatable=false so macOS Installer always installs to canonical path.
  plutil -replace 0.BundleIsRelocatable -bool false "$comp_plist"
  plutil -lint "$comp_plist"

  pkgbuild \
    --root "$root_dir" \
    --component-plist "$comp_plist" \
    --identifier "$identifier" \
    --version "$VERSION" \
    --install-location "$install_loc" \
    "$out_pkg"
}

build_component_pkg "$STAGE_APP_ROOT" "com.danyeloz.mrvocalstudio.pkg.app" "/Applications" "$COMP_PKG_DIR/MrVocalStudio-App.pkg"
build_component_pkg "$STAGE_VST3_ROOT" "com.danyeloz.mrvocalstudio.pkg.vst3" "/Library/Audio/Plug-Ins/VST3" "$COMP_PKG_DIR/MrVocalStudio-VST3.pkg"
build_component_pkg "$STAGE_AU_ROOT" "com.danyeloz.mrvocalstudio.pkg.au" "/Library/Audio/Plug-Ins/Components" "$COMP_PKG_DIR/MrVocalStudio-AU.pkg"

# Prepare installer resources and version-stamped distribution XML.
cp -R "$RESOURCES_DIR/"* "$STAGE_RESOURCES/"
cp -f "$LICENSE_SRC" "$STAGE_RESOURCES/LICENSE.txt"

STAMPED_DIST_XML="$WORK_DIR/distribution.xml"
sed -E "/<pkg-ref /s/version=\"[^\"]+\"/version=\"$VERSION\"/g" "$DIST_XML" > "$STAMPED_DIST_XML"
if command -v xmllint >/dev/null 2>&1; then
  xmllint --noout "$STAMPED_DIST_XML"
fi

UNSIGNED_PKG="$WORK_DIR/MrVocalStudio-Desktop-${VERSION}-macOS-Universal2-unsigned.pkg"
productbuild \
  --distribution "$STAMPED_DIST_XML" \
  --package-path "$COMP_PKG_DIR" \
  --resources "$STAGE_RESOURCES" \
  "$UNSIGNED_PKG"

IS_SIGNED_PKG=0
if [[ "$IS_SIGNED_CODE" == "1" && -n "${APPLE_INSTALLER_IDENTITY:-}" ]]; then
  IS_SIGNED_PKG=1
  FINAL_PKG="$OUTPUT_DIR/MrVocalStudio-Desktop-${VERSION}-macOS-Universal2.pkg"
  say "Signing distribution PKG with Developer ID Installer identity."
  productsign \
    ${KEYCHAIN_ARGS[@]+"${KEYCHAIN_ARGS[@]}"} \
    --sign "$APPLE_INSTALLER_IDENTITY" \
    "$UNSIGNED_PKG" \
    "$FINAL_PKG"
  pkgutil --check-signature "$FINAL_PKG"

  if [[ -n "${APPLE_ID:-}" && -n "${APPLE_TEAM_ID:-}" && -n "${APPLE_APP_PASSWORD:-}" ]]; then
    say "Submitting $FINAL_PKG to Apple notary service..."
    xcrun notarytool submit "$FINAL_PKG" \
      --apple-id "$APPLE_ID" \
      --team-id "$APPLE_TEAM_ID" \
      --password "$APPLE_APP_PASSWORD" \
      --wait
    xcrun stapler staple "$FINAL_PKG"
    xcrun stapler validate "$FINAL_PKG"
    spctl -a -vv -t install "$FINAL_PKG"
  else
    say "WARNING: Notarization skipped because APPLE_ID, APPLE_TEAM_ID, or APPLE_APP_PASSWORD is not set."
  fi
else
  FINAL_PKG="$OUTPUT_DIR/MrVocalStudio-Desktop-${VERSION}-macOS-Universal2-UNSIGNED_QA.pkg"
  cp -f "$UNSIGNED_PKG" "$FINAL_PKG"
  say "WARNING: UNSIGNED_QA PKG produced (Developer ID Installer signing not configured): $FINAL_PKG"
fi

# Sanity-verify PKG archive structure.
pkgutil --expand "$FINAL_PKG" "$WORK_DIR/expanded-check"
test -f "$WORK_DIR/expanded-check/Distribution" || fail "Expanded PKG missing Distribution"

(
  cd "$OUTPUT_DIR"
  pkg_name="$(basename "$FINAL_PKG")"
  shasum -a 256 "$pkg_name" > "${pkg_name}.sha256"
)

say "Built PKG: $FINAL_PKG"
say "Signed status: $([[ "$IS_SIGNED_PKG" == "1" ]] && echo "signed" || echo "UNSIGNED_QA")"
