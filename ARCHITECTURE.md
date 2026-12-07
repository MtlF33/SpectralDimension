# SPECTRAL DIMENSION — architecture, risques et roadmap

État : **Phase 3 terminée (moteur complet : spectral, modulation, modules créatifs)**. Reste : interface (4), tests finaux (5), livraison (6). Rien de ce qui suit n'est « fini » tant que ce n'est pas coché dans la roadmap
avec un test qui passe.

## 1. Environnement vérifié (7 décembre 2026)

| Outil | Version / emplacement | Statut |
|---|---|---|
| Windows 11 Home, 8 cœurs | — | ok |
| Visual Studio 2026 (v18) Community + CMake intégré | `Common7\IDE\CommonExtensions\Microsoft\CMake` | ok |
| JUCE | 8.0.17-security (copié depuis Reverb33, même version que tes 7 autres plugins) | ok |
| Git 2.54, Python 3.12 | — | ok |
| Inno Setup 6 (installateur Windows) | `%LOCALAPPDATA%\Programs\Inno Setup 6` | ok |
| Mac (AU) | pas de Mac ici → build AU via GitHub Actions, comme pour tes autres plugins | à faire en phase 6 |

## 2. Identité (ne jamais changer après la première version installée)

- Nom : **Spectral Dimension**, éditeur 33Audio (code fabricant `Ttau`, comme tes autres plugins)
- PLUGIN_CODE `Tsdm`, BUNDLE_ID `com.33audio.spectraldimension`
- AppId Inno Setup (réservé) : `{8A622869-CB5B-4CFE-9BF7-0BE9F20A2BAA}`
- 37 paramètres (liste dans `Source/Parameters.h`), version de paramètre 1, version d'état 1.
  Modes stockés par index : ROOM, HALL, PLATE, CLOUD, INFINITE, SPECTRAL — on n'ajoute qu'à la fin.

## 3. Architecture des fichiers

```
Source/
  Parameters.h            (5) gestion des paramètres : IDs figés, plages, affichage des valeurs   [fait]
  PluginProcessor.*       (1) AudioProcessor : bus mono/stéréo, état + version, undo/redo           [fait]
  dsp/
    DspCore.h                 briques temps réel (lignes à retard, biquads, Hadamard, lissage)      [fait]
    ReverbEngine.h        (2) moteur + réglages des 6 modes (table modeVoice)                         [fait]
    SpectralProcessor.h   (3) STFT (vocodeur de phase) : spectral freeze, shift, spread             [fait]
    ModulationEngine.h    (4) LFO libre / synchro tempo (calé sur la position du morceau)           [fait]
    Creative.h                pitch shifter (SHIMMER), CRUSH, REVERSE                               [fait]
                              (FREEZE, INFINITY, EQ spectral et filtre dynamique sont dans ReverbEngine.h)
  PresetManager.*         (6) 16 presets usine + presets utilisateur (fichiers .sdpreset), undo     [fait]
  LookAndFeel.*           (7) style C « ORGANISME » : boutons ovales, pods, pilules de mode, icônes  [fait]
  PluginEditor.*          (7) fenêtre 960×640 redimensionnable, 3 niveaux EASY/ADVANCED/EXPERIMENTAL  [fait]
  Visualiser.*            (8) membrane + spectre, alimentés par atomics + FIFO sans verrou           [fait]
Tests/
  Tests.cpp                   tests hors-ligne PASS/FAIL (grandit à chaque phase)
  Stress.cpp                  phase 5 : allocations sur le thread audio, 2 threads, cas limites d'hôte, CPU
  ScanVst3.cpp                charge le .vst3 comme le ferait FL Studio
windows/
  SpectralDimension.iss       installateur Inno Setup (VST3 + manuel + LISEZ-MOI + licences)
  install.ps1                 installation rapide de développement (copie le .vst3, demande les droits admin)
  LISEZ-MOI.txt               installer / trouver dans FL / désinstaller (Windows)
macos/
  build-macos.sh              compile en binaire universel, lance les 3 tests, puis make-package.sh
  make-package.sh             .pkg (VST3 + AU), signature ad hoc, désinstalleur .command, zip
  LISEZ-MOI.txt               installer / trouver dans FL, Logic... / désinstaller (Mac)
.github/workflows/build-macos.yml   build Mac sur un Mac de GitHub + validation auval (Tsdm Ttau)
docs/MANUEL.txt               mode d'emploi complet (en français)
```

