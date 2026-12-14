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

namespace
{
    struct BQ
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        double run (double x) noexcept { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        static BQ lp (double f, double q, double sr)
        {
            BQ b; const double w = juce::MathConstants<double>::twoPi * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w), a0 = 1 + al;
            b.b0 = (1 - c) / 2 / a0; b.b1 = (1 - c) / a0; b.b2 = (1 - c) / 2 / a0; b.a1 = -2 * c / a0; b.a2 = (1 - al) / a0; return b;
        }
        static BQ hp (double f, double q, double sr)
        {
            BQ b; const double w = juce::MathConstants<double>::twoPi * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w), a0 = 1 + al;
            b.b0 = (1 + c) / 2 / a0; b.b1 = -(1 + c) / a0; b.b2 = (1 + c) / 2 / a0; b.a1 = -2 * c / a0; b.a2 = (1 - al) / a0; return b;
        }
    };
}

void SampleData::build (const juce::AudioBuffer<float>& raw, double sampleRate, double rootHz)
{
    rate = sampleRate > 0 ? sampleRate : 44100.0;
    length = raw.getNumSamples();
    for (auto& l : level) l.clear();
    if (raw.getNumChannels() < 1 || length <= 64) { length = 0; return; }

    std::vector<double> x ((size_t) length);
    const float* src = raw.getReadPointer (0);
    double inPk = 0;
    for (int i = 0; i < length; ++i)
    {
        const double v = std::isfinite (src[i]) ? (double) src[i] : 0.0;     // NaN / Inf → 0
        x[(size_t) i] = v; inPk = juce::jmax (inPk, std::abs (v));
    }
    inputPeakDb = (float) juce::Decibels::gainToDecibels (inPk, -120.0);

    // 0.6.0 — module de nettoyage invisible : dé-écrêtage, dé-clic, débruitage, lissage du spectre
    cleanSample (x, rate, rootHz, cleanReport);

    // passe-haut 20 Hz (2e ordre) puis retrait du DC résiduel
    auto hp = BQ::hp (20.0, 0.7071, rate);
    double mean = 0;
    for (auto& v : x) { v = hp.run (v); mean += v; }
    mean /= (double) length;
    for (auto& v : x) v -= mean;

    // niveau : crête -5 dBFS (demande du 14/12/2026), +30 dB au maximum (sons très faibles)
    double pk = 0; for (auto v : x) pk = juce::jmax (pk, std::abs (v));
    if (pk < 1e-7) { length = 0; return; }
    const int win = juce::jmax (64, (int) (0.05 * rate)), hop = win / 2;
    std::vector<double> rmsW;
    for (int s = 0; s + win <= length; s += hop)
    {
        double e = 0; for (int i = s; i < s + win; ++i) e += x[(size_t) i] * x[(size_t) i];
        rmsW.push_back (std::sqrt (e / win));
    }
    double rmsSus = 0;
    if (! rmsW.empty())
    {
        const double top = *std::max_element (rmsW.begin(), rmsW.end());
        std::vector<double> loud; for (auto r : rmsW) if (r > top * 0.1) loud.push_back (r);
        std::sort (loud.begin(), loud.end());
        rmsSus = loud.empty() ? top : loud[(size_t) ((loud.size() - 1) * 3 / 4)];
    }
    const double g = juce::jmin (0.562341 / pk, 31.62);
    // gain de lecture du moteur : ramène les parties tenues à -18 dBFS RMS au plus (les grains et le mélange restent dosés comme avant)
    engineGain = rmsSus > 1e-9 ? (float) juce::jmin (1.0, 0.125893 / (rmsSus * g)) : 1.f;
    appliedGainDb = (float) juce::Decibels::gainToDecibels (g);

    // fondus 5 ms (cosinus) au début et à la fin
    const int fade = juce::jmin (length / 4, (int) (0.005 * rate));
    for (int i = 0; i < fade; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (i + 0.5) / fade);
        x[(size_t) i] *= w; x[(size_t) (length - 1 - i)] *= w;
    }

    level[0].resize ((size_t) length);
    for (int i = 0; i < length; ++i) level[0][(size_t) i] = (float) (x[(size_t) i] * g);

    // niveaux filtrés : Butterworth 6e ordre appliqué aller-retour (phase nulle)
    static constexpr double qs[3] { 0.5176, 0.7071, 1.9319 };
    std::vector<double> y (x.size());
    for (int i = 0; i < length; ++i) y[(size_t) i] = level[0][(size_t) i];
    for (int k = 1; k < numLevels; ++k)
    {
        const double fc = 0.45 * rate / std::pow (2.0, k);
        for (int pass = 0; pass < 2; ++pass)
            for (auto q : qs)
            {
                auto f = BQ::lp (fc, q, rate);
                if (pass == 0) for (int i = 0; i < length; ++i) y[(size_t) i] = f.run (y[(size_t) i]);
                else for (int i = length - 1; i >= 0; --i) y[(size_t) i] = f.run (y[(size_t) i]);
            }
        level[(size_t) k].resize ((size_t) length);
        for (int i = 0; i < length; ++i) level[(size_t) k][(size_t) i] = (float) y[(size_t) i];
    }
}

