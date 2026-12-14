#include "SampleClean.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>

namespace kmh
{
namespace
{
    // courbe d'Hermite entre x[a-1] et x[b+1] (pentes prises juste à l'extérieur) : valeur au rang k (a ≤ k ≤ b)
    inline double hermite (const std::vector<double>& x, int a, int b, int k)
    {
        const double p0 = x[(size_t) (a - 1)], p1 = x[(size_t) (b + 1)];
        const double m0 = x[(size_t) (a - 1)] - x[(size_t) (a - 2)], m1 = x[(size_t) (b + 2)] - x[(size_t) (b + 1)];
        const double L = b - a + 2, t = (k - a + 1) / L, t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * L * m0 + (-2 * t3 + 3 * t2) * p1 + (t3 - t2) * L * m1;
    }

    // ---------- 1. dé-écrêtage
    void declip (std::vector<double>& x, CleanReport& rep)
    {
        const int n = (int) x.size();
        double P = 0; for (auto v : x) P = std::max (P, std::abs (v));
        if (P < 1e-6) return;
        const double thr = 0.985 * P;
        for (int i = 2; i < n - 3; ++i)
        {
            if (std::abs (x[(size_t) i]) < thr) continue;
            const bool pos = x[(size_t) i] > 0;
            int j = i;
            while (j + 1 < n - 2 && std::abs (x[(size_t) (j + 1)]) >= thr && (x[(size_t) (j + 1)] > 0) == pos) ++j;
            const int run = j - i + 1;
            // un vrai écrêtage contient un plateau : au moins 3 valeurs identiques (à 1e-5 près) au sommet, où la courbe
            // arrive avec sa pente. Le sommet naturel d'un son (jamais 3 valeurs identiques au-dessus de ~25 Hz) ou le
            // plateau d'un carré / d'une impulsion (arrivée par un saut de presque 2·P) ne sont pas des écrêtages
            double hi = 0;
            for (int k = i; k <= j; ++k) hi = std::max (hi, std::abs (x[(size_t) k]));
            int plateau = 0;
            for (int k = i; k <= j; ++k) if (std::abs (x[(size_t) k]) >= hi - 1e-5 * P) ++plateau;
            const bool flat = plateau >= 3;
            const bool edge = std::abs (x[(size_t) i] - x[(size_t) (i - 1)]) > 0.5 * P || std::abs (x[(size_t) (j + 1)] - x[(size_t) j]) > 0.5 * P;
            if (run >= 3 && run <= 400 && flat && ! edge)
            {
                for (int k = i; k <= j; ++k)
                {
                    double v = hermite (x, i, j, k);
                    const double mag = std::min (2.5 * P, std::max (std::abs (v), std::abs (x[(size_t) k])));   // jamais sous le plateau
                    x[(size_t) k] = pos ? mag : -mag;
                }
                ++rep.clippedRuns;
            }
            i = j;
        }
    }

