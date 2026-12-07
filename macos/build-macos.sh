#!/bin/bash
# Builds Spectral Dimension for macOS (VST3 + Audio Unit, universal: Apple Silicon + Intel), runs the tests,
# and packages it into dist/macos/SpectralDimension-<version>-macOS.zip (installer .pkg + manual + uninstaller).
#
# Needs a Mac with Xcode (or its command line tools), CMake and git.
# Usually run by GitHub (see .github/workflows/build-macos.yml), but works the same on a Mac:
#     bash macos/build-macos.sh
set -euo pipefail
cd "$(dirname "$0")/.."

VERSION=$(sed -n 's/^project(SpectralDimension VERSION \([0-9.]*\)).*/\1/p' CMakeLists.txt)
echo "== Spectral Dimension $VERSION for macOS"

# 1. Libraries, same pinned versions as setup-deps.ps1 on Windows.
clone() { [ -d "$1" ] || git clone --depth 1 --branch "$3" "$2" "$1"; }
clone JUCE https://github.com/juce-framework/JUCE.git 8.0.17-security

# 2. Build (Release, universal binary).
cmake -B build-macos -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-macos --config Release --parallel "$(sysctl -n hw.ncpu)"

ART=build-macos/SpectralDimension_artefacts/Release
echo "== Built:"
lipo -info "$ART/VST3/Spectral Dimension.vst3/Contents/MacOS/Spectral Dimension"
lipo -info "$ART/AU/Spectral Dimension.component/Contents/MacOS/Spectral Dimension"

# 3. Tests: the same DSP / interface / robustness checks as on Windows, then load the VST3 like a host would.
./build-macos/SpectralDimensionTests
./build-macos/SpectralDimensionStress
./build-macos/SpectralDimensionScan_artefacts/Release/SpectralDimensionScan "$ART/VST3/Spectral Dimension.vst3"

# 4. Installer.
bash macos/make-package.sh "$VERSION"
