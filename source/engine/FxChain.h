#pragma once
#include <juce_dsp/juce_dsp.h>

namespace kmh
{
// Habillage : distorsion → stutter (calé sur le tempo) → delay « rideau » (3/16 de temps pointé) + reverb → compresseur → limiteur doux.
class FxChain
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    // mono : signal des voix ; out : sortie stéréo (remplacée)
    void process (const float* mono, juce::AudioBuffer<float>& out, int numSamples,
                  float reverb, float delay, float dist, float stutter, float masterGain, double bpm, double ppqAtStart, bool playing);

private:
    double sr = 44100;
    juce::SmoothedValue<float> sRev, sDel, sDist, sStut, sMaster;
    std::vector<float> dl, dr; int dIdx = 0; float dLpL = 0, dLpR = 0;
    juce::dsp::Reverb reverbL;
    juce::AudioBuffer<float> wet;
    juce::dsp::Compressor<float> comp;
    double stutPhase = 0;
};
}
