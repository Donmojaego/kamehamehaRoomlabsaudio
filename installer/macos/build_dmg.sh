#!/bin/bash
# Fabrique Kamehameha-macOS-<version>.dmg contenant l'installeur .pkg
# Usage : installer/macos/build_dmg.sh <version> <dossier Release>
set -euo pipefail
VERSION="$1"; REL="$2"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$(mktemp -d)"
PKGROOT="$WORK/root"
DOC="$PKGROOT/Library/Application Support/Room Labs/Kamehameha"
mkdir -p "$PKGROOT/Library/Audio/Plug-Ins/VST3" "$PKGROOT/Library/Audio/Plug-Ins/Components" "$PKGROOT/Applications" "$DOC"
cp -R "$REL/VST3/Kamehameha.vst3" "$PKGROOT/Library/Audio/Plug-Ins/VST3/"
cp -R "$REL/AU/Kamehameha.component" "$PKGROOT/Library/Audio/Plug-Ins/Components/"
cp -R "$REL/Standalone/Kamehameha.app" "$PKGROOT/Applications/"
cp "$ROOT/docs/LISEZ-MOI.txt" "$DOC/"
cp "$ROOT/docs/LICENCE.txt" "$DOC/"

# signature « ad hoc » (obligatoire sur Apple Silicon ; pas de compte Apple Developer)
for b in "$PKGROOT/Library/Audio/Plug-Ins/VST3/Kamehameha.vst3" "$PKGROOT/Library/Audio/Plug-Ins/Components/Kamehameha.component" "$PKGROOT/Applications/Kamehameha.app"; do
  codesign --force --deep --sign - "$b"
done

mkdir -p "$WORK/dmg"
pkgbuild --root "$PKGROOT" --identifier com.roomlabs.kamehameha --version "$VERSION" \
         --install-location / --scripts "$ROOT/installer/macos/scripts" "$WORK/Kamehameha-core.pkg"
cat > "$WORK/distribution.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>Kaméhaméha ${VERSION} — Room Labs Audio</title>
  <options customize="never" require-scripts="false" hostArchitectures="arm64,x86_64"/>
  <domains enable_localSystem="true"/>
  <choices-outline><line choice="core"/></choices-outline>
  <choice id="core" title="Kaméhaméha"><pkg-ref id="com.roomlabs.kamehameha"/></choice>
  <pkg-ref id="com.roomlabs.kamehameha" version="${VERSION}">Kamehameha-core.pkg</pkg-ref>
</installer-gui-script>
XML
productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" "$WORK/dmg/Installer Kamehameha.pkg"
cp "$ROOT/docs/LISEZ-MOI.txt" "$WORK/dmg/"
cp "$ROOT/docs/LICENCE.txt" "$WORK/dmg/"

OUT="$ROOT/Kamehameha-macOS-${VERSION}.dmg"
rm -f "$OUT"
hdiutil create -volname "Kamehameha ${VERSION}" -srcfolder "$WORK/dmg" -ov -format UDZO "$OUT"
echo "DMG : $OUT"