Règle temps réel appliquée partout : tout est alloué dans `prepareToPlay`, le thread audio ne fait ni `new`, ni
mutex, ni appel système ; l'interface lit l'audio via des FIFO lock-free (`juce::AbstractFifo`) et des
`std::atomic`.

## 4. Chaîne du signal prévue (wet)

```
entrée ─┬─────────────────────────────────────────────────────────────── dry ─┐
        └→ pré-délai → low/high cut → [REVERSE buffer] → réflexions précoces   │
           → diffuseur all-pass (DIFFUSION, DENSITY)                            │
           → FDN 16 lignes, matrice Hadamard (SIZE, DECAY, DAMPING, MODULATION) │
               ↺ dans la boucle : SHIMMER (pitch), FREEZE / INFINITY (gain = 1) │
           → [SPECTRAL : STFT 2048, EQ 3 bandes, freeze, shift, spread]         │
           → CRUSH → largeur M/S (WIDTH) → MIX ─────────────────────────────────┴→ OUTPUT
```

Base DSP : le FDN de Reverb33 (déjà testé : temps de décroissance réels, stabilité, son « aéré ») est
réutilisé comme point de départ, puis adapté (SIZE séparé de DECAY, DENSITY, modes INFINITE/SPECTRAL).

## 5. Risques DSP identifiés et parades

| Risque | Parade prévue |
|---|---|
| **Latence du STFT** (FFT 2048 ≈ 43 ms à 48 kHz) | Appliqué seulement au signal wet : la latence est soustraite du pré-délai → pas de latence plugin à compenser, le dry reste instantané |
| **Freeze / Infinity qui explosent** (gain de boucle = 1, accumulation, DC) | Entrée coupée en freeze, matrice orthogonale (énergie conservée), filtre DC dans la boucle, limiteur doux de sécurité, test de stabilité 10 min |
| **Shimmer dans la boucle** = feedback qui hurle | Pitch shift à 2 têtes en fondu, gain de réinjection < 1 plafonné, passe-haut sur la réinjection |
| **Clics** aux changements de SIZE (longueur des lignes) et de mode | Lecture interpolée avec glissement lent de la longueur, crossfade de 50 ms entre anciens et nouveaux réglages de mode |
| **Reverse en temps réel** : impossible de « lire l'avenir » | Reverse = tranches de la queue enregistrées puis relues à l'envers (comme les pédales) : le son arrive avec un retard égal à REVERSE LENGTH ; affiché clairement dans l'interface |
| **CPU** (FDN 16 lignes + STFT + 2 pitch shifters) | Modules désactivés = coût nul ; objectif < 3 % d'un cœur à 48 kHz hors SPECTRAL, mesuré dans les tests |
| **Fréquences d'échantillonnage** 44,1 → 192 kHz | Tous les temps en secondes convertis au prepare ; tests à 44,1/48/88,2/96/192 kHz |
| **Denormals** dans les queues longues | `ScopedNoDenormals` + petit bruit anti-denormal |
| **Automatisation rapide** | Toutes les valeurs continues lissées (rampes 20–50 ms), test « saut de paramètre = pas de clic » |

## 6. Interface (phase 4) — décisions proposées

- Rendu JUCE 2D (Direct2D sous Windows depuis JUCE 8) : **pas d'OpenGL au départ** (déprécié sur macOS, source de
  crashs dans certains DAW). On ne passe à OpenGL que si les mesures montrent que la visualisation est trop lourde.
- Visualisation centrale = vraies données : énergie de chaque ligne du FDN (réflexions), enveloppe de la queue,
  spectre du wet (FFT côté interface). Aucune animation décorative non liée au son.
- 3 niveaux : EASY (MODE, SIZE, DECAY, MIX + 4 macros), ADVANCED (tous les paramètres du moteur),
  EXPERIMENTAL (spectral, LFO, modules créatifs).

## 7. Roadmap

