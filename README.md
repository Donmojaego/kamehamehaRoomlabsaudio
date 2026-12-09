# KAMÉHAMÉHA — by Room Labs Audio

Plugin instrument (VST3 Windows, VST3 + AU macOS, application autonome). On dépose n'importe quel son :
Kaméhaméha l'analyse (jusqu'à 4 s : hauteur, timbre, enveloppe, inharmonicité, transitoire) et génère un
preset de synthé inédit, enregistré automatiquement dans `Documents/Room Labs/Kamehameha/presets/kamehameha/`.

| Dossier | Contenu |
|---|---|
| `ui/` | Interface (HTML/JS) affichée dans le plugin, identique à l'aperçu en ligne. Analyse + génération des presets. 3 apparences : Bleu, Rouge, Manga. |
| `source/engine/` | Moteur C++ temps réel : Module 1 (additif + granulaire), Module 2 (FM, modal), Module 3 hybride (`Hybrid.cpp` : tables d'ondes à bande limitée + modulation de phase, sub, renforts, unisson), effets (distorsion, stutter et delay calés sur le tempo, reverb, emplacements chorus / flanger / doubleur / réverb courte, compresseur, limiteur true peak). |
| `source/library/` | Bibliothèque sur disque : `index.json`, un fichier par preset, compteur d'ID protégé entre instances, `_archive/`, `samples/`. |
| `tests/` | `make_fixtures.js` fabrique 32 presets avec l'analyse réelle de l'interface ; `RenderTest.cpp` les joue et vérifie son, NaN, saturation, CPU, polyphonie, bibliothèque et état du projet. |
| `installer/` | Inno Setup (Windows) et pkg/DMG (macOS). |

Compilation : GitHub Actions (`.github/workflows/build.yml`) produit l'installeur Windows et le DMG Mac à chaque envoi sur `main`.

Identifiants figés : fabricant `Rmlb`, plugin `Kmhm`, paramètres `reverb`, `delay`, `dist`, `stutter`, `master`.

## Code tiers

DaisySP (MIT) a été évalué pour les oscillateurs du Module 3 et **non retenu** : les tables d'ondes à bande limitée
(construites par FFT inverse, 11 niveaux) et la modulation de phase bornée couvrent le besoin sans dépendance.
Aucun fichier tiers n'est inclus ; seuls JUCE (licence JUCE) et les outils de compilation sont utilisés.

## Licence

Logiciel commercial propriétaire, **pas open source** : voir [LICENSE.md](LICENSE.md) (français, version anglaise incluse).
Les sons créés avec Kaméhaméha sont libres d'utilisation pour leurs auteurs. Le code, l'interface, les presets et le
« Système Kaméhaméha » sont protégés ; toute copie ou réimplémentation expose à des poursuites.

Room Labs Audio © 2026 — Ghislain Paluku Bwamandege (DonMoja). Tous droits réservés.
