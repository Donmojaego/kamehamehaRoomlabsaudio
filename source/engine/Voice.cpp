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

    // oscillateurs à bande limitée (polyBLEP) pour les oscillateurs cachés
    inline double blep (double t, double dt) noexcept
    {
        if (t < dt)       { t /= dt; return t + t - t * t - 1.0; }
        if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
        return 0.0;
    }
    inline double sawBL (double ph, double dt) noexcept { return 2.0 * ph - 1.0 - blep (ph, dt); }
    inline double pulseBL (double ph, double dt, double pw) noexcept
    {
        double ph2 = ph + 1.0 - pw; ph2 -= std::floor (ph2);
        return (ph < pw ? 1.0 : -1.0) + blep (ph, dt) - blep (ph2, dt);
    }
    inline double tri (double ph) noexcept { return 1.0 - 4.0 * std::abs (ph - 0.5); }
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

Voice::Biquad Voice::makeHighpass (double f, double q, double sr)
{
    Biquad b; const double w0 = twoPi * juce::jlimit (5.0, sr * 0.45, f) / sr, alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0), a0 = 1.0 + alpha;
    b.b0 = (1 + c) / 2 / a0; b.b1 = -(1 + c) / a0; b.b2 = (1 + c) / 2 / a0; b.a1 = -2 * c / a0; b.a2 = (1 - alpha) / a0;
    return b;
}

Voice::Biquad Voice::makePeak (double f, double q, double gainDb, double sr)
{
    Biquad b; const double A = std::pow (10.0, gainDb / 40.0), w0 = twoPi * juce::jmin (f, sr * 0.45) / sr, alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0);
    const double a0 = 1 + alpha / A;
    b.b0 = (1 + alpha * A) / a0; b.b1 = -2 * c / a0; b.b2 = (1 - alpha * A) / a0; b.a1 = -2 * c / a0; b.a2 = (1 - alpha / A) / a0;
    return b;
}

void Voice::setupAdditive (const Partial* parts, size_t numParts, float scale)
{
    const auto& p = *prm;
    float sum = 0; for (size_t i = 0; i < numParts; ++i) sum += parts[i].a;
    const float norm = scale * velocity / std::pow (sum + 1e-6f, 0.75f);
    const double ny = sr * 0.45;
    percussivePartials = p.isPercussive();
    for (int layer = 0; layer < 2; ++layer)
    {
        const float mix = layer == 0 ? 1.f : p.layerMix;
        for (size_t i = 0; i < numParts && numOsc < (int) osc.size(); ++i)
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
            // fondu des partiels proches de Nyquist (pas d'apparition/disparition brutale en jouant dans l'aigu)
            const float nyFade = (float) juce::jlimit (0.0, 1.0, (ny - f) / (ny * 0.1));
            o.amp = q.a * norm * mix * nyFade;
            o.cur = o.amp;
            o.lfo = (int) (i % 3);
            o.morphAmp = percussivePartials ? 0.f : o.amp * p.morph;
            const double tau = juce::jmax (0.05, (double) p.decay / (1.0 + q.r * 0.35)) / 2.5;
            o.decayCoef = percussivePartials ? (float) std::exp (-1.0 / (tau * sr)) : 1.f;
        }
    }
}

void Voice::setupHidden()
{
    const auto& p = *prm;
    numHid = 0;
    float total = 0;
    for (auto& h : p.hidden)
    {
        if (h.role == HiddenRole::off || h.level <= 0.0005f) continue;
        const double f = freq * h.ratio;
        if (f < 18.0 || f > sr * 0.4) continue;                      // trop grave ou trop aigu : inactif (0 CPU)
        auto& o = hid[(size_t) numHid++];
        o.role = h.role; o.width = h.width; o.cur = 1.f;
        o.soft = f > 5000.0;                                         // dans l'aigu : formes douces (pas de repliement)
        const double det = h.role == HiddenRole::pair ? juce::jmax (2.0, (double) h.detune) : 0.0;
        o.inc[0] = f * centsToRatio (det) / sr;
        o.inc[1] = f * centsToRatio (-det) / sr;                     // symétrique : la note centrale reste juste
        o.ph[0] = rand01(); o.ph[1] = rand01();
        o.lfoInc = h.rate / sr; o.lfoPh = rand01();
        o.amp = h.level * 0.3f * velocity;
        total += h.level;
    }
    // budget de niveau : le moteur principal laisse un peu de place quand des couches cachées sont actives
    mainScale = 1.f / (1.f + total * 1.4f);
    hidDecay = (p.module == 1 && p.isPercussive())
             ? (float) std::exp (-1.0 / (juce::jmax (0.05, (double) p.decay) / 2.0 * sr)) : 1.f;
}

