#include "FxChain.h"

namespace kmh
{
// ================= Limiteur true peak =================
void TruePeakLimiter::prepare (double sampleRate)
{
    look = juce::jmax (8, (int) std::round (0.0015 * sampleRate));
    relCoef = (float) std::exp (-1.0 / (0.08 * sampleRate));
    // noyau sinc fenêtré (Blackman) à 8 points pour estimer les crêtes entre les échantillons
    for (int ph = 0; ph < 3; ++ph)
    {
        const double f = (ph + 1) * 0.25;
        double sum = 0;
        for (int m = 0; m < taps; ++m)
        {
            const double x = (m - (taps / 2 - 1)) - f;          // points x[n-7] … x[n+8], position n + f
            const double sinc = std::abs (x) < 1e-9 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x);
            const double u = (x + taps / 2.0) / taps;           // 0 … 1
            const double w = 0.42 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * u) + 0.08 * std::cos (2 * juce::MathConstants<double>::twoPi * u);
            h[ph][m] = (float) (sinc * w); sum += sinc * w;
        }
        for (int m = 0; m < taps; ++m) h[ph][m] = (float) (h[ph][m] / sum);
    }
    histL.assign (taps, 0.f); histR.assign (taps, 0.f);
    delayL.assign ((size_t) (look + detLag + 1), 0.f); delayR.assign ((size_t) (look + detLag + 1), 0.f);
    req.assign ((size_t) (look + 1), 1.f); held.assign ((size_t) (look + 1), 1.f);
    reset();
}

void TruePeakLimiter::reset()
{
    std::fill (histL.begin(), histL.end(), 0.f); std::fill (histR.begin(), histR.end(), 0.f);
    std::fill (delayL.begin(), delayL.end(), 0.f); std::fill (delayR.begin(), delayR.end(), 0.f);
    std::fill (req.begin(), req.end(), 1.f); std::fill (held.begin(), held.end(), 1.f);
    hPos = dPos = rPos = bPos = 0; boxSum = (double) held.size(); gain = 1.f;
}

void TruePeakLimiter::process (float* L, float* R, int n) noexcept
{
    const int H = taps, D = (int) delayL.size(), W = (int) req.size();
    for (int i = 0; i < n; ++i)
    {
        const float xl = L[i], xr = R != nullptr ? R[i] : xl;
        histL[(size_t) hPos] = xl; histR[(size_t) hPos] = xr;
        hPos = (hPos + 1) % H;
        // crête estimée sur l'intervalle [x[n], x[n+1]] avec n = entrée - 8
        auto peakOf = [&] (const std::vector<float>& hs)
        {
            float pk = std::abs (hs[(size_t) ((hPos + taps / 2 - 1) % H)]);
            for (int ph = 0; ph < 3; ++ph)
            {
                float acc = 0;
                for (int m = 0; m < H; ++m) acc += h[ph][m] * hs[(size_t) ((hPos + m) % H)];
                pk = juce::jmax (pk, std::abs (acc));
            }
            return pk;
        };
        const float pk = juce::jmax (peakOf (histL), peakOf (histR));
        const float r = pk > ceiling ? ceiling / pk : 1.f;
        req[(size_t) rPos] = r; rPos = (rPos + 1) % W;
        float mn = 1.f; for (auto v : req) mn = juce::jmin (mn, v);          // maintien sur la fenêtre d'anticipation
        boxSum += (double) mn - (double) held[(size_t) bPos];
        held[(size_t) bPos] = mn; bPos = (bPos + 1) % W;
        const float b = (float) juce::jmin (1.0, boxSum / W);                 // moyenne glissante : descente douce
        gain = b < gain ? b : b + (gain - b) * relCoef;                        // remontée lente (80 ms)

        delayL[(size_t) dPos] = xl; delayR[(size_t) dPos] = xr;
        const int rd = (dPos + 1) % D;                                         // le plus ancien = retard look + 8
        dPos = (dPos + 1) % D;
        L[i] = delayL[(size_t) rd] * gain;
        if (R != nullptr) R[i] = delayR[(size_t) rd] * gain;
    }
}

// ================= Emplacements d'effets =================
void FxSlots::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate; maxDelay = juce::nextPowerOfTwo ((int) (0.06 * sr) + 4);
    for (auto& s : slots)
    {
        s.bl.assign ((size_t) maxDelay, 0.f); s.br.assign ((size_t) maxDelay, 0.f);
        s.room.prepare ({ sr, (juce::uint32) juce::jmax (16, maxBlock), 2 });
    }
    tmp.setSize (2, juce::jmax (16, maxBlock));
    reset();
}

