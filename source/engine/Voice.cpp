#include "Voice.h"
#include <cmath>

namespace kmh
{
namespace
{
    constexpr double twoPi = 6.283185307179586;
    struct SineTable
    {
        static constexpr int N = 4096;
        float v[N + 1];
        SineTable() { for (int i = 0; i <= N; ++i) v[i] = (float) std::sin (twoPi * i / N); }
        inline float operator() (double phase) const noexcept     // phase en tours
        {
            const double x = (phase - std::floor (phase)) * N;
            const int i = (int) x; const float f = (float) (x - i);
            return v[i] + f * (v[i + 1] - v[i]);
        }
    };
    const SineTable& sine() { static const SineTable t; return t; }
    inline double centsToRatio (double c) { return std::pow (2.0, c / 1200.0); }
}

Voice::Biquad Voice::makeBandpass (double f, double q, double sr)
{
    // RBJ « constant 0 dB peak gain », identique au BiquadFilter "bandpass" de Web Audio
    Biquad b; const double w0 = twoPi * f / sr, alpha = std::sin (w0) / (2.0 * q), a0 = 1.0 + alpha;
    b.b0 = alpha / a0; b.b1 = 0; b.b2 = -alpha / a0; b.a1 = -2.0 * std::cos (w0) / a0; b.a2 = (1.0 - alpha) / a0;
    return b;
}

Voice::Biquad Voice::makeLowpass (double f, double q, double sr)
{
    Biquad b; const double w0 = twoPi * juce::jmin (f, sr * 0.45) / sr, alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0), a0 = 1.0 + alpha;
    b.b0 = (1 - c) / 2 / a0; b.b1 = (1 - c) / a0; b.b2 = (1 - c) / 2 / a0; b.a1 = -2 * c / a0; b.a2 = (1 - alpha) / a0;
    return b;
}

void Voice::setupAdditive (const std::vector<Partial>& parts, float scale)
{
    float sum = 0; for (auto& q : parts) sum += q.a;
    const float norm = scale * velocity / std::pow (sum + 1e-6f, 0.75f);
    const double ny = sr * 0.45;
    percussivePartials = p.isPercussive();
    for (int layer = 0; layer < 2; ++layer)
    {
        const float mix = layer == 0 ? 1.f : p.layerMix;
        for (size_t i = 0; i < parts.size() && numOsc < (int) osc.size(); ++i)
        {
            const auto& q = parts[i];
            const double f = freq * q.r;
            if (f > ny || f < 15) continue;
            const bool fund = std::abs (q.r - 1.f) < 0.03f;
            if (layer == 1 && fund) continue;                 // la fondamentale reste juste
            auto& o = osc[(size_t) numOsc++];
            const double det = layer == 1 ? ((i % 2) ? 1.0 : -1.0) * p.detune : 0.0;
            o.inc = f * centsToRatio (det) / sr;
            o.phase = rand01();
            o.amp = q.a * norm * mix;
            o.cur = o.amp;
            o.lfo = (int) (i % 3);
            o.morphAmp = percussivePartials ? 0.f : o.amp * p.morph;
            const double tau = juce::jmax (0.05, (double) p.decay / (1.0 + q.r * 0.35)) / 2.5;
            o.decayCoef = percussivePartials ? (float) std::exp (-1.0 / (tau * sr)) : 1.f;
        }
    }
}

