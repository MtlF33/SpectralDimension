# Spectral Dimension — reverb créative expérimentale (VST3 / AU)

Version **1.0.0** — **les 6 phases sont terminées** (livraison : `ARCHITECTURE.md` §12) : moteur complet (6 modes, section spectrale, LFO synchro, FREEZE, INFINITY, SHIMMER,
CRUSH, REVERSE) + interface définitive style « ORGANISME » (membrane et spectre alimentés par le vrai son,
niveaux EASY / ADVANCED / EXPERIMENTAL, undo / redo, 16 presets usine + presets utilisateur). Captures :
`design/snapshots/`. Architecture, risques, roadmap et mesures : `ARCHITECTURE.md`.

## Compiler (Windows)
1. `setup-deps.ps1` (télécharge JUCE 8.0.17) si le dossier JUCE manque.
2. `cmake -B build -G "Visual Studio 18 2026" -A x64` puis `cmake --build build --config Release`.
3. Tests : `build\Release\SpectralDimensionTests.exe` (PASS / FAIL) ; `--snapshot <dossier>` enregistre des captures PNG de l'interface.
   Robustesse (phase 5) : `build\Release\SpectralDimensionStress.exe` (allocations audio, threads, cas limites, CPU).
   Vérif comme un hôte : `build\SpectralDimensionScan_artefacts\Release\SpectralDimensionScan.exe <chemin du .vst3>`.

## Installateur
- Windows : `windows\SpectralDimension.iss` avec Inno Setup 6 → `dist\windows\SpectralDimension-Setup-<version>.exe`.
  Installation rapide de développement : `windows\install.ps1`.
- Mac (VST3 + AU) : sur GitHub, Actions > « Build macOS » > Run workflow → artefact `SpectralDimension-macOS`
  (ou `bash macos/build-macos.sh` sur un Mac).
- Mode d'emploi : `docs\MANUEL.txt`.