void FxSlots::reset()
{
    for (auto& s : slots)
    {
        std::fill (s.bl.begin(), s.bl.end(), 0.f); std::fill (s.br.begin(), s.br.end(), 0.f);
        s.w = 0; s.lfo = 0; s.fbL = s.fbR = 0; s.gate = 0; s.mix = 0; s.cur = 0; s.room.reset();
    }
}

void FxSlots::process (float* L, float* R, int n, const std::array<SlotConfig, 3>& cfg) noexcept
{
    if (R == nullptr) return;
    if (tmp.getNumSamples() < n) tmp.setSize (2, n, false, false, true);
    const float gStep = 1.f / (float) (0.02 * sr), mStep = 1.f / (float) (0.03 * sr);
    for (size_t k = 0; k < slots.size(); ++k)
    {
        auto& s = slots[k]; const auto& c = cfg[k];
        const int want = c.on ? c.type : 0;
        if (want == 0 && s.cur == 0) continue;                        // emplacement vide : 0 CPU
        s.p1 += (c.p1 - s.p1) * 0.2f; s.p2 += (c.p2 - s.p2) * 0.2f;
        auto* wl = tmp.getWritePointer (0); auto* wr = tmp.getWritePointer (1);
        const int N = maxDelay;
        for (int i = 0; i < n; ++i)
        {
            // changement d'effet : on referme, on bascule, on rouvre
            const float gTarget = (want == s.cur && want != 0) ? 1.f : 0.f;
            s.gate += juce::jlimit (-gStep, gStep, gTarget - s.gate);
            if (s.gate <= 0.f && want != s.cur)
            {
                s.cur = want; std::fill (s.bl.begin(), s.bl.end(), 0.f); std::fill (s.br.begin(), s.br.end(), 0.f);
                s.fbL = s.fbR = 0; s.room.reset();
            }
            s.mix += juce::jlimit (-mStep, mStep, c.mix - s.mix);
            const float xl = L[i], xr = R[i];
            float yl = 0, yr = 0;
            switch (s.cur)
            {
                case 1: // chorus : retard 12 ms ± 6 ms, LFO lent décalé gauche/droite
                {
                    const double rate = 0.1 + 1.4 * s.p1, depth = (0.5 + 5.5 * s.p2) * 0.001 * sr;
                    const double dl = 0.012 * sr + depth * std::sin (juce::MathConstants<double>::twoPi * s.lfo);
                    const double dr = 0.012 * sr + depth * std::cos (juce::MathConstants<double>::twoPi * s.lfo);
                    s.bl[(size_t) s.w] = xl; s.br[(size_t) s.w] = xr;
                    yl = tap (s.bl, s.w, dl); yr = tap (s.br, s.w, dr);
                    s.lfo += rate / sr; if (s.lfo >= 1) s.lfo -= 1;
                    break;
                }
                case 2: // flanger : 1 ms + 0…3 ms, contre-réaction ≤ 0,7
                {
                    const double rate = 0.05 + 0.75 * s.p1, depth = 3.0 * 0.001 * sr;
                    const double d = 0.001 * sr + depth * 0.5 * (1 + std::sin (juce::MathConstants<double>::twoPi * s.lfo));
                    const float fb = 0.7f * s.p2;
                    s.bl[(size_t) s.w] = xl + s.fbL * fb; s.br[(size_t) s.w] = xr + s.fbR * fb;
                    yl = tap (s.bl, s.w, d); yr = tap (s.br, s.w, d + 0.0003 * sr);
                    s.fbL = yl; s.fbR = yr;
                    s.lfo += rate / sr; if (s.lfo >= 1) s.lfo -= 1;
                    break;
                }
                case 3: // doubleur : copies retardées, même hauteur, aucune modulation
                {
                    const float m = 0.5f * (xl + xr);
                    s.bl[(size_t) s.w] = m; s.br[(size_t) s.w] = m;
                    const double t1 = (0.012 + 0.02 * s.p1) * sr, t2 = t1 * 1.37;
                    const float w = 0.4f + 0.6f * s.p2;
                    const float a = tap (s.bl, s.w, t1), b = tap (s.br, s.w, t2);
                    yl = a * w + b * (1 - w) * 0.5f; yr = b * w + a * (1 - w) * 0.5f;
                    break;
                }
                case 4: wl[i] = xl; wr[i] = xr; break;   // réverb traitée par bloc plus bas
                default: break;
            }
            s.w = (s.w + 1) & (N - 1);
            if (s.cur != 4)
            {
                const float m = s.mix * s.gate;
                L[i] = xl * (1.f - 0.4f * m) + yl * 0.8f * m;
                R[i] = xr * (1.f - 0.4f * m) + yr * 0.8f * m;
            }
        }
        if (s.cur == 4)
        {
            juce::dsp::Reverb::Parameters rp; rp.roomSize = 0.3f + 0.4f * s.p1; rp.damping = 0.2f + 0.7f * s.p2;
            rp.wetLevel = 1.f; rp.dryLevel = 0.f; rp.width = 1.f; s.room.setParameters (rp);
            juce::dsp::AudioBlock<float> blk (tmp); auto sub = blk.getSubBlock (0, (size_t) n);
            s.room.process (juce::dsp::ProcessContextReplacing<float> (sub));
            const float m = s.mix * s.gate;
            for (int i = 0; i < n; ++i) { L[i] = L[i] * (1.f - 0.25f * m) + wl[i] * 0.35f * m; R[i] = R[i] * (1.f - 0.25f * m) + wr[i] * 0.35f * m; }
        }
    }
}