void Voice::start (int n, float vel, const SoundParams& params, const juce::AudioBuffer<float>* smp,
                   double sampleSourceRate, double sampleRate, juce::uint32 seed)
{
    p = params; sample = smp; srcRate = sampleSourceRate > 0 ? sampleSourceRate : sampleRate;
    sr = sampleRate; note = n; velocity = vel; rng = seed | 1u;
    freq = 440.0 * std::pow (2.0, (n - 69) / 12.0);
    t = 0; active = true; released = false; numOsc = 0; numModes = 0; granular = false;
    env = 0; inAttack = true; envTarget = 1;
    for (auto& g : grains) g.on = false;
    carPh[0] = carPh[1] = modPh[0] = modPh[1] = m2Ph = subPh = 0;
    svfIc1 = svfIc2 = 0;

    // passe-bas de sortie (Q 0.6 comme l'aperçu) et saturation
    svfG = std::tan (juce::MathConstants<double>::pi * juce::jmin ((double) p.cutoff, sr * 0.45) / sr);
    svfK = 1.0 / 0.6;
    satK = p.sat > 0 ? 1.f + p.sat * 6.f : 0.f;
    satNorm = satK > 0 ? 1.f / std::tanh (satK) : 1.f;

    if (p.module == 2)
    {
        if (p.algo == "modal")
        {
            float sum = 0; for (auto& m : p.modes) sum += m.a; sum += 1e-6f;
            const double ny = sr * 0.45, L = p.exciteLen;
            for (auto& m : p.modes)
            {
                if (numModes >= (int) modes.size()) break;
                const double f = freq * m.r;
                if (f > ny || f < 20) continue;
                const double q = juce::jlimit (5.0, 2500.0, juce::MathConstants<double>::pi * f * m.t), bw = f / q;
                auto& r = modes[(size_t) numModes++];
                r.bp = makeBandpass (f, q, sr);
                // gains calibrés par mesure (un bruit bref de durée L à travers un passe-bande sonne à ≈ 0,01·bw·√L)
                r.ig = (float) (1.0 / (0.01 * bw * std::sqrt (L)));
                r.bg = (float) (0.17 / std::sqrt (2.0 * bw / (3.0 * sr)));
                r.sg = (float) (1.0 / (0.01 * bw * std::sqrt (0.15)));
                r.out = 0.55f * vel * (m.a / sum);
            }
            tone = makeLowpass (p.exciteTone, 0.7071, sr);
            smpPos = 0;
            smpRate = juce::jlimit (0.25, 4.0, freq / p.root) * srcRate / sr;
        }
        autoStopAt = p.isPercussive() ? p.attack + p.decay * 6.0 + 1.0 : 1e9;
    }
    else
    {
        const bool useSample = p.sampleMode && sample != nullptr && sample->getNumSamples() > 64;
        if (! useSample) setupAdditive (p.partials, p.sampleMode ? 0.3f : 0.32f);
        else
        {
            std::vector<Partial> body (p.partials.begin(), p.partials.begin() + (std::ptrdiff_t) juce::jmin<size_t> (3, p.partials.size()));
            setupAdditive (body, 0.3f * p.body);
            granular = true;
            grainRateBase = freq / p.root * srcRate / sr;
            grainAmp = 0.55f * vel / std::sqrt (juce::jmax (1.f, p.density * p.grain));
            nextGrainIn = 0; grainEndAt = 1e9;
        }
        autoStopAt = p.isPercussive() ? p.attack + p.decay * 4.0 + 1.0 : 1e9;
    }
    relTime = p.release;
}

void Voice::release (bool fast)
{
    if (! active) return;
    released = true; inAttack = false;
    relTime = fast ? 0.03 : p.release;
    envTarget = 0;
    envCoef = std::exp (-1.0 / (juce::jmax (0.002, relTime / 4.0) * sr));
    if (granular) grainEndAt = t + relTime * 1.2;
}

void Voice::spawnGrain()
{
    if (sample == nullptr) return;
    for (auto& g : grains)
    {
        if (g.on) continue;
        const double rate = grainRateBase * centsToRatio ((rand01() * 2 - 1) * p.jitter);
        const double gs = p.grain * (0.8 + rand01() * 0.4);
        double pos = p.pos + std::sin (t * p.driftRate * twoPi) * p.drift + (rand01() * 2 - 1) * p.spray;
        pos = juce::jlimit (0.0, 1.0, pos);
        const double srcLen = sample->getNumSamples();
        const double need = gs * sr * rate;
        g.pos = pos * juce::jmax (0.0, srcLen - need - 2);
        g.rate = rate; g.len = juce::jmax (8, (int) (gs * sr)); g.age = 0; g.amp = grainAmp; g.on = true;
        return;
    }
}

