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
        t.assign ((size_t) size + 3, 0.f);
        for (int i = 0; i < size; ++i) t[(size_t) i + 1] = buf[(size_t) i];
        if (L == 0)
        {
            // niveau homogène d'une forme à l'autre (RMS 0,5) : le glissement de forme ne saute pas en volume
            double e = 0; for (int i = 1; i <= size; ++i) e += (double) t[(size_t) i] * t[(size_t) i];
            const double rms = std::sqrt (e / size);
            gain = rms > 1e-9 ? (float) (0.5 / rms) : 1.f;
        }
        for (int i = 1; i <= size; ++i) t[(size_t) i] *= gain;
        t[0] = t[(size_t) size];                                // points de garde pour l'interpolation cubique
        t[(size_t) size + 1] = t[1]; t[(size_t) size + 2] = t[2];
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
    sum += p.ksLvl;
    scale = 0.32f * vel / std::pow (juce::jmax (0.6f, sum), 0.7f) / std::sqrt ((float) nUni);
    menv = 0; mRel = false; lfoPh = 0; lpN = bpN1 = bpN2 = 0;

    // ---- corde pincée (Karplus-Strong accordé)
    // boucle = D échantillons + passe-tout de Thiran (retard fractionnaire d) + filtre de boucle à 2 points (retard S)
    // → période exacte sr/f0 : la corde est juste (même règle que le reste : la4 = 440 Hz).
    ksLen = 0;
    if (p.ksLvl > 0.001f)
    {
        ksS = (float) juce::jmap ((double) juce::jlimit (0.f, 1.f, p.ksBright), 0.5, 0.1);
        const double N = sr / f0 - ksS;
        int D = (int) std::floor (N - 0.5);
        double d = N - D;                                         // 0,5 … 1,5 : passe-tout bien conditionné
        if (D >= 4 && D < ksMax - 2)
        {
            ksLen = D; ksPos = 0;
            ksAp = (float) ((1.0 - d) / (1.0 + d)); ksApX = ksApY = ksPrev = ksOut = 0.f;
            // perte par période pour tomber à -60 dB en ksDecay secondes (les notes aiguës s'éteignent un peu plus vite)
            const double dec = juce::jmax (0.08, (double) p.ksDecay) * std::pow (261.63 / juce::jmax (40.0, f0), 0.25);
            ksG = (float) std::pow (10.0, -3.0 / (dec * f0));
            // excitation : bruit adouci (vélocité → brillance), puis peigne de position de pincement
            const float bright = juce::jlimit (0.05f, 1.f, 0.25f + 0.75f * p.ksBright * (0.6f + 0.4f * vel));
            float lp = 0.f, lp2 = 0.f, mean = 0.f;
            for (int i = 0; i < D; ++i) { lp += bright * (noise() - lp); lp2 += bright * (lp - lp2); ks[(size_t) i] = lp2; mean += lp2; }
            mean /= (float) D;
            const int pk = juce::jlimit (1, D - 1, (int) (p.ksPick * D));
            for (int i = D - 1; i >= 0; --i) ks[(size_t) i] = (ks[(size_t) i] - mean) - (i >= pk ? (ks[(size_t) (i - pk)] - mean) : 0.f);
            // lissage circulaire (1 à 3 passes selon la brillance) : l'attaque garde son « pincé » sans pointe de bruit
            const int passes = 1 + (int) std::lround ((1.f - p.ksBright) * 2.f);
            for (int ps = 0; ps < passes; ++ps)
            {
                float prev = ks[(size_t) (D - 1)];
                for (int i = 0; i < D; ++i) { const float c = ks[(size_t) i]; ks[(size_t) i] = 0.5f * (c + prev); prev = c; }
            }
            // niveau réglé sur la moyenne (RMS 0,3) puis crêtes arrondies : facteur de crête maîtrisé, pas de claquement
            double e = 0; for (int i = 0; i < D; ++i) e += (double) ks[(size_t) i] * ks[(size_t) i];
            const float rms = (float) std::sqrt (e / D);
            const float norm = rms > 1e-7f ? 0.3f / rms : 0.f;
            for (int i = 0; i < D; ++i) ks[(size_t) i] = 0.8f * std::tanh (ks[(size_t) i] * norm / 0.8f);
        }
    }

    // ---- formants (voyelles a, é, i, o, ou ; la voyelle se lit en fondu entre deux voisines)
    for (int k = 0; k < 3; ++k) { fm_[k] = {}; fs_[k] = {}; }
    if (p.formMix > 0.001f)
    {
        static const double F[5][3] { { 800, 1150, 2900 }, { 400, 1700, 2600 }, { 300, 2200, 3000 }, { 450, 800, 2830 }, { 325, 700, 2530 } };
        const double v = juce::jlimit (0.0, 3.999, (double) p.formVowel);
        const int i0 = (int) v; const double fr = v - i0;
        const double amp[3] { 1.0, 0.63, 0.32 };
        for (int k = 0; k < 3; ++k)
        {
            const double f = juce::jmin (0.42 * sr, F[i0][k] + fr * (F[i0 + 1][k] - F[i0][k]));
            fG[k] = std::tan (juce::MathConstants<double>::pi * f / sr);
            fAmp[k] = amp[k];
        }
        fK = 1.0 / juce::jlimit (1.5, 20.0, (double) p.formQ);
    }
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
    const double lfoFade = p.lfoDelay > 0.f ? juce::jmin (1.0, t / (double) p.lfoDelay) : 1.0;
    const double l = p.lfoRate > 0 ? std::sin (twoPi * lfoPh) * lfoFade : 0.0;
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
    // corde pincée (mono, au centre : elle ne suit ni l'unisson ni la hauteur ponctuelle)
    if (ksLen > 0)
    {
        const float y = ks[(size_t) ksPos];
        const float lpv = (1.f - ksS) * y + ksS * ksPrev; ksPrev = y;   // filtre de boucle (retard ksS)
        const float ap = ksAp * (lpv - ksApY) + ksApX;                   // passe-tout de Thiran (retard fractionnaire)
        ksApX = lpv; ksApY = ap;
        ks[(size_t) ksPos] = ap * ksG;
        ksPos = (ksPos + 1 == ksLen) ? 0 : ksPos + 1;
        ksOut = y;
        // ×2,6 : une corde pincée perd vite ses harmoniques hautes ; son niveau moyen rejoint celui des autres oscillateurs
        m += y * p.ksLvl * std::sqrt ((double) nUni) * 2.6;
    }
    // formants : (1 - mix)·direct + mix·somme de 3 passe-bande, gain compensé
    if (p.formMix > 0.001f)
    {
        double fm = 0, fsd = 0;
        for (int k = 0; k < 3; ++k) { fm += fAmp[k] * fm_[k].bp (m, fG[k], fK); fsd += fAmp[k] * fs_[k].bp (s, fG[k], fK); }
        const double c = 1.6;
        m = (1.0 - p.formMix) * m + p.formMix * fm * c;
        s = (1.0 - p.formMix) * s + p.formMix * fsd * c;
    }
    mid += (float) (m * scale);
    side += (float) (s * scale);
}
}
