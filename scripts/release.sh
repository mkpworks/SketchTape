#!/bin/bash
# SketchTape release packaging.
# Modes: development | unsigned | signed | notarized
set -euo pipefail
cd "$(dirname "$0")/.."
mode="${1:-}"
version="${2:-0.5.0}"
if [[ -z "$mode" ]]; then
  echo "Usage: $0 <development|unsigned|signed|notarized> [version]" >&2
  exit 1
fi

product="SketchTape"
publisher="TorusHead"
component="build/Tape_artefacts/Release/AU/${product}.component"
library="build/SketchTape Library.app"
release_dir="build/release"
pkg_name="${product}-${version}-macOS.pkg"
identifier="local.sketchaudio.sketchtape.pkg"

need() { command -v "$1" >/dev/null || { echo "Missing tool: $1" >&2; exit 1; }; }

build_targets() {
  ./scripts/build.sh
  [[ -d "$component" ]] || { echo "Missing $component" >&2; exit 1; }
  [[ -d "$library" ]] || { echo "Missing $library" >&2; exit 1; }
}

stage_payload() {
  local root="$1"
  rm -rf "$root"
  mkdir -p "$root/Library/Audio/Plug-Ins/Components" "$root/Applications"
  ditto "$component" "$root/Library/Audio/Plug-Ins/Components/${product}.component"
  ditto "$library" "$root/Applications/${product} Library.app"
}

sign_app() {
  local path="$1"
  local identity="${APPLE_APPLICATION_IDENTITY:-}"
  [[ -n "$identity" ]] || { echo "Set APPLE_APPLICATION_IDENTITY to a Developer ID Application identity." >&2; exit 1; }
  codesign --force --options runtime --timestamp --sign "$identity" "$path"
  codesign --verify --deep --strict "$path"
}

package_unsigned() {
  need pkgbuild
  need productbuild
  mkdir -p "$release_dir"
  local stage="$release_dir/payload"
  local scripts="$release_dir/scripts"
  stage_payload "$stage"
  mkdir -p "$scripts"
  cat >"$scripts/postinstall" <<'EOF'
#!/bin/bash
echo "SketchTape installed. Quit and reopen Logic Pro if it was running, then rescan Audio Units if needed."
exit 0
EOF
  chmod +x "$scripts/postinstall"
  pkgbuild --root "$stage" --scripts "$scripts" --identifier "$identifier" --version "$version" \
    --install-location / "$release_dir/${product}-component.pkg"
  productbuild --package "$release_dir/${product}-component.pkg" "$release_dir/$pkg_name"
  shasum -a 256 "$release_dir/$pkg_name" | tee "$release_dir/$pkg_name.sha256"
  cat >"$release_dir/NOT_FOR_PUBLIC_DISTRIBUTION.txt" <<EOF
This package is unsigned and is not suitable for public distribution.
Product: $product
Publisher: $publisher
Version: $version
EOF
  cat >"$release_dir/update-manifest.template.json" <<EOF
{
  "version": "$version",
  "minimumMacOS": "13.0",
  "releaseNotes": "Describe this release.",
  "downloadUrl": "https://example.com/${pkg_name}",
  "publicationDate": "$(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "sha256": "$(awk '{print $1}' "$release_dir/$pkg_name.sha256")"
}
EOF
  cat >"$release_dir/GUMROAD_CHECKLIST.txt" <<EOF
1. Upload $pkg_name to the Free listing.
2. Upload the same installer to the Pro listing.
3. Confirm Gumroad license keys for Pro.
4. Confirm the Pro product id in ~/Library/Application Support/Sketch Tape/license-config.json.
5. Test both listings as a customer.
EOF
  echo "Unsigned package: $release_dir/$pkg_name"
}

package_signed() {
  need productsign
  [[ -n "${APPLE_INSTALLER_IDENTITY:-}" ]] || { echo "Set APPLE_INSTALLER_IDENTITY." >&2; exit 1; }
  [[ -n "${APPLE_TEAM_ID:-}" ]] || { echo "Set APPLE_TEAM_ID." >&2; exit 1; }
  package_unsigned
  sign_app "$release_dir/payload/Library/Audio/Plug-Ins/Components/${product}.component"
  sign_app "$release_dir/payload/Applications/${product} Library.app"
  pkgbuild --root "$release_dir/payload" --scripts "$release_dir/scripts" --identifier "$identifier" \
    --version "$version" --install-location / "$release_dir/${product}-component.pkg"
  productbuild --package "$release_dir/${product}-component.pkg" "$release_dir/${product}-unsigned.pkg"
  productsign --sign "$APPLE_INSTALLER_IDENTITY" "$release_dir/${product}-unsigned.pkg" "$release_dir/$pkg_name"
  rm -f "$release_dir/NOT_FOR_PUBLIC_DISTRIBUTION.txt"
  echo "Signed package: $release_dir/$pkg_name"
}

notarize() {
  need xcrun
  [[ -n "${APPLE_TEAM_ID:-}" ]] || { echo "Set APPLE_TEAM_ID." >&2; exit 1; }
  package_signed
  echo "Submitting $release_dir/$pkg_name for notarization…"
  xcrun notarytool submit "$release_dir/$pkg_name" --team-id "$APPLE_TEAM_ID" --wait
  xcrun stapler staple "$release_dir/$pkg_name"
  xcrun stapler validate "$release_dir/$pkg_name"
  echo "Notarized package: $release_dir/$pkg_name"
}

case "$mode" in
  development)
    build_targets
    echo "Development build complete."
    ;;
  unsigned)
    build_targets
    package_unsigned
    ;;
  signed)
    build_targets
    package_signed
    ;;
  notarized)
    build_targets
    notarize
    ;;
  *)
    echo "Unknown mode: $mode" >&2
    exit 1
    ;;
esac
