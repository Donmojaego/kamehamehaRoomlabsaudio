#include "Preset.h"

namespace kmh
{
static float num (const juce::var& o, const char* key, float def)
{
    const auto v = o.getProperty (key, juce::var());
    if (v.isDouble() || v.isInt() || v.isInt64() || v.isBool())
    {
        const double d = (double) v;
        if (std::isfinite (d)) return (float) d;
    }
    return def;
}

SoundParams SoundParams::fromVar (const juce::var& p)
{
    SoundParams s;
    s.module = (int) num (p, "generator_module", 1.f) == 2 ? 2 : 1;
    s.sampleMode = p.getProperty ("mode", "synth").toString() == "sample";
    s.algo = p.getProperty ("algo", "").toString();
    if (s.module == 2 && s.algo != "fm" && s.algo != "modal") s.algo = "fm";

    if (auto* arr = p.getProperty ("partials", juce::var()).getArray())
        for (auto& q : *arr)
            s.partials.push_back ({ juce::jlimit (0.1f, 64.f, num (q, "r", 1.f)), juce::jlimit (0.f, 4.f, num (q, "a", 0.f)) });
    if (s.partials.empty()) s.partials.push_back ({ 1.f, 1.f });
    if (s.partials.size() > 12) s.partials.resize (12);

    if (auto* arr = p.getProperty ("modes", juce::var()).getArray())
        for (auto& q : *arr)
            s.modes.push_back ({ juce::jlimit (0.1f, 64.f, num (q, "r", 1.f)), juce::jlimit (0.f, 4.f, num (q, "a", 0.f)), juce::jlimit (0.02f, 20.f, num (q, "t", 1.f)) });
    if (s.modes.size() > 12) s.modes.resize (12);
    if (s.module == 2 && s.algo == "modal" && s.modes.empty())
        for (auto& q : s.partials) s.modes.push_back ({ q.r, q.a, 1.5f });

    s.detune = num (p, "detune", 8.f);  s.layerMix = num (p, "layerMix", 0.4f);
    s.morph = num (p, "morph", 0.f);    s.vibrato = num (p, "vibrato", 0.f);  s.sat = num (p, "sat", 0.f);
    if (auto* mr = p.getProperty ("morphRates", juce::var()).getArray())
        for (int i = 0; i < juce::jmin (3, mr->size()); ++i) s.morphRates[i] = (float) (double) (*mr)[i];
    s.attack = juce::jlimit (0.001f, 5.f, num (p, "attack", 0.01f));
    s.decay = juce::jlimit (0.02f, 20.f, num (p, "decay", 1.f));
    s.sustain = juce::jlimit (0.f, 1.f, num (p, "sustain", 0.7f));
    s.release = juce::jlimit (0.01f, 10.f, num (p, "release", 1.f));
    s.cutoff = juce::jlimit (200.f, 20000.f, num (p, "cutoff", 8000.f));
    s.root = juce::jlimit (20.f, 8000.f, num (p, "root", 261.63f));

    s.grain = juce::jlimit (0.01f, 0.5f, num (p, "grain", 0.15f));
    s.density = juce::jlimit (2.f, 80.f, num (p, "density", 20.f));
    s.spray = num (p, "spray", 0.2f); s.pos = num (p, "pos", 0.3f); s.drift = num (p, "drift", 0.05f);
    s.driftRate = num (p, "driftRate", 0.1f); s.jitter = num (p, "jitter", 0.f); s.body = num (p, "body", 0.2f);

    s.modRatio = juce::jlimit (0.1f, 32.f, num (p, "modRatio", 1.f));
    s.index = juce::jlimit (0.f, 20.f, num (p, "index", 2.f));
    s.indexSustain = juce::jlimit (0.f, 1.f, num (p, "indexSustain", 0.3f));
    s.indexDecay = juce::jlimit (0.01f, 10.f, num (p, "indexDecay", 0.5f));
    s.mod2 = num (p, "mod2", 0.f); s.sub = num (p, "sub", 0.f);

    s.exciteLen = juce::jlimit (0.001f, 0.2f, num (p, "exciteLen", 0.01f));
    s.exciteTone = juce::jlimit (200.f, 18000.f, num (p, "exciteTone", 4000.f));
    s.bow = juce::jlimit (0.f, 1.f, num (p, "bow", 0.f));

    const auto fx = p.getProperty ("fx", juce::var());
    s.fxReverb = num (fx, "reverb", 0.4f); s.fxDelay = num (fx, "delay", 0.2f);
    s.fxDist = num (fx, "dist", 0.f);      s.fxStutter = num (fx, "stutter", 0.f);
    return s;
}
}
