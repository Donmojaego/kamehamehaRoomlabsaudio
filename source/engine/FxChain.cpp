#include "FxChain.h"

namespace kmh
{
void FxChain::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate;
    for (auto* s : { &sRev, &sDel, &sDist, &sStut, &sMaster }) s->reset (sr, 0.03);
    dl.assign ((size_t) (sr * 2.1), 0.f); dr.assign ((size_t) (sr * 2.1), 0.f);
    wet.setSize (2, juce::jmax (16, maxBlock));
    juce::dsp::Reverb::Parameters rp; rp.roomSize = 0.86f; rp.damping = 0.45f; rp.width = 1.f; rp.wetLevel = 1.f; rp.dryLevel = 0.f;
    reverbL.setParameters (rp);
    reverbL.prepare ({ sr, (juce::uint32) juce::jmax (16, maxBlock), 2 });
    comp.prepare ({ sr, (juce::uint32) juce::jmax (16, maxBlock), 2 });
    comp.setThreshold (-10.f); comp.setRatio (4.f); comp.setAttack (3.f); comp.setRelease (250.f);
    reset();
}

void FxChain::reset()
{
    std::fill (dl.begin(), dl.end(), 0.f); std::fill (dr.begin(), dr.end(), 0.f);
    dIdx = 0; dLpL = dLpR = 0; stutPhase = 0;
    reverbL.reset(); comp.reset();
}

void FxChain::process (const float* mono, juce::AudioBuffer<float>& out, int n,
                       float reverb, float delay, float dist, float stutter, float masterGain, double bpm, double ppq, bool playing)
{
    sRev.setTargetValue (reverb); sDel.setTargetValue (delay); sDist.setTargetValue (dist);
    sStut.setTargetValue (stutter); sMaster.setTargetValue (masterGain);
    bpm = juce::jlimit (40.0, 300.0, bpm > 0 ? bpm : 120.0);
    const double stutHz = bpm / 15.0;                          // 1/16 de note, 8 Hz à 120 BPM
    const int dTime = juce::jlimit (1, (int) dl.size() - 1, (int) (0.75 * 60.0 / bpm * sr));   // croche pointée
    const float lpA = std::exp (-2.f * juce::MathConstants<float>::pi * 3200.f / (float) sr);
    if (playing) stutPhase = std::fmod (ppq * 4.0, 1.0);      // calé sur la grille de l'hôte

    auto* L = out.getWritePointer (0);
    auto* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    if (wet.getNumSamples() < n) wet.setSize (2, n, false, false, true);
    auto* wl = wet.getWritePointer (0); auto* wr = wet.getWritePointer (1);

    for (int i = 0; i < n; ++i)
    {
        const float d = sDist.getNextValue(), st = sStut.getNextValue(), dv = sDel.getNextValue(), rv = sRev.getNextValue();
        float x = mono[i];
        // distorsion (mêmes courbes que l'aperçu)
        const float k = 1.f + d * 40.f;
        x = x * (1.f - d * 0.6f) + std::tanh (k * x) / std::tanh (k) * d * 0.8f;
        // stutter : porte carrée
        const float sq = stutPhase < 0.5 ? 1.f : -1.f;
        x *= (1.f - st * 0.5f) + st * 0.5f * sq;
        stutPhase += stutHz / sr; if (stutPhase >= 1.0) stutPhase -= 1.0;
        // delay stéréo croisé avec passe-bas dans la boucle
        const int rIdx = (dIdx - dTime + (int) dl.size()) % (int) dl.size();
        const float fb = 0.2f + dv * 0.5f;
        dLpL = (1 - lpA) * dl[(size_t) rIdx] + lpA * dLpL;
        dLpR = (1 - lpA) * dr[(size_t) rIdx] + lpA * dLpR;
        dl[(size_t) dIdx] = x + dLpR * fb;
        dr[(size_t) dIdx] = dLpL * fb;
        dIdx = (dIdx + 1) % (int) dl.size();
        const float dw = dv * 0.7f;
        L[i] = x + dLpL * dw;
        if (R) R[i] = x + dLpR * dw;
        wl[i] = x * rv * 0.9f; wr[i] = x * rv * 0.9f;
    }
    // reverb (Freeverb, légère pour un PC modeste)
    {
        juce::dsp::AudioBlock<float> blk (wet); auto sub = blk.getSubBlock (0, (size_t) n);
        reverbL.process (juce::dsp::ProcessContextReplacing<float> (sub));
    }
    for (int i = 0; i < n; ++i) { L[i] += wl[i] * 0.35f; if (R) R[i] += wr[i] * 0.35f; }
    if (R)
    {
        juce::dsp::AudioBlock<float> blk (out); auto sub = blk.getSubBlock (0, (size_t) n).getSubsetChannelBlock (0, 2);
        comp.process (juce::dsp::ProcessContextReplacing<float> (sub));
    }
    for (int i = 0; i < n; ++i)
    {
        // niveau de sortie : -1,5 dB fixes (0.1.x × 0.9 → × 0.9 × 0.8414), puis le MASTER du compositeur
        const float g = sMaster.getNextValue() * 0.9f * 0.84139514f;
        L[i] = std::tanh (L[i] * g);
        if (R) R[i] = std::tanh (R[i] * g);
    }
}
}
