#!/bin/bash
# Packages the built plugin into dist/macos/SpectralDimension-<version>-macOS.zip:
#   SpectralDimension-<version>.pkg            installs the VST3 and the AU into /Library/Audio/Plug-Ins
#   LISEZ-MOI.txt                              how to install and find it in FL Studio / Logic
#   MANUEL.txt                                 the user manual
#   Desinstaller Spectral Dimension.command    removes it again
#   THIRD-PARTY-LICENSES.txt
# Called by build-macos.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

VERSION="$1"
NAME="Spectral Dimension"
ART=build-macos/SpectralDimension_artefacts/Release
WORK=build-macos/package
OUT=dist/macos
IDENTIFIER=com.33audio.spectraldimension
VST3_DEST="/Library/Audio/Plug-Ins/VST3/$NAME.vst3"
AU_DEST="/Library/Audio/Plug-Ins/Components/$NAME.component"

rm -rf "$WORK" && mkdir -p "$WORK/root/Library/Audio/Plug-Ins/VST3" "$WORK/root/Library/Audio/Plug-Ins/Components" "$WORK/scripts" "$OUT"

cp -R "$ART/VST3/$NAME.vst3"     "$WORK/root/Library/Audio/Plug-Ins/VST3/"
cp -R "$ART/AU/$NAME.component"  "$WORK/root/Library/Audio/Plug-Ins/Components/"

# Ad-hoc signature: required for the plugin to load on Apple Silicon (not an Apple-verified signature).
codesign --force --deep --sign - "$WORK/root$VST3_DEST"
codesign --force --deep --sign - "$WORK/root$AU_DEST"

# After installing: lift the "downloaded from the internet" flag and make macOS rescan its Audio Units.
cat > "$WORK/scripts/postinstall" <<EOF
#!/bin/sh
xattr -dr com.apple.quarantine "$VST3_DEST" "$AU_DEST" 2>/dev/null
killall -9 AudioComponentRegistrar 2>/dev/null
exit 0
EOF
chmod +x "$WORK/scripts/postinstall"

# Always install where we say (macOS would otherwise follow an older copy of the bundle elsewhere).
pkgbuild --analyze --root "$WORK/root" "$WORK/components.plist"
count=$(/usr/libexec/PlistBuddy -c "Print" "$WORK/components.plist" | grep -c "BundleIsRelocatable" || true)
for ((i = 0; i < count; i++)); do
    /usr/libexec/PlistBuddy -c "Set :$i:BundleIsRelocatable false" "$WORK/components.plist"
done

PKG="$WORK/SpectralDimension-$VERSION.pkg"
pkgbuild --root "$WORK/root" --component-plist "$WORK/components.plist" --scripts "$WORK/scripts" \
         --identifier "$IDENTIFIER" --version "$VERSION" --install-location / "$PKG"

# Uninstaller (a double-clickable script).
UNINSTALL="$WORK/Desinstaller Spectral Dimension.command"
cat > "$UNINSTALL" <<EOF
#!/bin/bash
echo "Désinstallation de Spectral Dimension."
echo "macOS va demander le mot de passe de votre session (il ne s'affiche pas quand vous le tapez)."
echo
sudo rm -rf "$VST3_DEST" "$AU_DEST"
sudo pkgutil --forget $IDENTIFIER >/dev/null 2>&1
killall -9 AudioComponentRegistrar 2>/dev/null
echo
echo "Spectral Dimension est désinstallé. Vos presets (Documents/Spectral Dimension/Presets) sont conservés."
read -n 1 -s -r -p "Appuyez sur une touche pour fermer cette fenêtre."
EOF
chmod +x "$UNINSTALL"

# Everything in one zip.
BUNDLE="$WORK/SpectralDimension-$VERSION-macOS"
mkdir -p "$BUNDLE"
cp "$PKG" "$UNINSTALL" "$BUNDLE/"
cp macos/LISEZ-MOI.txt docs/MANUEL.txt THIRD-PARTY-LICENSES.txt "$BUNDLE/"
rm -f "$OUT/SpectralDimension-$VERSION-macOS.zip"
ditto -c -k --keepParent "$BUNDLE" "$OUT/SpectralDimension-$VERSION-macOS.zip"

echo "== Package: $OUT/SpectralDimension-$VERSION-macOS.zip"
pkgutil --payload-files "$PKG" | grep -E "Spectral Dimension\.(vst3|component)$"