void Voice::render (float* out, int numSamples, double blockStartTime)
{
    if (! active) return;
    const auto& S = sine();
    const double dt = 1.0 / sr;
    const float* src = sample != nullptr ? sample->getReadPointer (0) : nullptr;
    const int srcLen = sample != nullptr ? sample->getNumSamples() : 0;
    const bool m2 = p.module == 2, fm = m2 && p.algo == "fm", modal = m2 && p.algo == "modal";
    const double attackCoefSus = std::exp (-1.0 / (juce::jmax (0.005, p.decay / 3.0) * sr));

    for (int i = 0; i < numSamples; ++i)
    {
        const double gt = blockStartTime + i * dt;           // temps global (LFO partagés)
        // ---- enveloppe
        if (inAttack)
        {
            env = juce::jmin (1.0, t / juce::jmax (0.001, (double) p.attack));
            if (t >= p.attack)
            {
                inAttack = false; env = 1.0;
                if (p.sustain > 0)            { envTarget = p.sustain; envCoef = attackCoefSus; }
                else if (m2)                  { envTarget = 0;          envCoef = attackCoefSus; }
                else                          { envTarget = 1;          envCoef = 0; }
            }
        }
        else env = envTarget + (env - envTarget) * envCoef;

        const double vib = p.vibrato > 0 ? centsToRatio (p.vibrato * std::sin (twoPi * 5.2 * gt)) : 1.0;
        double s = 0;

        if (! m2 || numOsc > 0)
        {
            for (int k = 0; k < numOsc; ++k)
            {
                auto& o = osc[(size_t) k];
                float a;
                if (percussivePartials) { a = o.cur; if (t >= p.attack) o.cur *= o.decayCoef; }
                else a = o.amp + o.morphAmp * (float) std::sin (twoPi * p.morphRates[o.lfo] * gt);
                s += a * S (o.phase);
                o.phase += o.inc * vib;
            }
        }
        if (granular && src != nullptr)
        {
            if (t < grainEndAt)
            {
                nextGrainIn -= dt;
                while (nextGrainIn <= 0) { spawnGrain(); nextGrainIn += (1.0 / p.density) * (0.7 + rand01() * 0.6); }
            }
            for (auto& g : grains)
            {
                if (! g.on) continue;
                const int ip = (int) g.pos;
                if (ip + 1 >= srcLen || g.age >= g.len) { g.on = false; continue; }
                const float fr = (float) (g.pos - ip);
                const float v = src[ip] + fr * (src[ip + 1] - src[ip]);
                const float half = g.len * 0.5f;
                const float e = g.age < half ? g.age / half : (g.len - g.age) / half;
                s += v * e * g.amp;
                g.pos += g.rate; ++g.age;
            }
        }
        if (fm)
        {
            const double idx = t < p.attack ? 1.0 : p.indexSustain + (1.0 - p.indexSustain) * std::exp (-(t - p.attack) / p.indexDecay);
            for (int L = 0; L < 2; ++L)
            {
                const double mix = L == 0 ? 1.0 : p.layerMix;
                double mf = freq * p.modRatio * (L == 1 ? centsToRatio (p.detune) : 1.0);
                if (p.mod2 > 0) { mf += freq * p.mod2 * 0.7 * S (m2Ph); }
                const double dev = p.index * freq * p.modRatio * idx;
                const double cf = freq * vib + dev * S (modPh[L]);
                s += 0.2 * velocity * mix * S (carPh[L]);
                carPh[L] += cf * dt; modPh[L] += mf * dt;
                carPh[L] -= std::floor (carPh[L]); modPh[L] -= std::floor (modPh[L]);
            }
            if (p.mod2 > 0) { m2Ph += freq * p.mod2 * dt; m2Ph -= std::floor (m2Ph); }
            if (p.sub > 0) { s += 0.3 * velocity * p.sub * S (subPh); subPh += freq * 0.5 * dt; subPh -= std::floor (subPh); }
        }
        if (modal)
        {
            const double n = tone.process (nextNoise());
            const double imp = t < 0.001 ? 1.0 : std::exp (-(t - 0.001) / p.exciteLen);
            const double bowLvl = p.bow * juce::jmin (1.0, t / juce::jmax (0.02, (double) p.attack));
            double sm = 0;
            if (p.sampleMode && src != nullptr)
            {
                const int ip = (int) smpPos;
                if (ip + 1 < srcLen) { const double fr = smpPos - ip; sm = 0.03 * (src[ip] + fr * (src[ip + 1] - src[ip])); smpPos += smpRate; }
            }
            const double ni = n * imp, nb = n * bowLvl;
            for (int k = 0; k < numModes; ++k)
            {
                auto& r = modes[(size_t) k];
                s += r.out * r.bp.process (ni * r.ig + nb * r.bg + sm * r.sg);
            }
        }

        // ---- enveloppe, saturation, passe-bas
        double y = s * env;
        if (satK > 0) y = std::tanh (satK * y) * satNorm;
        const double v3 = y - svfIc2, v1 = (svfIc1 + svfG * v3) / (1.0 + svfG * (svfG + svfK)), v2 = svfIc2 + svfG * v1;
        svfIc1 = 2 * v1 - svfIc1; svfIc2 = 2 * v2 - svfIc2;
        out[i] += (float) v2;
        t += dt;
    }

    if (! std::isfinite (svfIc1) || ! std::isfinite (svfIc2)) { active = false; return; }
    if ((released && env < 1e-4) || t > autoStopAt) active = false;
}
}