    // ---------- 2. dé-clic (impulsions isolées ; les attaques et les formes d'onde à arêtes répétées sont épargnées)
    void declick (std::vector<double>& x, double sr, CleanReport& rep)
    {
        const int n = (int) x.size();
        if (n < 4096) return;
        std::vector<double> d2 ((size_t) n, 0.0);
        for (int i = 1; i < n - 1; ++i) d2[(size_t) i] = std::abs (x[(size_t) (i + 1)] - 2 * x[(size_t) i] + x[(size_t) (i - 1)]);
        // échelle locale robuste : médiane de |d2| par blocs de 1024 (fenêtre de 4096)
        const int B = 1024, nb = (n + B - 1) / B;
        std::vector<double> scale ((size_t) nb), tmp;
        double P = 0; for (auto v : x) P = std::max (P, std::abs (v));
        for (int b = 0; b < nb; ++b)
        {
            const int s = std::max (0, b * B - 1536), e = std::min (n, b * B + B + 1536);
            tmp.assign (d2.begin() + s, d2.begin() + e);
            std::nth_element (tmp.begin(), tmp.begin() + (long) tmp.size() / 2, tmp.end());
            scale[(size_t) b] = 1.4826 * tmp[tmp.size() / 2] + 1e-6 * P + 1e-12;
        }
        // candidats regroupés en zones
        struct Zone { int a, b; };
        std::vector<Zone> zones;
        for (int i = 3; i < n - 3; ++i)
        {
            if (d2[(size_t) i] <= 10.0 * scale[(size_t) (i / B)] || d2[(size_t) i] < 2e-4 * P) continue;
            if (! zones.empty() && i - zones.back().b <= 8) zones.back().b = i;
            else zones.push_back ({ i, i });
        }
        const int W = std::max (32, (int) (0.005 * sr)), dens = (int) (0.09 * sr);
        size_t lo = 0;
        for (size_t z = 0; z < zones.size(); ++z)
        {
            // densité : plus de 3 zones à ± 90 ms = arêtes de la forme d'onde (scie, carré…) → pas des clics
            while (zones[lo].b < zones[z].a - dens) ++lo;
            size_t hi = z; while (hi + 1 < zones.size() && zones[hi + 1].a <= zones[z].b + dens) ++hi;
            if (hi - lo + 1 > 3) continue;
            const int a = zones[z].a - 3, b = zones[z].b + 3;
            if (b - a + 1 > 48 || a < W + 2 || b > n - W - 3) continue;
            double eb = 0, ea = 0;
            for (int k = a - W; k < a; ++k) eb += x[(size_t) k] * x[(size_t) k];
            for (int k = b + 1; k <= b + W; ++k) ea += x[(size_t) k] * x[(size_t) k];
            if (ea > 3.0 * eb + 1e-10 * W) continue;                    // le son démarre ici : attaque, on n'y touche pas
            double dev = 0;
            std::vector<double> rep2 ((size_t) (b - a + 1));
            for (int k = a; k <= b; ++k) { rep2[(size_t) (k - a)] = hermite (x, a, b, k); dev = std::max (dev, std::abs (rep2[(size_t) (k - a)] - x[(size_t) k])); }
            if (dev < 6.0 * scale[(size_t) (a / B)]) continue;
            for (int k = a; k <= b; ++k) x[(size_t) k] = rep2[(size_t) (k - a)];
            ++rep.clicksFixed;
        }
    }

    // ---------- 3 + 4. débruitage et lissage du spectre (TFCT 2048, recouvrement 75 %, fenêtres racine de Hann)
    void spectral (std::vector<double>& x, double sr, double root, CleanReport& rep)
    {
        const int n = (int) x.size();
        if (n < 4096 || n > (int) (sr * 40)) return;
        constexpr int order = 11, N = 1 << order, H = N / 4, K = N / 2 + 1;
        juce::dsp::FFT fft (order);
        std::vector<float> win ((size_t) N);
        for (int i = 0; i < N; ++i) win[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N));
        const int padded = n + 2 * N, frames = (padded - N) / H + 1;
        std::vector<float> in ((size_t) padded, 0.f);
        for (int i = 0; i < n; ++i) in[(size_t) (i + N)] = (float) x[(size_t) i];
        std::vector<float> P ((size_t) frames * K), buf ((size_t) N * 2);
        std::vector<double> fe ((size_t) frames, 0.0);
        for (int f = 0; f < frames; ++f)
        {
            std::fill (buf.begin(), buf.end(), 0.f);
            for (int i = 0; i < N; ++i) buf[(size_t) i] = in[(size_t) (f * H + i)] * win[(size_t) i];
            fft.performRealOnlyForwardTransform (buf.data());
            for (int k = 0; k < K; ++k)
            {
                const float re = buf[(size_t) (2 * k)], im = buf[(size_t) (2 * k + 1)], p = re * re + im * im;
                P[(size_t) f * K + k] = p; fe[(size_t) f] += p;
            }
        }
        const double feMax = *std::max_element (fe.begin(), fe.end());
        if (feMax <= 0) return;
        std::vector<int> act; for (int f = 0; f < frames; ++f) if (fe[(size_t) f] > feMax * 1e-4) act.push_back (f);
        if (act.size() < 8) return;

