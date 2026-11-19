#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace kmh
{
// Paramètres sonores d'un preset, tels que générés par l'analyse (ui/index.html → generate1 / generate2).
struct Partial { float r = 1.f, a = 1.f; };
struct Mode    { float r = 1.f, a = 1.f, t = 1.f; };

struct SoundParams
{
    int module = 1;                  // 1 = granulaire + additif, 2 = FM / modal
    bool sampleMode = false;         // "sample" ou "synth"
    juce::String algo;               // module 2 : "fm" ou "modal"
    std::vector<Partial> partials;
    float detune = 8.f, layerMix = 0.4f, morph = 0.f, vibrato = 0.f, sat = 0.f;
    float morphRates[3] { 0.1f, 0.17f, 0.23f };
    float attack = 0.01f, decay = 1.f, sustain = 0.7f, release = 1.f, cutoff = 8000.f, root = 261.63f;
    // granulaire
    float grain = 0.15f, density = 20.f, spray = 0.2f, pos = 0.3f, drift = 0.05f, driftRate = 0.1f, jitter = 0.f, body = 0.2f;
    // FM
    float modRatio = 1.f, index = 2.f, indexSustain = 0.3f, indexDecay = 0.5f, mod2 = 0.f, sub = 0.f;
    // modal
    std::vector<Mode> modes;
    float exciteLen = 0.01f, exciteTone = 4000.f, bow = 0.f;
    // effets suggérés par le preset
    float fxReverb = 0.4f, fxDelay = 0.2f, fxDist = 0.f, fxStutter = 0.f;

    bool isPercussive() const { return sustain <= 0.f; }
    static SoundParams fromVar (const juce::var& params);
};
}
