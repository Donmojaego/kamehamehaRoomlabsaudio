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

// Emplacements d'effets du preset (0.4.0) : chorus, flanger, doubleur (même hauteur, sans désaccord), petite réverb.
// Chaque emplacement a son dosage lissé ; changer d'effet passe par un fondu (aucun clic).
struct SlotConfig { int type = 0; bool on = false; float mix = 0.f, p1 = 0.5f, p2 = 0.5f; };
class FxSlots
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    void process (float* L, float* R, int n, const std::array<SlotConfig, 3>& cfg) noexcept;
private:
    struct Slot
    {
        int cur = 0; float gate = 0.f, mix = 0.f, p1 = 0.5f, p2 = 0.5f;
        std::vector<float> bl, br; int w = 0; double lfo = 0; float fbL = 0, fbR = 0;
        juce::dsp::Reverb room;
    };
    std::array<Slot, 3> slots;
    double sr = 44100; int maxDelay = 4096;
    juce::AudioBuffer<float> tmp;
    static inline float tap (const std::vector<float>& b, int w, double d) noexcept
    {
        const int N = (int) b.size(); double r = w - d; while (r < 0) r += N;
        const int i = (int) r; const float f = (float) (r - i);
        return b[(size_t) (i % N)] + f * (b[(size_t) ((i + 1) % N)] - b[(size_t) (i % N)]);
    }
};

// Habillage : couleur + distorsion (une seule saturation audible, suréchantillonnée ×2) → stutter à rampes
// → delay « rideau » + reverb → compresseur doux → MASTER → limiteur true peak -1 dBTP.
class FxChain
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    // mid / side : signal des voix ; L / R : sortie (remplacée, R peut être nul). numSamples ≤ taille préparée.
    void process (const float* mid, const float* side, float* L, float* R, int numSamples,
                  float reverb, float delay, float dist, float colour, float stutter, float masterGain,
                  double bpm, double ppqAtStart, bool playing);
    std::array<SlotConfig, 3> slotCfg {};      // emplacements du preset en cours (écrits par le moteur)
    float tail = 0.6f;                         // 0.5.0 : longueur des queues (reverb / delay) décidée par le preset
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
    FxSlots fxSlots;
    std::vector<float> dOutL, dOutR;
    double stutPhase = 0; float tailSet = -1.f; juce::SmoothedValue<float> sTail { 0.6f };
    int latency = 0;
};
}
