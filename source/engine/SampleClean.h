#pragma once
#include <vector>

namespace kmh
{
// 0.6.0 — Module de nettoyage invisible des sons déposés (avant tout le reste du moteur) :
//   1. dé-écrêtage (declip) : les plateaux écrêtés sont redessinés par une courbe d'Hermite ;
//   2. dé-clic (declick) : les impulsions isolées (clics, craquements de vinyle, coupures) sont remplacées
//      par une interpolation ; les attaques franches (le son qui démarre) ne sont jamais touchées ;
//   3. débruitage (denoise) : soustraction spectrale douce (au plus -12 dB) du souffle de fond ;
//      désactivée si le « bruit » est le son lui-même (pluie, vent, souffle) ;
//   4. lissage du spectre : chaque zone de fréquences plus forte de 5 dB que le niveau moyen
//      du sample autour d'elle est rabaissée à +5 dB (au plus -8 dB), la fondamentale est protégée.
// La normalisation (crête -5 dBFS) est faite ensuite par SampleData::build.
struct CleanReport
{
    int clippedRuns = 0, clicksFixed = 0;
    bool denoised = false; float noiseCutDb = 0.f;   // atténuation moyenne du fond
    float eqMaxCutDb = 0.f; int eqBands = 0;         // zones rabaissées
};

void cleanSample (std::vector<double>& x, double sampleRate, double rootHz, CleanReport& rep);
}
