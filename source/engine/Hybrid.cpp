#include "Hybrid.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>

namespace kmh
{
namespace
{
    constexpr double twoPi = 6.283185307179586;
    inline double cents (double c) { return std::pow (2.0, c / 1200.0); }

    // indice de modulation maximal pour que la première bande latérale hors limite reste sous -50 dB
    double pmCap (double carrier, double modFreq, double sr)
    {
        const int K = (int) juce::jlimit (0.0, 40.0, std::floor ((0.45 * sr - carrier) / juce::jmax (1.0, modFreq)));
        double fact = 1; for (int k = 2; k <= K + 1; ++k) fact *= k;
        return 2.0 * std::pow (0.003 * fact, 1.0 / (K + 1));
    }

    std::vector<float> harmonicsOf (int w)
    {
        std::vector<float> a (1024, 0.f);
        const double pi = juce::MathConstants<double>::pi;
        for (int h = 1; h <= 1024; ++h)
        {
            double v = 0;
            switch (w)
            {
                case wSine:   v = h == 1 ? 1.0 : 0.0; break;
                case wTri:    v = (h % 2) ? (((h - 1) / 2) % 2 ? -1.0 : 1.0) / (double) (h * h) : 0.0; break;
                case wSaw:    v = 1.0 / h; break;
                case wSquare: v = (h % 2) ? 1.0 / h : 0.0; break;
                case wPulse:  v = std::sin (pi * h * 0.25) / h; break;
                case wOrgan:  v = h == 1 ? 1.0 : h == 2 ? 0.7 : h == 3 ? 0.5 : h == 4 ? 0.45 : h == 6 ? 0.3 : h == 8 ? 0.25 : 0.0; break;
                case wBright: v = (1.0 / h) * (1.0 + 1.5 * std::exp (-((h - 5.0) * (h - 5.0)) / 8.0)); break;
                case wHollow: v = (h % 2) ? 1.0 / std::pow ((double) h, 1.5) : 0.1 / (double) (h * h); break;
                case wGlass:  v = h == 1 ? 1.0 : h == 2 ? 0.25 : h == 3 ? 0.35 : h == 5 ? 0.18 : h == 7 ? 0.08 : 0.0; break;
                default: break;
            }
            a[(size_t) (h - 1)] = (float) v;
        }
        return a;
    }
}

void WaveTable::buildFromHarmonics (const std::vector<float>& amps)
{
    juce::dsp::FFT fft (12);                                   // 4096 points
    std::vector<float> buf ((size_t) size * 2);
    float gain = 1.f;
    for (int L = 0; L < levels; ++L)
    {
        const int maxH = juce::jmin ((int) amps.size(), 1024 >> L);
        std::fill (buf.begin(), buf.end(), 0.f);
        for (int h = 1; h <= maxH; ++h)
        {
            // sinus pur à l'harmonique h : partie imaginaire négative
            buf[(size_t) (2 * h)] = 0.f;
            buf[(size_t) (2 * h + 1)] = -amps[(size_t) (h - 1)] * (float) size * 0.5f;
        }
        fft.performRealOnlyInverseTransform (buf.data());
        auto& t = lv[(size_t) L];
        t.assign ((size_t) size + 1, 0.f);
        for (int i = 0; i < size; ++i) t[(size_t) i] = buf[(size_t) i];
        if (L == 0)
        {
            // niveau homogène d'une forme à l'autre (RMS 0,5) : le glissement de forme ne saute pas en volume
            double e = 0; for (int i = 0; i < size; ++i) e += (double) t[(size_t) i] * t[(size_t) i];
            const double rms = std::sqrt (e / size);
            gain = rms > 1e-9 ? (float) (0.5 / rms) : 1.f;
        }
        for (int i = 0; i < size; ++i) t[(size_t) i] *= gain;
        t[(size_t) size] = t[0];                                // point de garde pour l'interpolation
    }
}

WaveBank::WaveBank()
{
    for (int w = 0; w < numBuiltinWaves; ++w) tables[(size_t) w].buildFromHarmonics (harmonicsOf (w));
}

const WaveBank& WaveBank::get() { static const WaveBank b; return b; }

const char* WaveBank::name (int w)
{
    static const char* n[] { "Sinus", "Triangle", "Scie", "Carré", "Pulse", "Orgue", "Brillant", "Creux", "Verre" };
    return w == wPartials ? "Son déposé" : n[juce::jlimit (0, (int) numBuiltinWaves - 1, w)];
}

// ===================== Voix hybride =====================
void HybridCore::start (const HybParams& hp, const WaveTable* partials, double freq, double sampleRate, float velocity, juce::uint32 seed)
{
    p = hp; sr = sampleRate; f0 = freq; vel = velocity; rng = seed | 1u;
    const auto& bank = WaveBank::get();
    auto tbl = [&] (int w) -> const WaveTable* { return (w == wPartials && partials != nullptr) ? partials : &bank.table (w == wPartials ? wSaw : w); };

    // unisson : voix centrale juste, les autres symétriques (±d, ±2d) et panoramiquées de part et d'autre
    nUni = juce::jlimit (1, maxUni, p.uniVoices | 1);
    uniRatio[0] = 1.0; uniPan[0] = 0.f;
    for (int k = 1, i = 1; k <= (nUni - 1) / 2; ++k)
    {
        const double c = p.uniDetune * k / juce::jmax (1, (nUni - 1) / 2);
        const float pan = p.uniWidth * (float) k / (float) juce::jmax (1, (nUni - 1) / 2);
        uniRatio[i] = cents (c);  uniPan[i++] = pan;
        uniRatio[i] = cents (-c); uniPan[i++] = -pan;
    }
    for (int u = 0; u < nUni; ++u) { phA[u] = u == 0 ? 0.0 : (noise() + 1) * 0.5; phB[u] = phA[u]; }

    // fréquence la plus haute atteinte (hauteur ponctuelle, vibrato, unisson) → niveau de table sans repliement
    const double reach = std::pow (2.0, juce::jmax (0.f, p.pitchAmt) / 12.0) * cents (std::abs (p.lfoVib)) * cents (p.uniDetune);
    const double fA = f0 * std::pow (2.0, p.a.oct) * cents (p.a.fine);
    const double fB = f0 * std::pow (2.0, p.b.oct) * p.b.ratio * cents (p.b.fine);
    incA = fA / sr; incB = fB / sr;
    tA = tbl (p.a.wave); tA2 = tbl (p.a.wave2); tB = tbl (p.b.wave); tB2 = tbl (p.b.wave2);
    lvA = WaveTable::levelFor (fA * reach, sr);
    lvB = WaveTable::levelFor (fB * reach, sr);
    // B module A : bande latérale bornée (un modulateur riche compte comme 3 fois sa fréquence)
    const double fBeff = fB * ((p.b.wave == wSine || p.b.wave == wTri) ? 1.0 : 3.0);
    pmMaxB = pmCap (fA * reach, fBeff * reach, sr);

    const double fS = f0 * std::pow (2.0, p.sub.oct);
    incSub = fS / sr; tSub = tbl (p.sub.wave); lvSub = WaveTable::levelFor (fS * reach, sr);
    if (fS < 18.0 || ! p.sub.on) p.sub.level = 0.f;

    pmMaxX = 1e9;
    for (size_t k = 0; k < p.x.size(); ++k)
    {
        auto& x = p.x[k];
        const double f = f0 * std::pow (2.0, x.oct) * x.ratio * cents (x.fine);
        incX[k] = f / sr; phX[k] = (noise() + 1) * 0.5;
        tX[k] = tbl (x.wave); lvX[k] = WaveTable::levelFor (f * reach, sr);
        ampX[k] = 1.f;
        decX[k] = (float) std::exp (-1.0 / (juce::jmax (0.003, (double) x.decay) * sr));
        if (! x.on || f > 0.45 * sr || f < 18.0) x.role = XRole::off;
        if (x.role == XRole::mod) pmMaxX = juce::jmin (pmMaxX, pmCap (fA * reach, f * reach, sr));
    }

    // niveau : somme des niveaux directs normalisée (le gain automatique du preset affine ensuite)
    float sum = p.a.level + p.b.level + p.sub.level;
    for (auto& x : p.x) if (x.role == XRole::octave || x.role == XRole::attack || x.role == XRole::air) sum += x.level;
    scale = 0.32f * vel / std::pow (juce::jmax (0.6f, sum), 0.7f) / std::sqrt ((float) nUni);
    menv = 0; mRel = false; lfoPh = 0; lpN = bpN1 = bpN2 = 0;
}

void HybridCore::release (double relTime) noexcept
{
    juce::ignoreUnused (relTime);
    mRel = true; mAtRel = menv; mRelStart = -1;   // l'instant exact est fixé au premier échantillon suivant
}

void HybridCore::process (double t, double gt, float& mid, float& side) noexcept
{
    juce::ignoreUnused (gt);
    // enveloppe de modulation
    if (! mRel)
    {
        if (t < p.mA) menv = t / juce::jmax (0.0005, (double) p.mA);
        else menv = p.mS + (1.0 - p.mS) * std::exp (-(t - p.mA) / juce::jmax (0.005, (double) p.mD));
    }
    else
    {
        if (mRelStart < 0) mRelStart = t;
        menv = mAtRel * std::exp (-(t - mRelStart) / juce::jmax (0.01, (double) p.mR / 3.0));
    }
    // LFO, hauteur ponctuelle (revient toujours sur la note jouée)
    const double l = p.lfoRate > 0 ? std::sin (twoPi * lfoPh) : 0.0;
    lfoPh += p.lfoRate / sr; if (lfoPh >= 1.0) lfoPh -= 1.0;
    double pr = 1.0;
    if (p.pitchAmt != 0.f) pr *= std::pow (2.0, p.pitchAmt * std::exp (-t / juce::jmax (0.003, (double) p.pitchTime)) / 12.0);
    if (p.lfoVib > 0.f) pr *= cents (p.lfoVib * l);

    const float morphA = juce::jlimit (0.f, 1.f, p.a.morph + p.morphEnv * (float) menv + p.lfoMorph * (float) l * 0.5f);
    const float morphB = p.b.morph;
    const double idxB = juce::jmin ((double) p.b.pm * menv, pmMaxB);

    // modulateurs supplémentaires (niveau direct nul)
    double xm = 0;
    for (size_t k = 0; k < p.x.size(); ++k)
    {
        auto& x = p.x[k];
        if (x.role != XRole::mod) continue;
        xm += juce::jmin ((double) x.pm * menv, pmMaxX) * tX[k]->read (lvX[k], phX[k]);
        phX[k] += incX[k] * pr; phX[k] -= std::floor (phX[k]);
    }

    double m = 0, s = 0;
    for (int u = 0; u < nUni; ++u)
    {
        float bv = tB->read (lvB, phB[u]);
        if (morphB > 0.f) bv += morphB * (tB2->read (lvB, phB[u]) - bv);
        const double off = (idxB * bv + xm) / twoPi;               // modulation de phase de A (en tours)
        float av = tA->read (lvA, phA[u] + off);
        if (morphA > 0.f) av += morphA * (tA2->read (lvA, phA[u] + off) - av);
        const double v = av * p.a.level + bv * p.b.level;
        m += v; s += v * uniPan[u];
        phA[u] += incA * uniRatio[u] * pr; phA[u] -= std::floor (phA[u]);
        phB[u] += incB * uniRatio[u] * pr; phB[u] -= std::floor (phB[u]);
    }

    // sub mono
    if (p.sub.level > 0.f)
    {
        m += tSub->read (lvSub, phSub) * p.sub.level * std::sqrt ((double) nUni);   // non divisé par l'unisson
        phSub += incSub * pr; phSub -= std::floor (phSub);
    }
    // renforts
    for (size_t k = 0; k < p.x.size(); ++k)
    {
        auto& x = p.x[k];
        switch (x.role)
        {
            case XRole::octave:
                m += tX[k]->read (lvX[k], phX[k]) * x.level * std::sqrt ((double) nUni);
                phX[k] += incX[k] * pr; phX[k] -= std::floor (phX[k]);
                break;
            case XRole::attack:
                if (ampX[k] > 1e-4f)
                {
                    m += tX[k]->read (lvX[k], phX[k]) * x.level * ampX[k] * std::sqrt ((double) nUni);
                    ampX[k] *= decX[k];
                    phX[k] += incX[k] * pr; phX[k] -= std::floor (phX[k]);
                }
                break;
            case XRole::air:
            {
                // souffle : bruit passe-bande doux autour de quelques kHz
                const float n = noise();
                lpN += 0.25f * (n - lpN);
                bpN1 += 0.02f * (lpN - bpN1);
                m += (lpN - bpN1) * x.level * 0.8f * std::sqrt ((double) nUni);
                break;
            }
            case XRole::mod: case XRole::off: break;
        }
    }
    mid += (float) (m * scale);
    side += (float) (s * scale);
}
}