| Phase | Contenu | Statut |
|---|---|---|
| 1 | Squelette, 37 paramètres figés, état versionné, undo/redo, mono/stéréo, VST3 compilé + chargé dans un hôte | **fait** (testé) |
| 2 | Moteur reverb + 6 modes, 12 contrôles principaux, tests : temps de décroissance, stabilité, clics, volume, spectre, CPU, sample rates | **fait** (44 tests OK) — SPECTRAL n'est encore qu'un « hall de verre » sans traitement spectral |
| 3a | Modules créatifs : FREEZE, INFINITY, SHIMMER, CRUSH | **fait** (testé) |
| 3b | LFO + modulations (size, diffusion, spectre) | **fait** (testé) |
| 3c | Section spectrale STFT + mode SPECTRAL, puis REVERSE | **fait** (69 tests OK au total) |
| 4 | Interface définitive (style C ORGANISME) + visualisations + presets (usine : Vocals, Rap, Hyperpop, Synths, Pads, Drums, Sound Design, Ambient) | **fait** (94 tests OK au total) — pas encore essayé dans FL Studio |
| 5 | Tests complets, automatisation, CPU, correction des bugs | **fait** (98 + 18 contrôles OK, 3 bugs corrigés) |
| 6 | Installateur Windows, build Mac AU (GitHub Actions), documentation | **fait** — installateur Windows compilé (pas encore lancé) ; build Mac écrit mais jamais exécuté |

Le mode **SPECTRAL** et **REVERSE** sont les plus risqués : ils arrivent en dernier dans la phase 3 pour ne pas
bloquer le reste.

## 8. Résultats mesurés — Phase 2 (7 décembre 2026, `build\Release\SpectralDimensionTests.exe`)

- DECAY : temps mesuré à ±2 % du bouton dans les 6 modes (0,5 / 2 / 6 s ; INFINITE = ×4, 2 → 24 s).
- SIZE indépendant de DECAY : T60 3,05 / 2,99 / 2,95 s pour SIZE 5 / 50 / 100 % (DECAY 3 s).
- Volume du wet égalisé entre modes : écart 0,1 dB.
- Spectre « aéré » : graves à 60 Hz −17 à −23 dB sous 1 kHz, pas de bosse à 400 Hz, aigus ouverts (8 kHz ≈ −5 dB).
- DAMPING : de −2,7 dB à −27,9 dB à 6 kHz dans la queue.
- Pré-délai 100 ms → premier son à 101 ms. WIDTH 0 = queue mono. Entrée mono → queue stéréo décorrélée (corrélation 0,01).
- Aucun clic quand on saute brutalement n'importe quel paramètre, y compris MODE et BYPASS (détecteur vérifié : il
  attrape un saut de 2 %). MIX 0 = son sec intact au bit près.
- Stabilité : tout au maximum, crête ≤ 1,43, queue qui s'éteint ; automation aléatoire de 20 s : pas d'explosion ni NaN.
- 44,1 → 192 kHz : même temps de décroissance (1,99 → 2,11 s pour 2 s). Blocs de 1 à 4096 échantillons.
- CPU : 3,2 à 3,6 % d'un cœur à 48 kHz.

## 9. Résultats mesurés — Phase 3 (7 décembre 2026)

Chaîne wet complète : … FDN (+ FREEZE / INFINITY / SHIMMER dans la boucle, limiteur de boucle) → EQ wet → EQ spectral
LOW/MID/HIGH (+ inclinaison par le LFO) → filtre dynamique → étage STFT → CRUSH → REVERSE → WIDTH.

