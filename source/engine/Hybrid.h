#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <memory>
#include <vector>

namespace kmh
{
// ===================== Tables d'ondes à bande limitée =====================
// Chaque forme est construite par addition d'harmoniques (FFT inverse), en 11 niveaux :
// niveau i = au plus 1024 >> i harmoniques. À la lecture, on prend le niveau dont la dernière
// harmonique reste sous 0,45·fs pour la fréquence la plus haute atteinte par la note → pas de repliement.
struct WaveTable
{
    static constexpr int size = 4096, levels = 11;
    std::array<std::vector<float>, levels> lv;
    void buildFromHarmonics (const std::vector<float>& amps);         // amps[h-1] = amplitude de l'harmonique h
    static int levelFor (double maxFreq, double sampleRate) noexcept
    {
        const double maxH = 0.45 * sampleRate / juce::jmax (1.0, maxFreq);
        for (int i = 0; i < levels; ++i) if ((double) (1024 >> i) <= maxH) return i;
        return levels - 1;
    }
    // 0.5.0 : interpolation cubique d'Hermite (4 points) au lieu de linéaire → harmoniques hautes plus nettes,
    // moins de bruit d'interpolation. Table de taille+3 : t[0] = dernier point, puis size points, puis 2 points de garde.
    inline float read (int level, double phase) const noexcept
    {
        const float* t = lv[(size_t) level].data();
        const double x = (phase - std::floor (phase)) * size;
        const int i = juce::jmin ((int) x, size - 1); const float f = (float) (x - i);
        const float y0 = t[i], y1 = t[i + 1], y2 = t[i + 2], y3 = t[i + 3];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + y1;
    }
};

enum Wave { wSine = 0, wTri, wSaw, wSquare, wPulse, wOrgan, wBright, wHollow, wGlass, numBuiltinWaves, wPartials = 99 };

// Banque partagée (construite une fois, hors du fil audio)
class WaveBank
{
public:
    static const WaveBank& get();
    const WaveTable& table (int w) const noexcept { return tables[(size_t) juce::jlimit (0, (int) numBuiltinWaves - 1, w)]; }
    static const char* name (int w);
private:
    WaveBank();
    std::array<WaveTable, numBuiltinWaves> tables;
};

// ===================== Paramètres du moteur hybride (Module 3) =====================
struct HybOsc
{
    bool on = false;
    int wave = wSine, wave2 = wSine;   // la forme glisse de wave vers wave2 selon « morph »
    float morph = 0.f;                  // 0 … 1
    int oct = 0;                        // -3 … +3 octaves
    float fine = 0.f;                   // cents (-50 … +50) — 0 pour A : la note jouée reste juste
    float ratio = 1.f;                  // multiplicateur harmonique (B, modulateurs)
    float level = 0.f;                  // niveau direct (B peut être à 0 et moduler quand même)
    float pm = 0.f;                     // profondeur de modulation de phase vers A (indice, radians)
};

enum class XRole { off = 0, octave, attack, mod, air };
struct HybExtra
{
    XRole role = XRole::off;
    bool on = false;
    int wave = wSine, oct = 1;
    float ratio = 1.f, fine = 0.f, level = 0.f, pm = 0.f, decay = 0.08f;
};

struct HybParams
{
    HybOsc a, b, sub;
    std::array<HybExtra, 4> x {};
    // enveloppe de modulation (profondeur PM, déplacement de forme) — distincte de l'enveloppe de volume
    float mA = 0.001f, mD = 0.3f, mS = 0.2f, mR = 0.3f;
    float morphEnv = 0.f;              // part de l'enveloppe de modulation sur la forme de A
    // hauteur ponctuelle : départ décalé qui revient sur la note jouée
    float pitchAmt = 0.f, pitchTime = 0.05f;
    // LFO : vibrato (cents), mouvement de forme
    float lfoRate = 0.f, lfoVib = 0.f, lfoMorph = 0.f;
    // unisson (voix centrale juste, autres réparties symétriquement)
    int uniVoices = 1; float uniDetune = 0.f, uniWidth = 0.f;
    float lfoDelay = 0.f;              // 0.5.0 : le vibrato / mouvement arrive progressivement (s)
    // 0.5.0 : corde pincée (Karplus-Strong accordé : retard + passe-tout de Thiran + filtre de boucle)
    float ksLvl = 0.f, ksDecay = 1.5f, ksBright = 0.5f, ksPick = 0.2f;
    // 0.5.0 : formants (voyelles / corps d'instrument) : sax électronique, cordes, voix
    float formMix = 0.f, formVowel = 0.f, formQ = 6.f;
    bool usesPartials = false;          // A ou B utilisent la forme tirée du son déposé
};
}

namespace kmh
{
// ===================== Cœur d'une voix hybride =====================
// A (porteuse) ← modulation de phase par B (même si le niveau direct de B est à 0) et par un éventuel
// renfort « mod » ; sub mono ; renforts octave / attaque / souffle ; unisson symétrique (voix centrale juste).
class HybridCore
{
public:
    void start (const HybParams& hp, const WaveTable* partials, double freq, double sampleRate, float velocity, juce::uint32 seed);
    void release (double relTime) noexcept;
    // produit un échantillon (mid, side) avant l'enveloppe de volume de la voix
    void process (double t, double gt, float& mid, float& side) noexcept;
private:
    static constexpr int maxUni = 5;
    const WaveTable* tA = nullptr; const WaveTable* tA2 = nullptr; const WaveTable* tB = nullptr; const WaveTable* tB2 = nullptr;
    const WaveTable* tSub = nullptr;
    std::array<const WaveTable*, 4> tX {};
    int lvA = 0, lvB = 0, lvSub = 0; std::array<int, 4> lvX {};
    HybParams p; double sr = 44100, f0 = 440; float vel = 1.f;
    double phA[maxUni] {}, phB[maxUni] {}, incA = 0, incB = 0, uniRatio[maxUni] {}; float uniPan[maxUni] {}; int nUni = 1;
    double phSub = 0, incSub = 0;
    std::array<double, 4> phX {}, incX {}; std::array<float, 4> ampX {}, decX {};
    double pmMaxB = 0, pmMaxX = 0;            // indices bornés (anti-repliement, comme la FM)
    double lfoPh = 0;
    // enveloppe de modulation
    double menv = 0; bool mRel = false; double mRelStart = 0, mAtRel = 0, mRelTime = 0.3;
    juce::uint32 rng = 1;
    float noise() noexcept { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (float) ((double) rng / 4294967295.0 * 2.0 - 1.0); }
    float lpN = 0, bpN1 = 0, bpN2 = 0;        // souffle filtré
    float scale = 0.3f;
    // corde pincée
    static constexpr int ksMax = 4096;
    std::array<float, ksMax> ks {}; int ksLen = 0, ksPos = 0; float ksG = 0.f, ksS = 0.5f, ksAp = 0.f, ksApX = 0.f, ksApY = 0.f, ksPrev = 0.f, ksOut = 0.f;
    // formants (3 passe-bande, mid et side)
    struct Bp { double ic1 = 0, ic2 = 0; inline double bp (double x, double g, double k) noexcept {
        const double v3 = x - ic2, v1 = (ic1 + g * v3) / (1.0 + g * (g + k)), v2 = ic2 + g * v1;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; return v1 * k; } };
    Bp fm_[3], fs_[3]; double fG[3] {}, fK = 0.2, fAmp[3] {};
};
}
