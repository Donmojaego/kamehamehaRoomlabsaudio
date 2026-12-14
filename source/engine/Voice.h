#pragma once
#include "Preset.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

namespace kmh
{
// Une note jouée. Sortie en mid/side : le « mid » porte le son principal (compatible mono),
// le « side » porte la largeur (grains panoramiqués, couche désaccordée des oscillateurs cachés) et s'annule en mono.
class Voice
{
public:
    void start (int note, float velocity, const SoundParams& params, const SampleData* sample, double sampleRate, juce::uint32 seed,
                const WaveTable* partials = nullptr);
    void release (bool fast);
    void render (float* mid, float* side, int numSamples, double blockStartTime);   // ajoute (mix)
    bool isActive() const noexcept   { return active; }
    bool isReleased() const noexcept { return released; }
    int getNote() const noexcept     { return note; }
    float getVelocity() const noexcept { return velocity; }
    float getLevel() const noexcept  { return (float) env; }
    juce::uint64 order = 0;

private:
    struct Osc { double phase = 0, inc = 0; float amp = 0, morphAmp = 0, decayCoef = 1, cur = 0; int lfo = 0; };
    struct Grain { bool on = false, rev = false; double pos = 0, rate = 1; int len = 0, age = 0; float amp = 0, pan = 0; const float* src = nullptr; };
    struct Biquad { double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
                    inline double process (double x) noexcept { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
    struct ModeRes { Biquad bp; float ig = 0, bg = 0, sg = 0, out = 0; };
    struct HidOsc { HiddenRole role = HiddenRole::off; double ph[2] {}, inc[2] {}, lfoPh = 0, lfoInc = 0; float amp = 0, width = 0, cur = 1; bool soft = false; };
    struct Svf { double ic1 = 0, ic2 = 0; inline double process (double x, double g, double k) noexcept {
                    const double v3 = x - ic2, v1 = (ic1 + g * v3) / (1.0 + g * (g + k)), v2 = ic2 + g * v1;
                    ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; return v2; } };

    void setupAdditive (const Partial* parts, size_t numParts, float scale);
    void setupHidden();
    float nextNoise() noexcept { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float) ((double) rng / 4294967295.0 * 2.0 - 1.0); }
    float rand01() noexcept { return (nextNoise() + 1.f) * 0.5f; }
    void spawnGrain();
    void updateFilter (double gt) noexcept;
    static Biquad makeBandpass (double f, double q, double sr);
    static Biquad makeLowpass (double f, double q, double sr);

    // paramètres du preset : lus dans le Program (jamais copiés : une copie alloue sur le fil audio).
    // Le moteur garantit que le Program vit tant qu'une voix le lit.
    const SoundParams* prm = nullptr;
    const SampleData* sample = nullptr;
    bool isFm = false, isModal = false;           // algo du module 2, lu une fois au départ de la note
    double sr = 44100, freq = 440, t = 0;      // t : temps depuis le début de la note (s)
    int note = -1; float velocity = 0;
    bool active = false, released = false;
    juce::uint32 rng = 1;

    // enveloppe d'amplitude
    double env = 0, envTarget = 0, envCoef = 0, relTime = 0.5; bool inAttack = true;
    // additif (2 couches : la seconde désaccordée, jamais sur la fondamentale)
    std::array<Osc, 28> osc {}; int numOsc = 0; bool percussivePartials = false; float mainScale = 1.f;
    // granulaire
    std::array<Grain, 48> grains {}; double nextGrainIn = 0, grainRateBase = 1; float grainAmp = 0; bool granular = false; double grainEndAt = 1e9;
    // 0.5.0 : grains alignés sur la forme d'onde (WSOLA) + finition propre au sample (coupe-grave, adoucissement des aigus)
    int lastGrain = -1; double srcPeriod = 0;
    Biquad gHp[2], gBell[2], gLp[2];
    static Biquad makeHighpass (double f, double q, double sr);
    static Biquad makePeak (double f, double q, double gainDb, double sr);
    // FM
    double carPh[2] {}, modPh[2] {}, m2Ph = 0, subPh = 0, fmIndexMax = 1e9;
    // modal
    std::array<ModeRes, 12> modes {}; int numModes = 0; Biquad tone; double smpPos = 0, smpRate = 1;
    // oscillateurs cachés
    std::array<HidOsc, 4> hid {}; int numHid = 0; float hidDecay = 1.f;
    // filtre (mid + side), enveloppe de filtre, LFO
    Svf fMid, fSide; double fG = 0, fK = 1.6, fComp = 1, fEnvVal = 0, fEnvAtRelease = 0, relStart = 0, lfoPhase0 = 0; int fCount = 0;
    // limiteur de sécurité de la voix (gain, jamais de saturation)
    float vGain = 1.f;
    // vol de voix : la dernière sortie de la note volée s'éteint en 3 ms au lieu d'être coupée net (pas de clic)
    double lastY = 0, lastYs = 0, stealY = 0, stealYs = 0, stealCoef = 0;
    double dcX[2] {}, dcY[2] {}, dcR = 0.999;        // bloqueur de DC (10 Hz) sur mid et side
    double autoStopAt = 1e9;
    // Module 3 : moteur hybride
    HybridCore hyb; bool hybrid = false;
public:
    bool preview = false;                 // note de pré-écoute (coupée par Stop sans toucher aux notes du DAW)
    int progSlot = -1;                    // emplacement du Program lu par la note (durée de vie gérée par le moteur)
};
}