| Module | Comment il marche | Mesure |
|---|---|---|
| FREEZE | entrée coupée, boucle sans perte (interpolation all-pass) | niveau identique après 8 s (−18,4 → −18,4 dB), nouvelle entrée qui fuit : −80 dB |
| INFINITY | T60 étiré à 10 min + limiteur de boucle (on peut continuer à jouer sans saturer) | 0,1 dB/s de perte après l'arrêt, crête 1,44 avec 15 s de bruit fort |
| SHIMMER | pitch shifter 2 têtes dans la boucle, 6 intervalles (+12 +7 +19 +24 −12 +5) | +12 : +34 dB à l'octave, −12 : +23 dB, +7 : +14,5 dB ; au maximum crête 1,71 |
| CRUSH | sample-rate (jusqu'à 1/32) + bits (16 → 4) | à 100 % : 91 % d'échantillons tenus, 29 niveaux |
| REVERSE | tranches de la queue relues à l'envers (fenêtres sin² 50 %) | le maximum arrive à 980 ms au lieu de 0 ms (longueur 1 s) |
| LFO | sinus / triangle / aléatoire lissé, libre ou synchro (12 valeurs de note) | 2 Hz → 0,500 s ; 1/4 à 120 BPM → 0,500 s ; 1/1 à 90 BPM → 2,667 s ; suit la position du morceau |
| MOD SIZE / DIFF / SPECTRUM | le LFO bouge la taille, la diffusion et l'inclinaison grave/aigu (±9 dB) | brillance qui oscille de 7,8 dB (1,0 sans) |
| EQ spectral | low shelf 250 Hz, cloche 1,2 kHz, high shelf 4,5 kHz (±12 dB) | −12/+6/+12 → −10,8/+6,0/+11,5 dB |
| Filtre dynamique | passe-bas qui suit le niveau d'entrée (+ s'ouvre fort / − s'assombrit fort) | +100 % calme : −45 dB à 8 kHz ; fort : ouvert ; −100 % fort : −48 dB |
| Étage STFT | 2048 pts à 48 kHz (adapté à la fréquence), 4× overlap | gain neutre +0,00 dB ; SHIFT +12 : +40 dB à l'octave ; SPREAD : +28 dB d'étalement ; SPECTRAL FREEZE tient (−1 dB en 4 s) |
| Mode SPECTRAL | hall « de verre » + étage STFT toujours actif (smear 40 % + SPREAD) | volume égalisé avec les autres modes (écart 0,1 dB) |

- Aucun clic en activant / coupant chaque module (sauf FREEZE et SPECTRAL FREEZE, fondus de 120-150 ms par conception).
- Tout au maximum, dans chaque mode, avec FREEZE et SPECTRAL FREEZE en cours de route : crête 1,19, aucun NaN.
- CPU : 3,2-3,9 % d'un cœur par mode, 5,9 % en SPECTRAL, 6,5 % avec tout activé.

Bug trouvé et corrigé pendant la phase 3 : le gain du limiteur de boucle restait bloqué à 0,99943 (arrondi des
nombres à virgule) → INFINITY perdait 0,4 dB/s. Corrigé en lissant la *réduction* plutôt que le gain.

Limites connues (honnêtes) :
- Le SHIMMER à la quinte (+7) et à la quarte (+5) est ~6-10 dB plus discret que l'octave (les 2 têtes du pitch
  shifter s'annulent en partie sur les intervalles non-octave). Amélioration possible plus tard : shifter à 3 têtes.
- L'étage STFT décale la queue spectrale de ~32-43 ms (comme un petit pre-delay) ; le plugin ne déclare aucune latence.
- REVERSE arrive forcément en retard (jusqu'à 2 × sa longueur) : c'est le principe d'un reverse en temps réel.

## 10. Résultats — Phase 4 : interface et presets (7 décembre 2026)

Style C « ORGANISME » choisi parmi 3 maquettes (`design/styles.html`). Captures réelles de l'éditeur (rendues par
les tests avec du vrai son) : `design/snapshots/ui_easy.png`, `ui_advanced.png`, `ui_experimental.png`.

**Pont audio → interface (sans verrou)** : à chaque bloc, le processeur publie dans des `std::atomic` le niveau
d'entrée, le niveau wet, la valeur du LFO et l'énergie moyenne de chacune des 16 lignes du FDN ; le signal wet (mono)
part dans un `juce::AbstractFifo` de 16 384 échantillons. Si l'interface est fermée, la FIFO est pleine et les
échantillons sont simplement perdus : l'audio n'attend jamais.

**Visualisation (uniquement des vraies données)** :

| Élément | Piloté par |
|---|---|
| Taille de la membrane | SIZE |
| Nombre de couches | DENSITY |
| Bord rugueux ↔ lisse | DIFFUSION |
| Déformation, vitesse du mouvement | MODULATION + valeur réelle du LFO × MOD SIZE / MOD DIFF |
| Respiration | niveau wet mesuré |
| 16 filaments | énergie mesurée des 16 lignes du FDN (étincelles au bout si SHIMMER) |
| Cœur lumineux | niveau d'entrée mesuré |
| Ondes | chaque attaque de l'entrée, retardée du PRE-DELAY, s'éteint avec le vrai temps de DECAY (vers l'intérieur si REVERSE) |
| Couleur ambre + mouvement figé | FREEZE / INFINITY |
| Contour en escalier | CRUSH |
| Courbe du bas | FFT 2048 points du signal wet réel (+3 dB/oct), zones LOW CUT / HIGH CUT grisées |

**Niveaux** : EASY = SIZE, DECAY, PRE-DELAY, WIDTH + MIX + 3 pods (FREEZE, SHIMMER, INFINITY) ;
ADVANCED = 8 réglages d'espace + MIX, LOW CUT, HIGH CUT, OUTPUT + 4 pods ; EXPERIMENTAL = tout (lignes SPACE,
SPECTRAL, MOVEMENT + colonne des modules créatifs avec leurs réglages). Le niveau et la taille de fenêtre sont
sauvegardés avec le projet. Un clic / un geste = une étape d'undo (boutons + Ctrl+Z / Ctrl+Y). Double-clic sur un
bouton = valeur par défaut. Les réglages inactifs sont estompés (RATE quand SYNC est actif, etc.).

**Presets** : 16 presets usine (2 par catégorie), Init, presets utilisateur dans
`Documents\Spectral Dimension\Presets\*.sdpreset` (sauver, charger, supprimer, ouvrir le dossier, précédent /
suivant). Un preset ne touche jamais au bypass ; le chargement s'annule avec undo ; le nom du preset revient avec
le projet ; « * » quand on a modifié après chargement.

Mesures : crête la plus forte sur les 16 presets avec une voix : 1,06 ; aucun NaN. Peinture (moteur de rendu CPU,
le pire cas — dans la vraie fenêtre JUCE 8 dessine avec Direct2D) : une image de la membrane 2,7 ms (≈ 8 % d'un cœur
à 30 images/s), fenêtre entière 23 ms (seulement au changement de niveau). Le VST3 se charge comme dans un hôte
(37 paramètres, éditeur 960 × 640).

Pas encore vérifié : l'affichage et la fluidité dans FL Studio lui-même (à faire à l'installation).