SoundParams SoundParams::fromVar (const juce::var& p)
{
    SoundParams s;
    const int gm = (int) num (p, "generator_module", 1.f);
    s.module = gm == 3 && p.getProperty ("hyb", juce::var()).isObject() ? 3 : gm == 2 ? 2 : 1;
    s.sampleMode = s.module != 3 && p.getProperty ("mode", "synth").toString() == "sample";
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

    s.grainPan = juce::jlimit (0.f, 1.f, num (p, "grainPan", 0.f));
    s.reverseProb = juce::jlimit (0.f, 0.5f, num (p, "reverse", 0.f));

    s.res = juce::jlimit (0.5f, 2.4f, num (p, "res", 0.6f));
    s.fEnv = juce::jlimit (-3.f, 5.f, num (p, "fEnv", 0.f));
    s.fDecay = juce::jlimit (0.01f, 10.f, num (p, "fDecay", 0.6f));
    s.fSustain = juce::jlimit (0.f, 1.f, num (p, "fSustain", 0.f));
    s.fVel = juce::jlimit (0.f, 3.f, num (p, "fVel", 0.f));
    s.fLfoRate = juce::jlimit (0.f, 12.f, num (p, "fLfoRate", 0.f));
    s.fLfoDepth = juce::jlimit (0.f, 2.f, num (p, "fLfoDepth", 0.f));

    if (auto* arr = p.getProperty ("hidden", juce::var()).getArray())
    {
        size_t k = 0;
        for (auto& h : *arr)
        {
            if (k >= s.hidden.size()) break;
            const auto role = h.getProperty ("role", "").toString();
            Hidden o;
            o.role = role == "sub" ? HiddenRole::sub : role == "harm" ? HiddenRole::harm : role == "pair" ? HiddenRole::pair
                   : role == "motion" ? HiddenRole::motion : HiddenRole::off;
            o.level = juce::jlimit (0.f, 0.25f, num (h, "lvl", 0.f));
            o.ratio = juce::jlimit (0.25f, 4.f, num (h, "r", 1.f));
            o.detune = juce::jlimit (0.f, 30.f, num (h, "det", 0.f));
            o.rate = juce::jlimit (0.01f, 8.f, num (h, "rate", 0.3f));
            o.width = juce::jlimit (0.f, 1.f, num (h, "w", 0.f));
            if (o.level <= 0.0005f) o.role = HiddenRole::off;
            s.hidden[k++] = o;
        }
    }

    if (auto* hp = p.getProperty ("hyb", juce::var()).getDynamicObject())
    {
        const juce::var hv (hp);
        auto waveOf = [] (const juce::var& v, int def)
        {
            if (v.isString()) return v.toString() == "partials" ? (int) wPartials : def;
            return (int) v == (int) wPartials ? (int) wPartials : juce::jlimit (0, (int) numBuiltinWaves - 1, (int) v);
        };
        auto osc = [&] (const juce::var& o, HybOsc& d, bool defOn)
        {
            if (! o.isObject()) { d.on = false; return; }
            d.on = (bool) o.getProperty ("on", defOn);
            d.wave = waveOf (o.getProperty ("w", 0), 0); d.wave2 = waveOf (o.getProperty ("w2", d.wave), d.wave);
            d.morph = juce::jlimit (0.f, 1.f, num (o, "m", 0.f));
            d.oct = juce::jlimit (-3, 3, (int) num (o, "oct", 0.f));
            d.fine = juce::jlimit (-50.f, 50.f, num (o, "fine", 0.f));
            d.ratio = juce::jlimit (0.25f, 12.f, num (o, "ratio", 1.f));
            d.level = d.on ? juce::jlimit (0.f, 1.5f, num (o, "lvl", 0.f)) : 0.f;
            d.pm = d.on ? juce::jlimit (0.f, 12.f, num (o, "pm", 0.f)) : 0.f;
        };
        osc (hv.getProperty ("a", {}), s.hyb.a, true);
        osc (hv.getProperty ("b", {}), s.hyb.b, false);
        osc (hv.getProperty ("sub", {}), s.hyb.sub, false);
        if (s.hyb.sub.oct == 0 && ! hv.getProperty ("sub", {}).hasProperty ("oct")) s.hyb.sub.oct = -1;
        if (auto* xa = hv.getProperty ("x", {}).getArray())
        {
            size_t k = 0;
            for (auto& xo : *xa)
            {
                if (k >= s.hyb.x.size()) break;
                auto& x = s.hyb.x[k++];
                const auto r = xo.getProperty ("role", "").toString();
                x.role = r == "octave" ? XRole::octave : r == "attack" ? XRole::attack : r == "mod" ? XRole::mod : r == "air" ? XRole::air : XRole::off;
                x.on = (bool) xo.getProperty ("on", true);
                x.wave = waveOf (xo.getProperty ("w", 0), 0);
                x.oct = juce::jlimit (-3, 3, (int) num (xo, "oct", 0.f));
                x.ratio = juce::jlimit (0.25f, 12.f, num (xo, "ratio", 1.f));
                x.fine = juce::jlimit (-50.f, 50.f, num (xo, "fine", 0.f));
                x.level = juce::jlimit (0.f, 1.f, num (xo, "lvl", 0.f));
                x.pm = juce::jlimit (0.f, 8.f, num (xo, "pm", 0.f));
                x.decay = juce::jlimit (0.003f, 1.f, num (xo, "dec", 0.08f));
            }
        }
        const auto me = hv.getProperty ("menv", {});
        s.hyb.mA = juce::jlimit (0.0005f, 5.f, num (me, "a", 0.001f)); s.hyb.mD = juce::jlimit (0.005f, 10.f, num (me, "d", 0.3f));
        s.hyb.mS = juce::jlimit (0.f, 1.f, num (me, "s", 0.2f));       s.hyb.mR = juce::jlimit (0.01f, 10.f, num (me, "r", 0.3f));
        s.hyb.morphEnv = juce::jlimit (-1.f, 1.f, num (hv, "morphEnv", 0.f));
        const auto pi = hv.getProperty ("pitch", {});
        s.hyb.pitchAmt = juce::jlimit (-24.f, 24.f, num (pi, "amt", 0.f)); s.hyb.pitchTime = juce::jlimit (0.003f, 2.f, num (pi, "t", 0.05f));
        const auto lf = hv.getProperty ("lfo", {});
        s.hyb.lfoRate = juce::jlimit (0.f, 12.f, num (lf, "rate", 0.f)); s.hyb.lfoVib = juce::jlimit (0.f, 40.f, num (lf, "vib", 0.f));
        s.hyb.lfoMorph = juce::jlimit (0.f, 1.f, num (lf, "morph", 0.f));
        const auto un = hv.getProperty ("uni", {});
        s.hyb.uniVoices = juce::jlimit (1, 5, (int) num (un, "n", 1.f)) | 1;
        s.hyb.uniDetune = juce::jlimit (0.f, 40.f, num (un, "det", 0.f)); s.hyb.uniWidth = juce::jlimit (0.f, 1.f, num (un, "w", 0.f));
        s.hyb.lfoDelay = juce::jlimit (0.f, 4.f, num (lf, "delay", 0.f));
        const auto kv = hv.getProperty ("ks", {});
        s.hyb.ksLvl = juce::jlimit (0.f, 1.5f, num (kv, "lvl", 0.f)); s.hyb.ksDecay = juce::jlimit (0.05f, 12.f, num (kv, "dec", 1.5f));
        s.hyb.ksBright = juce::jlimit (0.f, 1.f, num (kv, "bright", 0.5f)); s.hyb.ksPick = juce::jlimit (0.02f, 0.5f, num (kv, "pick", 0.2f));
        const auto fo = hv.getProperty ("form", {});
        s.hyb.formMix = juce::jlimit (0.f, 1.f, num (fo, "mix", 0.f)); s.hyb.formVowel = juce::jlimit (0.f, 4.f, num (fo, "v", 0.f));
        s.hyb.formQ = juce::jlimit (1.5f, 20.f, num (fo, "q", 6.f));
        s.hyb.usesPartials = s.hyb.a.wave == wPartials || s.hyb.a.wave2 == wPartials || s.hyb.b.wave == wPartials;
    }
    if (auto* sa = p.getProperty ("slots", juce::var()).getArray())
    {
        size_t k = 0;
        for (auto& so : *sa)
        {
            if (k >= s.slots.size()) break;
            auto& d = s.slots[k++];
            const auto t = so.getProperty ("t", "").toString();
            d.type = t == "chorus" ? 1 : t == "flanger" ? 2 : t == "doubler" ? 3 : t == "room" ? 4 : 0;
            d.on = d.type != 0 && (bool) so.getProperty ("on", true);
            d.mix = juce::jlimit (0.f, 1.f, num (so, "mix", 0.3f));
            d.p1 = juce::jlimit (0.f, 1.f, num (so, "p1", 0.5f));
            d.p2 = juce::jlimit (0.f, 1.f, num (so, "p2", 0.5f));
        }
    }

    s.exciteLen = juce::jlimit (0.001f, 0.2f, num (p, "exciteLen", 0.01f));
    s.exciteTone = juce::jlimit (200.f, 18000.f, num (p, "exciteTone", 4000.f));
    s.bow = juce::jlimit (0.f, 1.f, num (p, "bow", 0.f));

    if (auto* ao = p.getProperty ("arp", juce::var()).getDynamicObject())
    {
        const juce::var av (ao);
        s.arp.on = (bool) av.getProperty ("on", false);
        const int dv = (int) num (av, "div", 4.f);
        s.arp.div = (dv == 2 || dv == 3 || dv == 4 || dv == 6 || dv == 8) ? dv : 4;   // pas par temps (6 = triolets de double)
        s.arp.pattern = juce::jlimit (0, 4, (int) num (av, "pat", 0.f));
        s.arp.octaves = juce::jlimit (1, 3, (int) num (av, "oct", 1.f));
        s.arp.gate = juce::jlimit (0.1f, 0.95f, num (av, "gate", 0.6f));
        s.arp.swing = juce::jlimit (0.f, 0.4f, num (av, "swing", 0.f));
    }
    if (auto* eo = p.getProperty ("eq", juce::var()).getDynamicObject())
    {
        const juce::var ev (eo);
        s.eqHp = juce::jlimit (15.f, 400.f, num (ev, "hp", 20.f));
        s.eqMud = juce::jlimit (-6.f, 0.f, num (ev, "mud", 0.f));
        s.eqAir = juce::jlimit (-4.f, 3.f, num (ev, "air", 0.f));
    }
    s.tail = juce::jlimit (0.f, 1.f, num (p, "tail", 0.6f));
    const auto fx = p.getProperty ("fx", juce::var());
    s.fxReverb = num (fx, "reverb", 0.4f); s.fxDelay = num (fx, "delay", 0.2f);
    s.fxDist = num (fx, "dist", 0.f);      s.fxStutter = num (fx, "stutter", 0.f);
    s.engineVersion = (int) num (p, "engine", 2.f);
    if (s.engineVersion < 3)
    {
        // presets d'avant la 0.3.0 : distorsion des presets réduite de 5 points (demande du 06/12/2026)
        s.fxDist = juce::jmax (0.f, s.fxDist - 0.05f);
    }
    s.fxDist = juce::jlimit (0.f, 1.f, s.fxDist);
    s.sat = juce::jlimit (0.f, 0.5f, s.sat);
    return s;
}
}