        // profil de bruit (10e centile par fréquence) et niveau typique (médiane)
        std::vector<float> noise ((size_t) K), med ((size_t) K), col (act.size());
        double sN = 0, sM = 0;
        for (int k = 0; k < K; ++k)
        {
            for (size_t j = 0; j < act.size(); ++j) col[j] = P[(size_t) act[j] * K + k];
            // 10e centile ÷ 0,105 = puissance moyenne d'un bruit (loi exponentielle des bins d'un bruit fenêtré)
            std::nth_element (col.begin(), col.begin() + (long) col.size() / 10, col.end()); noise[(size_t) k] = col[col.size() / 10] / 0.105f;
            std::nth_element (col.begin(), col.begin() + (long) col.size() / 2, col.end());  med[(size_t) k] = col[col.size() / 2];
        }
        // le souffle est large bande : médiane glissante sur ± 24 bins → les harmoniques tenues ne sont jamais prises pour du bruit
        {
            std::vector<float> sm ((size_t) K), w;
            for (int k = 0; k < K; ++k)
            {
                const int a = std::max (0, k - 24), b = std::min (K - 1, k + 24);
                w.assign (noise.begin() + a, noise.begin() + b + 1);
                std::nth_element (w.begin(), w.begin() + (long) w.size() / 2, w.end());
                sm[(size_t) k] = std::min (noise[(size_t) k], w[w.size() / 2]);
            }
            noise.swap (sm);
        }
        for (int k = 0; k < K; ++k) { sN += noise[(size_t) k]; sM += med[(size_t) k]; }
        // si le « bruit » est le son lui-même (pluie, souffle tenu), on ne débruite pas ; idem si le fond est inaudible
        // débruitage seulement si le son dépasse nettement son fond (> 15 dB) : un son de pluie / souffle, dont le bruit
        // est la matière, n'est pas touché ; un fond déjà inaudible (< -70 dB) non plus
        const bool doDen = sN > 0 && feMax / sN > 31.6 && sN / feMax > 1e-7;
        juce::ignoreUnused (sM);
        std::vector<float> G ((size_t) frames * K, 1.f), prev ((size_t) K, 1.f), g ((size_t) K);
        double cutAcc = 0; long cutN = 0;
        if (doDen)
        {
            for (int f = 0; f < frames; ++f)
            {
                for (int k = 0; k < K; ++k)
                {
                    const float p = std::max (P[(size_t) f * K + k], 1e-20f);
                    g[(size_t) k] = std::max (0.25f, 1.f - 1.5f * noise[(size_t) k] / p);     // au plus -12 dB
                }
                for (int k = 0; k < K; ++k)
                {
                    float v = (g[(size_t) std::max (0, k - 1)] + g[(size_t) k] + g[(size_t) std::min (K - 1, k + 1)]) / 3.f;
                    if (v < prev[(size_t) k]) v = 0.7f * prev[(size_t) k] + 0.3f * v;               // retombée lente : pas de « bruit musical »
                    prev[(size_t) k] = v; G[(size_t) f * K + k] = v;
                    if (fe[(size_t) f] > feMax * 1e-4) { cutAcc += v; ++cutN; }
                }
            }
            rep.denoised = true;
            rep.noiseCutDb = cutN ? (float) (20.0 * std::log10 (std::max (1e-6, cutAcc / cutN))) : 0.f;
        }