## 11. Résultats — Phase 5 : tests de robustesse (7 décembre 2026)

Nouveau programme `build\Release\SpectralDimensionStress.exe` (il remplace `operator new` pour compter toute
allocation faite par le thread audio). Résultats :

| Contrôle | Résultat |
|---|---|
| Allocations / libérations mémoire dans `processBlock` (6 modes × 7 cas : stéréo, mono→stéréo, mono→mono, blocs de 1 à 4096, bloc plus grand qu'annoncé, tout activé, automation de tout) | **0** |
| Automation venant du thread audio, éditeur ouvert | **0** allocation (après correction, voir bug 1) |
| Thread audio + thread interface en même temps 8 s (presets, undo/redo, restauration de session, sauvegardes, redessins) | aucun blocage, audio fini et borné, 0 allocation audio |
| Même son quelle que soit la taille des blocs (blocs aléatoires 1..1500, ou 4096 au lieu de 256 annoncés) | différence −300 dB (identique au bit près) |
| Re-préparation successive à 22,05 / 44,1 / 48 / 96 / 192 / 384 kHz, tout activé | stable |
| Silence en entrée | silence en sortie |
| Entrée +24 dB, DC constant, avec INFINITY + SHIMMER 100 % | borné, aucun NaN |
| 36 paramètres automatisés au hasard (blocs 32 / 256 / 1024, 60 s) | crête 0,85 |
| Mode changé tous les 64 échantillons pendant 10 s | crête 0,75 |
| Changement de preset pendant qu'un son joue (16 transitions) | aucun clic (rapport ×1,00) |
| Queue qui s'éteint dans le silence pendant 60 s | pas de ralentissement (denormals) |

CPU (% d'un cœur) :

| Mode | 44,1 kHz | 96 kHz | 192 kHz | 48 kHz bloc 32 | 48 kHz tout activé |
|---|---|---|---|---|---|
| ROOM / HALL / PLATE / CLOUD / INFINITE | 3,5–3,9 | 8,2–9,3 | 16–20 | 3,8–4,3 | 7,2–7,7 |
| SPECTRAL | 7,0 | 14,7 | 30,5 | 7,3 | 8,1 |

Bugs trouvés et corrigés :
1. **Automation de l'hôte → interface** : les « attachments » standard de JUCE postent un message vers l'interface
   depuis le thread audio (verrou + parfois une allocation). Remplacés par des contrôles qui *lisent* les paramètres
   à 30 Hz (`ParamLink` dans LookAndFeel.h) : le thread audio n'appelle plus jamais l'interface.
2. **NaN / Inf envoyé par l'hôte** : la reverb restait empoisonnée (silence définitif). L'entrée est maintenant
   nettoyée, et si la queue devenait invalide elle est remise à zéro au lieu de rester muette.
3. **Queue tenue (INFINITY / FREEZE / SHIMMER) après un passage très fort** : le limiteur de boucle continuait à
   couper ~0,8 s après la baisse du niveau → la queue s'effondrait (jusqu'à −34 dB en ROOM). Corrigé : relâchements
   80 ms au lieu de 400, réduction plafonnée, réduction exprimée par seconde et répartie selon la longueur de chaque
   ligne (même comportement dans tous les modes), et contrôle du niveau réel de sortie de la queue tenue (≈ −10 dBFS
   RMS max). Après +24 dB pendant 5 s : queue tenue entre −11 et −13 dB RMS (−20 dB en SPECTRAL), crête ≤ 1,3.
   FREEZE et INFINITY à niveau normal inchangés (−18,4 → −18,4 dB ; ~0,14 dB/s).

Optimisation : les paramètres sont lus par pointeurs mis en cache (plus de recherche par nom à chaque bloc).

Pas encore vérifié : le comportement dans FL Studio lui-même (à faire à l'installation) ; pluginval (validateur
externe) n'a pas été lancé.

## 12. Résultats — Phase 6 : livraison (7 décembre 2026)

Version **1.0.0** (`project(... VERSION 1.0.0)` dans CMakeLists.txt, reprise par l'installateur et le script Mac).

**Windows** — `windows\SpectralDimension.iss`, compilé avec Inno Setup 6 :
`dist\windows\SpectralDimension-Setup-1.0.0.exe` (4,4 Mo). Installe `Spectral Dimension.vst3` dans
`C:\Program Files\Common Files\VST3`, et le manuel, le LISEZ-MOI et les licences dans
`C:\Program Files\33Audio\Spectral Dimension` (le LISEZ-MOI s'ouvre à la fin). Français + anglais, demande de
fermer FL Studio, remplace proprement une version précédente, désinstallation depuis Paramètres Windows.
Les fichiers texte sont en UTF-8 avec BOM (sinon Inno Setup et le Bloc-notes cassent les accents).
Pas encore lancé : l'installer = l'installer dans FL Studio (à faire avec l'accord de l'utilisateur, FL fermé).

**Mac** — sur le modèle de Reverb33 : `macos/build-macos.sh` (binaire universel Apple Silicon + Intel, macOS 11+,
lance SpectralDimensionTests, SpectralDimensionStress et le scan VST3), `macos/make-package.sh` (.pkg VST3 + AU
signé ad hoc, désinstalleur, manuel), `.github/workflows/build-macos.yml` (validation Apple `auval -v aufx Tsdm
Ttau`). Police : Helvetica Neue sur Mac (Segoe UI sur Windows). **Jamais exécuté** : il faut d'abord mettre le
projet sur GitHub, puis Actions > « Build macOS » > Run workflow.

**Documentation** — `docs/MANUEL.txt` (mode d'emploi : écran, 6 modes, réglages, spectral, mouvement, modules
créatifs, presets, conseils), `windows/LISEZ-MOI.txt`, `macos/LISEZ-MOI.txt`, `THIRD-PARTY-LICENSES.txt`.

Tests après le passage en 1.0.0 : 98 contrôles + 18 contrôles de robustesse OK, scan VST3 OK (37 paramètres,
éditeur 960×640).