// ================= Chaîne d'effets =================
void FxChain::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate;
    for (auto* s : { &sRev, &sDel, &sDist, &sCol, &sStut }) s->reset (sr, 0.03);
    sMaster.reset (sr, 0.05); sTail.reset (sr, 0.2); tailSet = -1.f;
    dl.assign ((size_t) (sr * 2.1), 0.f); dr.assign ((size_t) (sr * 2.1), 0.f);
    const int mb = juce::jmax (16, maxBlock);
    wet.setSize (2, mb); drv.setSize (1, mb); dArr.assign ((size_t) mb, 0.f);
    juce::dsp::Reverb::Parameters rp; rp.roomSize = 0.86f; rp.damping = 0.45f; rp.width = 1.f; rp.wetLevel = 1.f; rp.dryLevel = 0.f;
    reverbL.setParameters (rp);
    reverbL.prepare ({ sr, (juce::uint32) mb, 2 });
    // compresseur doux : il lisse, il n'écrase pas les transitoires
    comp.prepare ({ sr, (juce::uint32) mb, 2 });
    comp.setThreshold (-16.f); comp.setRatio (2.f); comp.setAttack (15.f); comp.setRelease (250.f);
    os = std::make_unique<juce::dsp::Oversampling<float>> (1, 1, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
    os->initProcessing ((size_t) mb);
    osLat = (int) std::round (os->getLatencyInSamples());
    sideDelay.assign ((size_t) juce::jmax (1, osLat + 1), 0.f);
    limiter.prepare (sr);
    fxSlots.prepare (sr, mb);
    dOutL.assign ((size_t) mb, 0.f); dOutR.assign ((size_t) mb, 0.f);
    latency = osLat + limiter.getLatencySamples();
    reset();
}

void FxChain::reset()
{
    std::fill (dl.begin(), dl.end(), 0.f); std::fill (dr.begin(), dr.end(), 0.f);
    std::fill (sideDelay.begin(), sideDelay.end(), 0.f); sdPos = 0;
    dIdx = 0; dLpL = dLpR = 0; stutPhase = 0;
    reverbL.reset(); comp.reset(); limiter.reset(); fxSlots.reset();
    if (os) os->reset();
}

