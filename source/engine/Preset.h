#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <array>
#include "Hybrid.h"
#include "SampleClean.h"

namespace kmh
{
// Paramètres sonores d'un preset, tels que générés par l'analyse (ui/index.html → generate1 / generate2).
struct Partial { float r = 1.f, a = 1.f; };
struct Mode    { float r = 1.f, a = 1.f, t = 1.f; };

// Oscillateurs cachés (0.3.0) : invisibles dans l'interface, décidés par la génération, enregistrés dans le preset.
enum class HiddenRole { off = 0, sub, harm, pair, motion };
struct Hidden
{
    HiddenRole role = HiddenRole::off;
    float level = 0.f;      // 0 … 0.2 (relatif au moteur principal)
    float ratio = 1.f;      // rapport de fréquence (0.5 = octave en dessous)
    float detune = 0.f;     // cents, symétrique (couche « pair » uniquement : la note centrale reste juste)
    float rate = 0.3f;      // Hz du mouvement (couche « motion »)
    float width = 0.f;      // largeur stéréo 0 … 1
};

struct SoundParams
{
    int engineVersion = 2;           // 3 = presets générés par la 0.3.0
    int module = 1;                  // 1 = granulaire + additif, 2 = FM / modal
    bool sampleMode = false;         // "sample" ou "synth"
    juce::String algo;               // module 2 : "fm" ou "modal"
    std::vector<Partial> partials;
    float detune = 8.f, layerMix = 0.4f, morph = 0.f, vibrato = 0.f, sat = 0.f;
    float morphRates[3] { 0.1f, 0.17f, 0.23f };
    float attack = 0.01f, decay = 1.f, sustain = 0.7f, release = 1.f, cutoff = 8000.f, root = 261.63f;
    // filtre (0.3.0) : résonance, enveloppe de filtre, suivi de vélocité, LFO de filtre
    float res = 0.6f, fEnv = 0.f, fDecay = 0.6f, fSustain = 0.f, fVel = 0.f, fLfoRate = 0.f, fLfoDepth = 0.f;
    // granulaire
    float grain = 0.15f, density = 20.f, spray = 0.2f, pos = 0.3f, drift = 0.05f, driftRate = 0.1f, jitter = 0.f, body = 0.2f;
    float grainPan = 0.f, reverseProb = 0.f;
    // FM
    float modRatio = 1.f, index = 2.f, indexSustain = 0.3f, indexDecay = 0.5f, mod2 = 0.f, sub = 0.f;
    // modal
    std::vector<Mode> modes;
    float exciteLen = 0.01f, exciteTone = 4000.f, bow = 0.f;
    // oscillateurs cachés
    std::array<Hidden, 4> hidden {};
    // Module 3 : moteur hybride wavetable + modulation de phase (0.4.0)
    HybParams hyb;
    // emplacements d'effets du preset (0 à 3, dans l'ordre) : chorus, flanger, doubleur, petite réverb
    struct FxSlot { int type = 0; bool on = false; float mix = 0.3f, p1 = 0.5f, p2 = 0.5f; };
    std::array<FxSlot, 3> slots {};
    // 0.5.0 : arpégiateur (synchronisé au tempo de l'hôte), finition du son (EQ de mixage), longueur des queues
    struct Arp { bool on = false; int div = 4; int pattern = 0; int octaves = 1; float gate = 0.6f, swing = 0.f; };
    Arp arp;
    float eqHp = 20.f, eqMud = 0.f, eqAir = 0.f;    // passe-bas coupe-grave (Hz), creux bas-médium (dB ≤ 0), brillance (dB)
    float tail = 0.6f;                              // 0 = queues courtes (reverb / delay serrés) … 1 = nappes longues
    // effets suggérés par le preset
    float fxReverb = 0.4f, fxDelay = 0.2f, fxDist = 0.f, fxStutter = 0.f;

    bool isPercussive() const { return sustain <= 0.f; }
    static SoundParams fromVar (const juce::var& params);
};

// Sample source prêt pour le moteur : nettoyé (DC, passe-haut 20 Hz, NaN), normalisé, fondus 5 ms,
// et décliné en 4 niveaux filtrés (« mipmaps ») pour lire les transpositions vers l'aigu sans repliement.
struct SampleData
{
    static constexpr int numLevels = 4;           // niveau k : bande passante 0,45·fs / 2^k
    std::array<std::vector<float>, numLevels> level;
    int length = 0;
    double rate = 44100;
    float appliedGainDb = 0.f, inputPeakDb = -120.f;
    // 0.6.0 : le sample est rangé normalisé à -5 dBFS crête ; le moteur le lit avec ce gain
    // (niveau interne inchangé : -18 dBFS RMS sur les parties tenues, comme avant)
    float engineGain = 1.f;
    CleanReport cleanReport;

    bool ok() const noexcept { return length > 64; }
    const float* forRate (double r) const noexcept
    {
        const double a = std::abs (r);
        const int k = a <= 1.0 ? 0 : a <= 2.0 ? 1 : a <= 4.0 ? 2 : 3;
        return level[(size_t) k].data();
    }
    // Lecture cubique (Catmull-Rom), bords protégés
    static inline float read (const float* s, int len, double pos) noexcept
    {
        const int i = (int) std::floor (pos);
        const float t = (float) (pos - i);
        auto at = [s, len] (int k) noexcept { return (k < 0 || k >= len) ? 0.f : s[k]; };
        const float y0 = at (i - 1), y1 = at (i), y2 = at (i + 1), y3 = at (i + 2);
        return y1 + 0.5f * t * (y2 - y0 + t * (2.f * y0 - 5.f * y1 + 4.f * y2 - y3 + t * (3.f * (y1 - y2) + y3 - y0)));
    }
    // Construit les données à partir du sample brut (mono, canal 0). Le buffer d'origine n'est jamais modifié.
    void build (const juce::AudioBuffer<float>& raw, double sampleRate, double rootHz = 0.0);
};
}