void Voice::start (int n, float vel, const SoundParams& params, const SampleData* smp, double sampleRate, juce::uint32 seed, const WaveTable* partials)
{
    preview = false;
    // vol d'une note qui sonne encore : sa dernière sortie s'éteint en douceur
    if (active) { stealY = lastY; stealYs = lastYs; } else stealY = stealYs = 0;
    stealCoef = std::exp (-1.0 / (0.003 * sampleRate));
    lastY = lastYs = 0;
    prm = &params; sample = (smp != nullptr && smp->ok()) ? smp : nullptr;
    const auto& p = params;
    isFm = p.module == 2 && p.algo == "fm"; isModal = p.module == 2 && p.algo == "modal";
    sr = sampleRate; note = n; velocity = vel; rng = seed | 1u;
    freq = 440.0 * std::pow (2.0, (n - 69) / 12.0);
    t = 0; active = true; released = false; numOsc = 0; numModes = 0; numHid = 0; granular = false; fmIndexMax = 1e9;
    dcX[0] = dcX[1] = dcY[0] = dcY[1] = 0; dcR = 1.0 - juce::MathConstants<double>::twoPi * 10.0 / sampleRate;
    env = 0; inAttack = true; envTarget = 1; vGain = 1.f; mainScale = 1.f;
    for (auto& g : grains) g.on = false;
    carPh[0] = carPh[1] = modPh[0] = modPh[1] = m2Ph = subPh = 0;
    fMid = {}; fSide = {}; fCount = 0; fEnvVal = 0; fEnvAtRelease = 0; relStart = 0;
    lfoPhase0 = rand01();
    fK = 1.0 / juce::jmax (0.5, (double) p.res);
    fComp = 1.0 / (1.0 + juce::jmax (0.0, (double) p.res - 0.7) * 0.45);     // résonance auto-limitée
    updateFilter (0);

    hybrid = p.module == 3;
    if (hybrid)
    {
        // Module 3 : la voix principale suit la note MIDI (la4 = 440 Hz), les couches cachées sont celles du moteur hybride
        hyb.start (p.hyb, partials, freq, sr, vel, seed ^ 0x9e3779b9u);
        numHid = 0; mainScale = 1.f;
        autoStopAt = p.isPercussive() ? p.attack + p.decay * 6.0 + 1.0 : 1e9;
        relTime = p.release;
        return;
    }
    setupHidden();

    if (p.module == 2)
    {
        if (isModal)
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
            smpRate = sample != nullptr ? juce::jlimit (0.25, 4.0, freq / p.root) * sample->rate / sr : 1.0;
        }
        else
        {
            // FM : on compte les bandes latérales qui tiennent sous 0,45·fs (K) et on borne l'indice pour que
            // la première bande qui dépasserait reste sous -50 dB (J_{K+1}(I) ≈ (I/2)^(K+1) / (K+1)!) → pas de repliement
            const double fm = freq * p.modRatio * (1.0 + p.mod2 * 0.7);
            const int K = (int) juce::jlimit (0.0, 40.0, std::floor ((0.45 * sr - freq) / juce::jmax (1.0, fm)));
            double fact = 1; for (int k = 2; k <= K + 1; ++k) fact *= k;
            fmIndexMax = 2.0 * std::pow (0.003 * fact, 1.0 / (K + 1));
        }
        autoStopAt = p.isPercussive() ? p.attack + p.decay * 6.0 + 1.0 : 1e9;
    }
    else
    {
        const bool useSample = p.sampleMode && sample != nullptr;
        if (! useSample) setupAdditive (p.partials.data(), p.partials.size(), p.sampleMode ? 0.3f : 0.32f);
        else
        {
            setupAdditive (p.partials.data(), juce::jmin<size_t> (3, p.partials.size()), 0.3f * p.body);   // corps : 3 premiers partiels
            granular = true;
            grainRateBase = freq / p.root * sample->rate / sr;
            // somme des grains plafonnée : gain en 1/√(grains superposés)
            // 0.5.0 : grains alignés (en partie cohérents)
            const float ov = juce::jmax (1.f, p.density * p.grain);
            grainAmp = 1.4f * vel * sample->engineGain / std::pow (juce::jmax (1.f, 0.5f * ov), 0.75f);   // entre somme cohérente (1/N) et aléatoire (1/√N)
            nextGrainIn = 0; grainEndAt = 1e9; lastGrain = -1;
            srcPeriod = p.root > 25.f && p.root < 3000.f ? sample->rate / p.root : 0.0;
            // finition du sample : coupe-grave sous la note (le grave ne déborde plus), creux doux à 3,2 kHz
            // (moins d'accroche) et passe-bas à 13 kHz (aigus soyeux, pas de grésillement)
            const double hpF = juce::jlimit (22.0, 120.0, freq * 0.42);
            for (int c = 0; c < 2; ++c)
            {
                gHp[c] = makeHighpass (hpF, 0.55, sr);
                gBell[c] = makePeak (3200.0, 0.8, -2.5, sr);
                gLp[c] = makeLowpass (13000.0, 0.6, sr);
            }
        }
        autoStopAt = p.isPercussive() ? p.attack + p.decay * 4.0 + 1.0 : 1e9;
    }
    relTime = p.release;
}