void FxChain::process (const float* mid, const float* side, juce::AudioBuffer<float>& out, int n,
                       float reverb, float delay, float dist, float colour, float stutter, float masterGain,
                       double bpm, double ppq, bool playing)
{
    sRev.setTargetValue (reverb); sDel.setTargetValue (delay); sDist.setTargetValue (dist); sCol.setTargetValue (colour);
    sStut.setTargetValue (stutter); sMaster.setTargetValue (masterGain);
    bpm = juce::jlimit (40.0, 300.0, bpm > 0 ? bpm : 120.0);
    const double stutHz = bpm / 15.0;                          // 1/16 de note, 8 Hz à 120 BPM
    const double ramp = juce::jlimit (0.01, 0.2, 0.003 * stutHz); // rampes de 3 ms (fraction de période)
    const int dTime = juce::jlimit (1, (int) dl.size() - 1, (int) (0.75 * 60.0 / bpm * sr));   // croche pointée
    const float lpA = std::exp (-2.f * juce::MathConstants<float>::pi * 3200.f / (float) sr);
    if (playing) stutPhase = std::fmod (ppq * 4.0, 1.0);      // calé sur la grille de l'hôte
    // 0.5.0 : queues selon le preset (pluck / keys courts, nappes longues)
    if (std::abs (tail - tailSet) > 0.01f)
    {
        tailSet = tail;
        juce::dsp::Reverb::Parameters rp; rp.roomSize = 0.45f + 0.43f * tail; rp.damping = 0.6f - 0.2f * tail; rp.width = 1.f; rp.wetLevel = 1.f; rp.dryLevel = 0.f;
        reverbL.setParameters (rp);
    }
    sTail.setTargetValue (tail);

    if (drv.getNumSamples() < n) { drv.setSize (1, n, false, false, true); dArr.resize ((size_t) n); }
    if (wet.getNumSamples() < n) wet.setSize (2, n, false, false, true);
    if ((int) dOutL.size() < n) { dOutL.resize ((size_t) n); dOutR.resize ((size_t) n); }

    // ---- 1) l'unique saturation audible : couleur du preset + distorsion, suréchantillonnée ×2
    auto* dv = drv.getWritePointer (0);
    for (int i = 0; i < n; ++i)
    {
        dv[i] = mid[i];
        dArr[(size_t) i] = juce::jlimit (0.f, 1.f, sDist.getNextValue() + 0.5f * sCol.getNextValue());
    }
    {
        juce::dsp::AudioBlock<float> blk (drv); auto sub = blk.getSubBlock (0, (size_t) n);
        auto up = os->processSamplesUp (sub);
        const int un = (int) up.getNumSamples();
        auto* u = up.getChannelPointer (0);
        for (int j = 0; j < un; ++j)
        {
            const float d = dArr[(size_t) juce::jmin (n - 1, j / 2)];
            if (d < 1e-4f) continue;
            const float k = 1.f + d * 10.f;                      // courbe douce (0.2.x : 1 + 40·d)
            const float sk = std::sqrt (k);
            const float y = (1.f - d) * u[j] + d * std::tanh (k * u[j]) / sk;
            const float norm = std::pow ((1.f - d) + d * sk, 0.6f);   // niveau compensé : pas de bond de volume
            u[j] = y / norm;
        }
        os->processSamplesDown (sub);
    }

    auto* L = out.getWritePointer (0);
    auto* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    auto* wl = wet.getWritePointer (0); auto* wr = wet.getWritePointer (1);
    const int SD = (int) sideDelay.size();

    for (int i = 0; i < n; ++i)
    {
        const float st = sStut.getNextValue(), dvl = sDel.getNextValue(), rv = sRev.getNextValue();
        float x = dv[i];
        // side retardé comme le mid (latence du suréchantillonnage)
        sideDelay[(size_t) sdPos] = side[i];
        const float sd = sideDelay[(size_t) ((sdPos + 1) % SD)];
        sdPos = (sdPos + 1) % SD;
        // stutter : porte trapézoïdale (rampes cosinus de 3 ms)
        double g;
        const double ph = stutPhase;
        if (ph < ramp) g = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * ph / ramp);
        else if (ph < 0.5) g = 1.0;
        else if (ph < 0.5 + ramp) g = 0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (ph - 0.5) / ramp);
        else g = 0.0;
        const float gate = (1.f - st * 0.5f) + st * 0.5f * (float) (2.0 * g - 1.0);
        x *= gate;
        const float sg = sd * gate;
        stutPhase += stutHz / sr; if (stutPhase >= 1.0) stutPhase -= 1.0;
        // delay stéréo croisé avec passe-bas dans la boucle
        const int rIdx = (dIdx - dTime + (int) dl.size()) % (int) dl.size();
        const float fb = 0.12f + dvl * (0.22f + 0.33f * sTail.getNextValue());
        dLpL = (1 - lpA) * dl[(size_t) rIdx] + lpA * dLpL;
        dLpR = (1 - lpA) * dr[(size_t) rIdx] + lpA * dLpR;
        dl[(size_t) dIdx] = x + dLpR * fb;
        dr[(size_t) dIdx] = dLpL * fb;
        dIdx = (dIdx + 1) % (int) dl.size();
        const float dw = dvl * 0.7f;
        L[i] = x + sg; dOutL[(size_t) i] = dLpL * dw;
        if (R) { R[i] = x - sg; dOutR[(size_t) i] = dLpR * dw; }
        wl[i] = x * rv * 0.9f; wr[i] = x * rv * 0.9f;
    }
    // emplacements d'effets du preset (sur le son sec, avant delay et reverb globaux)
    fxSlots.process (L, R, n, slotCfg);
    for (int i = 0; i < n; ++i) { L[i] += dOutL[(size_t) i]; if (R) R[i] += dOutR[(size_t) i]; }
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
    // niveau de sortie : -1,5 dB fixes, puis le MASTER du compositeur, puis le limiteur true peak (-1 dBTP)
    for (int i = 0; i < n; ++i)
    {
        const float g = sMaster.getNextValue() * 0.9f * 0.84139514f;
        L[i] *= g; if (R) R[i] *= g;
    }
    limiter.process (L, R, n);
    for (int i = 0; i < n; ++i)
    {
        if (! std::isfinite (L[i])) L[i] = 0.f;
        L[i] = juce::jlimit (-0.99f, 0.99f, L[i]);                // filet ultime (jamais atteint : limiteur à -1,1 dBFS)
        if (R) { if (! std::isfinite (R[i])) R[i] = 0.f; R[i] = juce::jlimit (-0.99f, 0.99f, R[i]); }
    }
}
}
