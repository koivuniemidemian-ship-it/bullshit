#!/usr/bin/env bash
# Wraps the compiled VST3 + AU into dist/OFFSET-808-Installer.pkg.
# Run from the offset-808 folder after building:  bash packaging/build_pkg.sh 1.0.0
set -euo pipefail

VERSION="${1:-1.0.0}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
ART="$ROOT/build/Offset808_artefacts/Release"
WORK="$ROOT/build/pkg"
OUT="$ROOT/dist"
ID="com.dampaudio.offset808"

VST3="$(find "$ART" -maxdepth 2 -name '*.vst3' -type d | head -n1)"
AU="$(find "$ART" -maxdepth 2 -name '*.component' -type d | head -n1)"
[[ -d "$VST3" ]] || { echo "VST3 bundle not found in $ART"; exit 1; }
[[ -d "$AU"   ]] || { echo "AU bundle not found in $ART"; exit 1; }

# ad-hoc signature: required for Apple Silicon hosts to load the plugin
codesign --force --deep --sign - "$VST3"
codesign --force --deep --sign - "$AU"

rm -rf "$WORK"
mkdir -p "$WORK/vst3root" "$WORK/auroot" "$WORK/scripts" "$WORK/parts" "$OUT"
ditto "$VST3" "$WORK/vst3root/$(basename "$VST3")"
ditto "$AU"   "$WORK/auroot/$(basename "$AU")"

cat > "$WORK/scripts/postinstall" <<'EOS'
#!/bin/sh
# make Logic / GarageBand notice the new Audio Unit straight away
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true
exit 0
EOS
chmod +x "$WORK/scripts/postinstall"

# stop Installer from "relocating" the plugin into some other copy on the disk
plist_args() {
  local kind="$1"
  pkgbuild --analyze --root "$WORK/${kind}root" "$WORK/$kind.plist" >/dev/null
  if /usr/libexec/PlistBuddy -c "Print :0" "$WORK/$kind.plist" >/dev/null 2>&1; then
    plutil -replace 0.BundleIsRelocatable -bool NO "$WORK/$kind.plist"
    echo "--component-plist"
    echo "$WORK/$kind.plist"
  fi
}
VST3_CP=(); while IFS= read -r l; do VST3_CP+=("$l"); done < <(plist_args vst3)
AU_CP=();   while IFS= read -r l; do AU_CP+=("$l");   done < <(plist_args au)

pkgbuild --root "$WORK/vst3root" ${VST3_CP[@]+"${VST3_CP[@]}"} \
  --identifier "$ID.vst3" --version "$VERSION" \
  --install-location "/Library/Audio/Plug-Ins/VST3" "$WORK/parts/OFFSET808-VST3.pkg"

pkgbuild --root "$WORK/auroot" ${AU_CP[@]+"${AU_CP[@]}"} --scripts "$WORK/scripts" \
  --identifier "$ID.au" --version "$VERSION" \
  --install-location "/Library/Audio/Plug-Ins/Components" "$WORK/parts/OFFSET808-AU.pkg"

cat > "$WORK/distribution.xml" <<EOX
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>OFFSET 808</title>
  <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
  <domains enable_localSystem="true"/>
  <choices-outline>
    <line choice="vst3"/>
    <line choice="au"/>
  </choices-outline>
  <choice id="vst3" title="OFFSET 808 VST3" description="For Ableton Live, FL Studio, Bitwig, Reaper, Studio One, Cubase.">
    <pkg-ref id="$ID.vst3"/>
  </choice>
  <choice id="au" title="OFFSET 808 Audio Unit" description="For Logic Pro and GarageBand.">
    <pkg-ref id="$ID.au"/>
  </choice>
  <pkg-ref id="$ID.vst3" version="$VERSION">OFFSET808-VST3.pkg</pkg-ref>
  <pkg-ref id="$ID.au" version="$VERSION">OFFSET808-AU.pkg</pkg-ref>
</installer-gui-script>
EOX

productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK/parts" "$OUT/OFFSET-808-Installer.pkg"
echo "Built $OUT/OFFSET-808-Installer.pkg"