        // spectre moyen (après débruitage), lissé ; niveau de référence = moyenne locale (± 1 octave) et moyenne générale
        std::vector<double> L ((size_t) K, 0.0);
        for (int f : act) for (int k = 0; k < K; ++k) L[(size_t) k] += (double) P[(size_t) f * K + k] * G[(size_t) f * K + k] * G[(size_t) f * K + k];
        const double bin = sr / N;
        std::vector<double> cum ((size_t) K + 1, 0.0);
        for (int k = 0; k < K; ++k) cum[(size_t) k + 1] = cum[(size_t) k] + L[(size_t) k];
        const double minBw = std::max (150.0, root > 20 ? root * 3.0 : 0.0);
        std::vector<double> S ((size_t) K, -200.0);
        for (int k = 1; k < K; ++k)
        {
            const double f = k * bin, half = std::max (f * (std::pow (2.0, 1.0 / 6.0) - 1.0), minBw * 0.5);
            const int a = std::max (1, (int) ((f - half) / bin)), b = std::min (K - 1, (int) ((f + half) / bin));
            S[(size_t) k] = 10.0 * std::log10 ((cum[(size_t) b + 1] - cum[(size_t) a]) / (b - a + 1) + 1e-30);
        }
        // moyenne générale (pondérée en octaves) entre 60 Hz et 16 kHz
        double gm = 0, gw = 0;
        for (int k = 1; k < K; ++k) { const double f = k * bin; if (f < 60 || f > 16000) continue; gm += S[(size_t) k] / k; gw += 1.0 / k; }
        if (gw <= 0) return;
        gm /= gw;
        std::vector<double> cw ((size_t) K + 1, 0.0), cs ((size_t) K + 1, 0.0);
        for (int k = 1; k < K; ++k) { cw[(size_t) k + 1] = cw[(size_t) k] + 1.0 / k; cs[(size_t) k + 1] = cs[(size_t) k] + S[(size_t) k] / k; }
        cw[1] = cw[0]; cs[1] = cs[0];
        std::vector<double> cut ((size_t) K, 0.0);
        for (int k = 1; k < K; ++k)
        {
            const double f = k * bin;
            if (f < 80 || f > 18000) continue;
            const int a = std::max (1, k / 2), b = std::min (K - 1, k * 2);
            const double R = (cs[(size_t) b + 1] - cs[(size_t) a]) / std::max (1e-12, cw[(size_t) b + 1] - cw[(size_t) a]);
            // référence : niveau moyen du sample autour de cette zone (± 1 octave) ; au-dessus de 2 kHz, aussi le niveau
            // moyen général du sample (là où le son « accroche ») — en dessous, la pente naturelle du son est respectée
            const double ref = f >= 2000 ? std::min (R, gm) : R;
            double c = S[(size_t) k] - ref - 5.0;
            if (root > 20 && f > root / 1.25 && f < root * 1.25) c = 0;           // la fondamentale est protégée
            double cap = 8.0;
            if (f < 250 || (root > 20 && f < root * 4.5)) cap = 2.5;              // le corps du son (grave, premières harmoniques) reste plein
            cut[(size_t) k] = std::clamp (c, 0.0, cap);
        }
        // courbe de correction adoucie (± 3 %)
        std::vector<double> cc ((size_t) K + 1, 0.0);
        for (int k = 0; k < K; ++k) cc[(size_t) k + 1] = cc[(size_t) k] + cut[(size_t) k];
        std::vector<float> eq ((size_t) K, 1.f);
        bool any = false; int zonesN = 0; bool inZone = false; double mx = 0;
        for (int k = 1; k < K; ++k)
        {
            const double f = k * bin, half = std::max (bin, f * 0.03);
            const int a = std::max (1, (int) ((f - half) / bin)), b = std::min (K - 1, (int) ((f + half) / bin));
            const double c = (cc[(size_t) b + 1] - cc[(size_t) a]) / (b - a + 1);
            eq[(size_t) k] = (float) std::pow (10.0, -c / 20.0);
            if (c > 0.3) { any = true; mx = std::max (mx, c); if (! inZone) ++zonesN; inZone = true; } else inZone = false;
        }
        rep.eqMaxCutDb = (float) -mx; rep.eqBands = zonesN;
        if (! doDen && ! any) return;

        // resynthèse : gains (débruitage × lissage), addition-recouvrement
        std::vector<float> out ((size_t) padded, 0.f);
        // facteur d'échelle de l'aller-retour FFT mesuré (indépendant de la convention de JUCE)
        float rt = 1.f;
        {
            std::fill (buf.begin(), buf.end(), 0.f); buf[3] = 1.f;
            fft.performRealOnlyForwardTransform (buf.data()); fft.performRealOnlyInverseTransform (buf.data());
            rt = std::abs (buf[3]) > 1e-9f ? 1.f / buf[3] : 1.f;
        }
        for (int f = 0; f < frames; ++f)
        {
            std::fill (buf.begin(), buf.end(), 0.f);
            for (int i = 0; i < N; ++i) buf[(size_t) i] = in[(size_t) (f * H + i)] * win[(size_t) i];
            fft.performRealOnlyForwardTransform (buf.data());
            for (int k = 0; k < K; ++k)
            {
                const float gk = G[(size_t) f * K + k] * eq[(size_t) k];
                buf[(size_t) (2 * k)] *= gk; buf[(size_t) (2 * k + 1)] *= gk;
            }
            fft.performRealOnlyInverseTransform (buf.data());
            for (int i = 0; i < N; ++i) out[(size_t) (f * H + i)] += buf[(size_t) i] * rt * win[(size_t) i] * 0.5f;   // Σ fenêtre² = 2
        }
        for (int i = 0; i < n; ++i) x[(size_t) i] = out[(size_t) (i + N)];
    }
}

void cleanSample (std::vector<double>& x, double sampleRate, double rootHz, CleanReport& rep)
{
    rep = {};
    if (x.size() < 256) return;
    declip (x, rep);
    declick (x, sampleRate, rep);
    spectral (x, sampleRate, rootHz, rep);
}
}
