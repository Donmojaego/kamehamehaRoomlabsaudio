#pragma once
#include <juce_dsp/juce_dsp.h>

namespace kmh
{
// Limiteur true peak à anticipation (look-ahead 1,5 ms) : plafond -1 dBTP, crêtes inter-échantillons estimées en ×4.
// Il ne fait que baisser le gain (jamais de saturation) : la protection technique reste inaudible.
class TruePeakLimiter
{
public:
    void prepare (double sampleRate);
    void reset();
    void process (float* L, float* R, int n) noexcept;
    int getLatencySamples() const noexcept { return look + detLag; }
    float getCeiling() const noexcept { return ceiling; }

private:
    static constexpr int detLag = 8, taps = 16;
    float ceiling = 0.841f;                         // -1,5 dBFS : marge mesurée pour rester sous -1 dBTP
    int look = 72;
    float h[3][taps] {};                            // interpolation ×4 (positions 1/4, 1/2, 3/4), sinc fenêtré 16 points
    std::vector<float> histL, histR;                // 16 derniers échantillons (détecteur)
    std::vector<float> delayL, delayR;              // ligne à retard audio
    std::vector<float> req, held;                   // gains requis, gains maintenus (fenêtre look+1)
    int hPos = 0, dPos = 0, rPos = 0, bPos = 0;
    double boxSum = 0; float gain = 1.f, relCoef = 0.999f;
};

// Habillage : couleur + distorsion (une seule saturation audible, suréchantillonnée ×2) → stutter à rampes
// → delay « rideau » + reverb → compresseur doux → MASTER → limiteur true peak -1 dBTP.
class FxChain
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    // mid / side : signal des voix ; out : sortie stéréo (remplacée)
    void process (const float* mid, const float* side, juce::AudioBuffer<float>& out, int numSamples,
                  float reverb, float delay, float dist, float colour, float stutter, float masterGain,
                  double bpm, double ppqAtStart, bool playing);
    int getLatencySamples() const noexcept { return latency; }

private:
    double sr = 44100;
    juce::SmoothedValue<float> sRev, sDel, sDist, sCol, sStut, sMaster;
    std::vector<float> dl, dr; int dIdx = 0; float dLpL = 0, dLpR = 0;
    juce::dsp::Reverb reverbL;
    juce::AudioBuffer<float> wet, drv;
    std::vector<float> dArr;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    std::vector<float> sideDelay; int sdPos = 0, osLat = 0;
    juce::dsp::Compressor<float> comp;
    TruePeakLimiter limiter;
    double stutPhase = 0;
    int latency = 0;
};
}