void Voice::release (bool fast)
{
    if (! active) return;
    released = true; inAttack = false;
    relTime = fast ? 0.03 : prm->release;
    envTarget = 0;
    envCoef = std::exp (-1.0 / (juce::jmax (0.002, relTime / 4.0) * sr));
    fEnvAtRelease = fEnvVal; relStart = t;
    if (hybrid) hyb.release (relTime);
    if (granular) grainEndAt = t + relTime * 1.2;
}

void Voice::updateFilter (double gt) noexcept
{
    const auto& p = *prm;
    // enveloppe de filtre
    if (! released)
    {
        if (t < p.attack) fEnvVal = t / juce::jmax (0.001, (double) p.attack);
        else fEnvVal = p.fSustain + (1.0 - p.fSustain) * std::exp (-(t - p.attack) / juce::jmax (0.01, (double) p.fDecay));
    }
    else fEnvVal = fEnvAtRelease * std::exp (-(t - relStart) / juce::jmax (0.01, relTime / 3.0));
    double oct = p.fEnv * fEnvVal + p.fVel * (velocity - 0.75);
    if (p.fLfoDepth > 0 && p.fLfoRate > 0) oct += p.fLfoDepth * std::sin (twoPi * (p.fLfoRate * gt + lfoPhase0));
    const double fc = juce::jlimit (30.0, sr * 0.45, (double) p.cutoff * std::pow (2.0, oct));
    fG = std::tan (juce::MathConstants<double>::pi * fc / sr);
}

void Voice::spawnGrain()
{
    if (sample == nullptr) return;
    const auto& p = *prm;
    for (auto& g : grains)
    {
        if (g.on) continue;
        // désaccord entre grains plafonné pour les sons tonals (au-delà, les grains se battent et le son « frise »)
        const double jit = srcPeriod > 0 ? juce::jmin ((double) p.jitter, 4.0) : (double) p.jitter;
        double rate = grainRateBase * centsToRatio ((rand01() * 2 - 1) * jit);
        rate = juce::jlimit (0.0625, 4.0, rate);                           // +2 octaves au maximum
        const double gs = p.grain * (0.8 + rand01() * 0.4);
        // sons tonals : dispersion resserrée (des grains pris trop loin les uns des autres changent de timbre à chaque grain → son rugueux)
        const double spr = srcPeriod > 0 ? p.spray * 0.45 : (double) p.spray;
        double pos = p.pos + std::sin (t * p.driftRate * twoPi) * p.drift + (rand01() * 2 - 1) * spr;
        pos = juce::jlimit (0.0, 1.0, pos);
        const double srcLen = sample->length;
        const int len = juce::jmax (16, (int) (gs * sr));
        const double need = len * rate;
        g.rev = rand01() < p.reverseProb;
        const double room = juce::jmax (0.0, srcLen - need - 4);
        g.pos = g.rev ? juce::jmin (srcLen - 3, need + pos * room) : pos * room;
        g.rate = rate; g.len = len; g.age = 0; g.amp = grainAmp;
        g.pan = (rand01() * 2 - 1) * p.grainPan;
        g.src = sample->forRate (rate);                                   // niveau filtré adapté à la transposition
        // 0.5.0 — alignement WSOLA : le nouveau grain démarre là où sa forme d'onde ressemble le plus à la suite
        // naturelle du grain précédent (recherche sur ± une demi-période) → plus d'annulations de phase,
        // plus de « craquements » ni de son qui grésille quand on étire le sample.
        if (! g.rev && lastGrain >= 0 && grains[(size_t) lastGrain].on && ! grains[(size_t) lastGrain].rev)
        {
            const auto& pr = grains[(size_t) lastGrain];
            const double half = srcPeriod > 0 ? juce::jmin (srcPeriod * 0.5, 600.0) : 160.0;
            const int cand = 24, win = 40;
            const double stepC = 2.0 * half / cand, stepW = juce::jmax (1.0, rate * 1.5);
            double best = -1e30, bestOff = 0;
            for (int c = 0; c <= cand; ++c)
            {
                const double off = -half + c * stepC, st = g.pos + off;
                if (st < 2 || st + win * stepW > srcLen - 4 || pr.pos + win * stepW > srcLen - 4) continue;
                double acc = 0, e = 1e-9;
                for (int j = 0; j < win; ++j)
                {
                    const float a = SampleData::read (g.src, (int) srcLen, st + j * stepW);
                    const float b = SampleData::read (g.src, (int) srcLen, pr.pos + j * stepW);
                    acc += (double) a * b; e += (double) a * a;
                }
                const double score = acc / std::sqrt (e);
                if (score > best) { best = score; bestOff = off; }
            }
            g.pos = juce::jlimit (2.0, juce::jmax (2.0, srcLen - need - 4), g.pos + bestOff);
        }
        g.on = true;
        lastGrain = (int) (&g - grains.data());
        return;
    }
}

