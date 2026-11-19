#pragma once
#include "Preset.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

namespace kmh
{
// Une note jouée. Même logique que le moteur de l'aperçu web (ui/index.html), réécrite en C++ temps réel.
class Voice
{
public:
    void start (int note, float velocity, const SoundParams& params, const juce::AudioBuffer<float>* sample,
                double sampleSourceRate, double sampleRate, juce::uint32 seed);
    void release (bool fast);
    void render (float* out, int numSamples, double blockStartTime);   // ajoute (mix) dans out
    bool isActive() const noexcept   { return active; }
    bool isReleased() const noexcept { return released; }
    int getNote() const noexcept     { return note; }
    float getVelocity() const noexcept { return velocity; }
    float getLevel() const noexcept  { return (float) env; }
    juce::uint64 order = 0;

private:
    struct Osc { double phase = 0, inc = 0; float amp = 0, morphAmp = 0, decayCoef = 1, cur = 0; int lfo = 0; };
    struct Grain { bool on = false; double pos = 0, rate = 1; int len = 0, age = 0; float amp = 0; };
    struct Biquad { double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
                    inline double process (double x) noexcept { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
    struct ModeRes { Biquad bp; float ig = 0, bg = 0, sg = 0, out = 0; };

    void setupAdditive (const std::vector<Partial>& parts, float scale);
    float nextNoise() noexcept { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float) ((double) rng / 4294967295.0 * 2.0 - 1.0); }
    float rand01() noexcept { return (nextNoise() + 1.f) * 0.5f; }
    void spawnGrain();
    static Biquad makeBandpass (double f, double q, double sr);
    static Biquad makeLowpass (double f, double q, double sr);

    SoundParams p;
    const juce::AudioBuffer<float>* sample = nullptr;
    double sr = 44100, srcRate = 44100, freq = 440, t = 0;      // t : temps depuis le début de la note (s)
    int note = -1; float velocity = 0;
    bool active = false, released = false;
    juce::uint32 rng = 1;

    // enveloppe
    double env = 0, envTarget = 0, envCoef = 0, relTime = 0.5; bool inAttack = true;
    // additif (2 couches : la seconde désaccordée, jamais sur la fondamentale)
    std::array<Osc, 28> osc {}; int numOsc = 0; bool percussivePartials = false;
    // granulaire
    std::array<Grain, 48> grains {}; double nextGrainIn = 0, grainRateBase = 1; float grainAmp = 0; bool granular = false; double grainEndAt = 1e9;
    // FM
    double carPh[2] {}, modPh[2] {}, m2Ph = 0, subPh = 0;
    // modal
    std::array<ModeRes, 12> modes {}; int numModes = 0; Biquad tone; double smpPos = 0, smpRate = 1;
    // sortie : saturation douce + passe-bas (SVF)
    double svfIc1 = 0, svfIc2 = 0, svfG = 0, svfK = 1.6; float satK = 0, satNorm = 1;
    double autoStopAt = 1e9;
};
}