void Voice::render (float* outMid, float* outSide, int numSamples, double blockStartTime)
{
    if (! active) return;
    const auto& p = *prm;
    const auto& S = sine();
    const double dt = 1.0 / sr;
    const int srcLen = sample != nullptr ? sample->length : 0;
    const bool m2 = p.module >= 2, fm = isFm, modal = isModal;
    const double attackCoefSus = std::exp (-1.0 / (juce::jmax (0.005, p.decay / 3.0) * sr));
    const double endFade = 0.01 * sr;                     // 10 ms avant la fin du sample
    const float* smpLevel = (modal && p.sampleMode && sample != nullptr) ? sample->forRate (smpRate) : nullptr;
    const float limThr = 0.7f, limRel = (float) std::exp (-1.0 / (0.08 * sr)), limAtk = (float) std::exp (-1.0 / (0.003 * sr));   // 3 ms : plus de grésillement de gain

    for (int i = 0; i < numSamples; ++i)
    {
        const double gt = blockStartTime + i * dt;           // temps global (LFO partagés)
        if ((fCount++ & 15) == 0) updateFilter (gt);
        // ---- enveloppe d'amplitude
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
        double s = 0, sd = 0;

        for (int k = 0; k < numOsc; ++k)
        {
            auto& o = osc[(size_t) k];
            float a;
            if (percussivePartials) { a = o.cur; if (t >= p.attack) o.cur *= o.decayCoef; }
            else a = o.amp + o.morphAmp * (float) std::sin (twoPi * p.morphRates[o.lfo] * gt);
            s += a * S (o.phase);
            o.phase += o.inc * vib;
        }
        if (granular && sample != nullptr)
        {
            double gs = 0, gsd = 0;
            if (t < grainEndAt)
            {
                nextGrainIn -= dt;
                while (nextGrainIn <= 0) { spawnGrain(); nextGrainIn += (1.0 / p.density) * (0.9 + rand01() * 0.2); }   // espacement régulier : pas de vibration de niveau
            }
            for (auto& g : grains)
            {
                if (! g.on) continue;
                const double remaining = (g.rev ? (g.pos - 2.0) : (srcLen - 3.0 - g.pos)) / g.rate;
                if (remaining <= 0 || g.age >= g.len) { g.on = false; continue; }
                // fenêtre de Hann + fondu de sortie si le grain arrive au bout du sample
                const float w = 0.5f - 0.5f * S ((double) g.age / g.len + 0.25);
                const float fe = (float) juce::jmin (1.0, remaining / endFade);
                const float v = SampleData::read (g.src, srcLen, g.pos) * w * fe * g.amp;
                gs += v; gsd += v * g.pan * 0.7f;
                g.pos += g.rev ? -g.rate : g.rate; ++g.age;
            }
            gs = gLp[0].process (gBell[0].process (gHp[0].process (gs)));
            gsd = gLp[1].process (gBell[1].process (gHp[1].process (gsd)));
            s += gs; sd += gsd;
        }
        if (hybrid) { float hm = 0, hs = 0; hyb.process (t, gt, hm, hs); s += hm; sd += hs; }
        if (fm)
        {
            const double idx = t < p.attack ? 1.0 : p.indexSustain + (1.0 - p.indexSustain) * std::exp (-(t - p.attack) / p.indexDecay);
            const double I = juce::jmin ((double) p.index * idx, fmIndexMax);
            for (int L = 0; L < 2; ++L)
            {
                const double mix = L == 0 ? 1.0 : p.layerMix;
                double mf = freq * p.modRatio * (L == 1 ? centsToRatio (p.detune) : 1.0);
                if (p.mod2 > 0) { mf += freq * p.mod2 * 0.7 * S (m2Ph); }
                const double dev = I * freq * p.modRatio;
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
            const double nz = tone.process (nextNoise());
            const double imp = t < 0.001 ? 1.0 : std::exp (-(t - 0.001) / p.exciteLen);
            const double bowLvl = p.bow * juce::jmin (1.0, t / juce::jmax (0.02, (double) p.attack));
            double sm = 0;
            if (smpLevel != nullptr)
            {
                const double remaining = (srcLen - 3.0 - smpPos) / smpRate;
                if (remaining > 0)
                {
                    sm = 0.03 * sample->engineGain * SampleData::read (smpLevel, srcLen, smpPos) * juce::jmin (1.0, remaining / endFade);
                    smpPos += smpRate;
                }
            }
            const double ni = nz * imp, nb = nz * bowLvl;
            for (int k = 0; k < numModes; ++k)
            {
                auto& r = modes[(size_t) k];
                s += r.out * r.bp.process (ni * r.ig + nb * r.bg + sm * r.sg);
            }
        }
        s *= mainScale;

        // ---- oscillateurs cachés (seuls les actifs sont calculés)
        for (int k = 0; k < numHid; ++k)
        {
            auto& o = hid[(size_t) k];
            double a = 0, side = 0;
            switch (o.role)
            {
                case HiddenRole::sub:  a = S (o.ph[0]); break;
                case HiddenRole::harm: a = o.soft ? tri (o.ph[0]) : sawBL (o.ph[0], o.inc[0]) * 0.8; break;
                case HiddenRole::pair:
                {
                    const double x1 = o.soft ? tri (o.ph[0]) : sawBL (o.ph[0], o.inc[0]) * 0.8;
                    const double x2 = o.soft ? tri (o.ph[1]) : sawBL (o.ph[1], o.inc[1]) * 0.8;
                    a = (x1 + x2) * 0.5; side = (x1 - x2) * 0.5 * o.width;
                    break;
                }
                case HiddenRole::motion:
                {
                    const double l = S (o.lfoPh);
                    const double pw = 0.5 + 0.3 * l;
                    a = (o.soft ? tri (o.ph[0]) : pulseBL (o.ph[0], o.inc[0], pw) * 0.6) * (1.0 + 0.2 * S (o.lfoPh * 0.7 + 0.3));
                    side = a * l * o.width * 0.5;
                    o.lfoPh += o.lfoInc; o.lfoPh -= std::floor (o.lfoPh);
                    break;
                }
                case HiddenRole::off: break;
            }
            const double g = o.amp * o.cur;
            s += a * g; sd += side * g;
            if (t >= p.attack) o.cur *= hidDecay;
            o.ph[0] += o.inc[0] * vib; o.ph[0] -= std::floor (o.ph[0]);
            o.ph[1] += o.inc[1] * vib; o.ph[1] -= std::floor (o.ph[1]);
        }

        // ---- enveloppe, filtre (résonance compensée), limiteur de sécurité (gain seulement)
        double y = fMid.process (s * env, fG, fK) * fComp;
        double ys = fSide.process (sd * env, fG, fK) * fComp;
        const float pk = (float) (std::abs (y) + std::abs (ys));
        const float target = pk > limThr ? limThr / pk : 1.f;
        vGain = target < vGain ? target + (vGain - target) * limAtk : target + (vGain - target) * limRel;
        y *= vGain; ys *= vGain;
        { const double a = y - dcX[0] + dcR * dcY[0]; dcX[0] = y; dcY[0] = a; y = a; }
        { const double a = ys - dcX[1] + dcR * dcY[1]; dcX[1] = ys; dcY[1] = a; ys = a; }
        lastY = y; lastYs = ys;
        y += stealY; ys += stealYs; stealY *= stealCoef; stealYs *= stealCoef;
        outMid[i] += (float) y;
        outSide[i] += (float) ys;
        t += dt;
    }

    if (! std::isfinite (fMid.ic1) || ! std::isfinite (fMid.ic2) || ! std::isfinite (fSide.ic1)) { active = false; return; }
    if ((released && env < 1e-4) || t > autoStopAt) active = false;
}
}
