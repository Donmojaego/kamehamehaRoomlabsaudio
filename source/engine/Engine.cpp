#include <algorithm>
#include "Engine.h"

namespace kmh
{
void Program::prepareTables()
{
    partialsTable.reset();
    if (params.module != 3 || ! params.hyb.usesPartials) return;
    // seuls les partiels harmoniques (rapport entier) entrent dans une table périodique
    std::vector<float> amps (64, 0.f);
    for (auto& q : params.partials)
    {
        const int h = (int) std::lround (q.r);
        if (h >= 1 && h <= 64 && std::abs (q.r - (float) h) < 0.06f) amps[(size_t) (h - 1)] += q.a;
    }
    if (amps[0] <= 0.f) amps[0] = 1.f;                         // la fondamentale reste présente (justesse)
    auto t = std::make_shared<WaveTable>(); t->buildFromHarmonics (amps);
    partialsTable = std::move (t);
}

void Engine::calibrate (Program& prog)
{
    // trois notes (do3, do4, do5) : le niveau d'un preset ne dépend pas d'une seule hauteur
    const double rate = 48000.0; const int block = 256, total = (int) (0.8 * rate), win = (int) (0.3 * rate);   // fenêtre 300 ms (proche du « momentary » EBU)
    double power = 0; float peak = 0.f;
    for (int note : { 48, 60, 72 })
    {
        Voice v;
        v.start (note, 0.8f, prog.params, prog.clean.ok() ? &prog.clean : nullptr, rate, 0x51ed2701u + (juce::uint32) note, prog.partialsTable.get());
        std::vector<float> mid ((size_t) total, 0.f), side ((size_t) total, 0.f);
        for (int pos = 0; pos < total; pos += block)
            v.render (mid.data() + pos, side.data() + pos, juce::jmin (block, total - pos), pos / rate);
        // niveau = RMS de la fenêtre de 300 ms la plus forte (perçu pour les sons tenus comme pour les sons frappés)
        double best = 0, e = 0;
        for (int i = 0; i < total; ++i)
        {
            e += (double) mid[(size_t) i] * mid[(size_t) i] + (double) side[(size_t) i] * side[(size_t) i];
            if (i >= win) e -= (double) mid[(size_t) (i - win)] * mid[(size_t) (i - win)] + (double) side[(size_t) (i - win)] * side[(size_t) (i - win)];
            if (i >= win - 1) best = juce::jmax (best, e / win);
            peak = juce::jmax (peak, std::abs (mid[(size_t) i]) + std::abs (side[(size_t) i]));
        }
        power += best / 3.0;
    }
    prog.measured = (float) std::sqrt (juce::jmax (0.0, power));
    prog.trim = prog.measured > 1e-5f ? juce::jlimit (0.35f, 3.f, targetLevel / prog.measured) : 1.f;
    // 0.5.0 : sons très percussifs (cordes pincées…) : la crête d'une note reste sous -7 dBFS avant effets,
    // pour qu'un accord ne fasse pas travailler le limiteur (attaques nettes, jamais écrasées)
    if (peak > 1e-5f) prog.trim = juce::jmax (0.35f, juce::jmin (prog.trim, 0.45f / peak));
}

void Engine::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    maxBlock = juce::jmax (16, maxBlockSize);
    sTrim.reset (sr, 0.02);
    mono.assign ((size_t) maxBlock, 0.f);
    side.assign ((size_t) maxBlock, 0.f);
    outL.assign ((size_t) maxBlock, 0.f);
    outR.assign ((size_t) maxBlock, 0.f);
    fx.prepare (sr, maxBlock);
    for (auto& v : voices) v.release (true);
    for (auto& l : levels) l.store (0.f);
}

void Engine::setProgram (std::shared_ptr<const Program> prog, bool keepNotes)
{
    const std::lock_guard<std::mutex> lock (slotWriteLock);
    // ordre de lecture important : emplacement publié, puis celui du fil audio, puis le masque des notes actives
    const int pub = published.load(), cur = audioSlot.load();
    const auto used = inUse.load();
    int target = -1;
    for (int k = 0; k < numProgramSlots; ++k)
    {
        if (k == pub || k == cur || ((used >> k) & 1u) != 0) continue;
        slots[(size_t) k].reset();                 // libération ici, jamais sur le fil audio
        slotPtr[(size_t) k] = nullptr;
        if (target < 0) target = k;
    }
    if (target < 0) { jassertfalse; return; }      // impossible : 16 emplacements pour 8 voix + 2
    slots[(size_t) target] = std::move (prog);
    slotPtr[(size_t) target] = slots[(size_t) target].get();
    slotKeepNotes[(size_t) target].store (keepNotes);
    published.store (target);
    if (! keepNotes) panic = true;     // les notes en cours s'arrêtent vite (changement de preset)
}

std::shared_ptr<const Program> Engine::getProgram() const
{
    const std::lock_guard<std::mutex> lock (slotWriteLock);
    const int pub = published.load();
    return pub >= 0 ? slots[(size_t) pub] : nullptr;
}

// fil audio : prend le preset publié. L'emplacement est annoncé (audioSlot) puis revérifié : si un autre preset a été
// publié entre-temps, on recommence ; l'emplacement lu ne peut donc jamais être libéré par setProgram.
void Engine::acquireProgram() noexcept
{
    int s = published.load();
    bool stable = false;
    for (int guard = 0; guard < 8 && ! stable; ++guard)
    {
        audioSlot.store (s);
        const int again = published.load();
        stable = again == s;
        s = again;
    }
    if (! stable) { audioSlot.store (playingSlot); return; }   // publications en rafale : on garde le preset courant ce bloc-ci
    if (s != playingSlot)
    {
        playingSlot = s;
        playing = s >= 0 ? slotPtr[(size_t) s] : nullptr;
        eqFor = nullptr;                                         // finition recalculée pour le nouveau preset
    }
}

void Engine::allNotesOff() { panic = true; }

void Engine::noteOn (int note, float vel)
{
    if (arpActive) { arpNoteOn (note, vel); return; }
    startVoice (note, vel, false);
}

// ===================== Arpégiateur (0.5.0) =====================
// Les touches tenues forment l'accord ; l'arpège avance d'un pas à chaque division du temps de l'hôte
// (calé sur sa grille quand il joue). Motifs : 0 montant, 1 descendant, 2 aller-retour, 3 aléatoire, 4 ordre joué.
void Engine::arpNoteOn (int note, float vel)
{
    int* const end = arpHeld.data() + arpNumHeld;
    if (std::find (arpHeld.data(), end, note) == end && arpNumHeld < (int) arpHeld.size()) arpHeld[(size_t) arpNumHeld++] = note;
    arpVel = vel;
    if (arpNumHeld == 1)
    {
        arpIndex = 0; arpDir = 1; arpCount = 0;
        if (arpSinceStep > arpStepLen * 0.5) { arpToStep = 0; }   // premier pas tout de suite
    }
}

void Engine::arpNoteOff (int note)
{
    arpNumHeld = (int) (std::remove (arpHeld.data(), arpHeld.data() + arpNumHeld, note) - arpHeld.data());
    if (arpNumHeld == 0 && arpNote >= 0)
    {
        for (auto& v : voices) if (v.isActive() && ! v.isReleased() && ! v.preview && v.getNote() == arpNote) v.release (false);
        arpNote = -1; arpToGate = -1;
    }
}

void Engine::arpStep()
{
    if (playing == nullptr || arpNumHeld == 0) return;
    const auto& A = playing->params.arp;
    std::array<int, 128> base;
    std::copy (arpHeld.data(), arpHeld.data() + arpNumHeld, base.data());
    if (A.pattern != 4) std::sort (base.data(), base.data() + arpNumHeld);
    int N = 0;
    for (int o = 0; o < A.octaves; ++o)
        for (int k = 0; k < arpNumHeld; ++k)
            if (base[(size_t) k] + 12 * o <= 127) arpSeq[(size_t) N++] = base[(size_t) k] + 12 * o;
    if (N == 0) return;
    int idx = 0;
    switch (A.pattern)
    {
        case 1: idx = N - 1 - (int) (arpCount % N); break;
        case 2: { const int per = juce::jmax (1, 2 * N - 2); const int k = (int) (arpCount % per); idx = N == 1 ? 0 : (k < N ? k : per - k); break; }
        case 3: { seed = seed * 1664525u + 1013904223u; idx = (int) ((seed >> 8) % (juce::uint32) N); break; }
        default: idx = (int) (arpCount % N); break;
    }
    ++arpCount;
    if (arpNote >= 0) for (auto& v : voices) if (v.isActive() && ! v.isReleased() && ! v.preview && v.getNote() == arpNote) v.release (false);
    arpNote = arpSeq[(size_t) idx];
    // accent léger sur le premier pas du temps : l'arpège respire
    const float accent = (arpCount % (unsigned) A.div) == 1 ? 1.f : 0.86f;
    startVoice (arpNote, juce::jlimit (0.05f, 1.f, arpVel * accent), false);
    arpToGate = A.gate * arpStepLen;
    arpSinceStep = 0;
}

void Engine::renderSpan (float* mid, float* sd, int n)
{
    if (! arpActive) { renderVoices (mid, sd, n); return; }
    int done = 0, guard = 0;
    while (done < n && ++guard < 4096)
    {
        double next = n - done;
        if (arpNumHeld > 0) next = juce::jmin (next, juce::jmax (0.0, arpToStep));
        if (arpToGate >= 0) next = juce::jmin (next, juce::jmax (0.0, arpToGate));
        const int c = juce::jmin (n - done, (int) std::ceil (next));
        if (c > 0)
        {
            renderVoices (mid + done, sd + done, c); done += c;
            arpToStep -= c; arpSinceStep += c; if (arpToGate >= 0) arpToGate -= c;
        }
        if (arpToGate >= 0 && arpToGate <= 0)
        {
            if (arpNote >= 0) for (auto& v : voices) if (v.isActive() && ! v.isReleased() && ! v.preview && v.getNote() == arpNote) v.release (false);
            arpToGate = -1;
        }
        if (arpNumHeld > 0 && arpToStep <= 0)
        {
            arpStep();
            // swing : un pas sur deux arrive un peu plus tard
            const float sw = playing != nullptr ? playing->params.arp.swing : 0.f;
            arpToStep += arpStepLen * ((arpCount % 2) == 1 ? (1.0 + sw) : (1.0 - sw));
        }
        if (arpNumHeld == 0) arpToStep = 0;
    }
    if (done < n) renderVoices (mid + done, sd + done, n - done);
}

void Engine::updateEq (const SoundParams& p)
{
    auto rbjHp = [&] (double f, double q) { Bq b; const double w0 = 2 * juce::MathConstants<double>::pi * juce::jlimit (10.0, sr * 0.45, f) / sr, al = std::sin (w0) / (2 * q), c = std::cos (w0), a0 = 1 + al;
                                            b.b0 = (1 + c) / 2 / a0; b.b1 = -(1 + c) / a0; b.b2 = b.b0; b.a1 = -2 * c / a0; b.a2 = (1 - al) / a0; return b; };
    auto peak = [&] (double f, double q, double g) { Bq b; const double A = std::pow (10.0, g / 40.0), w0 = 2 * juce::MathConstants<double>::pi * juce::jmin (f, sr * 0.45) / sr, al = std::sin (w0) / (2 * q), c = std::cos (w0), a0 = 1 + al / A;
                                                     b.b0 = (1 + al * A) / a0; b.b1 = -2 * c / a0; b.b2 = (1 - al * A) / a0; b.a1 = -2 * c / a0; b.a2 = (1 - al / A) / a0; return b; };
    auto shelf = [&] (double f, double g) { Bq b; const double A = std::pow (10.0, g / 40.0), w0 = 2 * juce::MathConstants<double>::pi * juce::jmin (f, sr * 0.45) / sr, c = std::cos (w0), al = std::sin (w0) / 2 * std::sqrt (2.0), sA = 2 * std::sqrt (A) * al;
                                            const double a0 = (A + 1) - (A - 1) * c + sA;
                                            b.b0 = A * ((A + 1) + (A - 1) * c + sA) / a0; b.b1 = -2 * A * ((A - 1) + (A + 1) * c) / a0; b.b2 = A * ((A + 1) + (A - 1) * c - sA) / a0;
                                            b.a1 = 2 * ((A - 1) - (A + 1) * c) / a0; b.a2 = ((A + 1) - (A - 1) * c - sA) / a0; return b; };
    const Bq h = rbjHp (p.eqHp, 0.65), m = peak (320.0, 0.9, p.eqMud), a = shelf (9000.0, p.eqAir);
    for (int c = 0; c < 2; ++c) { eqHp[c].setFrom (h); eqMud[c].setFrom (m); eqAir[c].setFrom (a); }
}

Voice* Engine::startVoice (int note, float vel, bool preview)
{
    if (playing == nullptr) return nullptr;
    for (auto& v : voices) if (v.isActive() && v.getNote() == note && v.preview == preview) v.release (true);
    Voice* target = nullptr;
    for (auto& v : voices) if (! v.isActive()) { target = &v; break; }
    if (target == nullptr)
    {
        // vol de voix : la plus ancienne, en privilégiant les notes déjà relâchées
        for (auto& v : voices) if (v.isReleased() && (target == nullptr || v.order < target->order)) target = &v;
        if (target == nullptr) for (auto& v : voices) if (target == nullptr || v.order < target->order) target = &v;
    }
    seed = seed * 1664525u + 1013904223u;
    const auto& P = *playing;
    target->start (note, vel, P.params, P.clean.ok() ? &P.clean : nullptr, sr, seed, P.partialsTable.get());
    target->progSlot = playingSlot;
    target->order = ++counter;
    target->preview = preview;
    if (! preview) { heldBySustain[(size_t) note] = false; notesPlayed.fetch_add (1); }
    return target;
}

void Engine::noteOff (int note)
{
    if (arpActive && ! sustainPedal) { arpNoteOff (note); return; }
    if (sustainPedal) { heldBySustain[(size_t) note] = true; return; }
    for (auto& v : voices) if (v.isActive() && ! v.isReleased() && ! v.preview && v.getNote() == note) v.release (false);
}

void Engine::renderVoices (float* mid, float* sd, int n)
{
    for (auto& v : voices) v.render (mid, sd, n, clock);
    clock += n / sr;
}

void Engine::render (juce::AudioBuffer<float>& out, const juce::MidiBuffer& midi, int numSamples,
                     float reverb, float delay, float dist, float stutter, float master, double bpm, double ppq, bool isPlaying)
{
    auto* L = out.getWritePointer (0);
    auto* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    // sortie mono : rendu stéréo dans un tampon préparé, puis moyenne des deux côtés
    // blocs plus longs que prévu (rendu hors ligne, certains hôtes) : rendus en morceaux, jamais de redimensionnement
    const double beatsPerSample = (bpm > 0 ? bpm : 120.0) / 60.0 / sr;
    for (int start = 0; start < numSamples; start += maxBlock)
    {
        const int n = juce::jmin (maxBlock, numSamples - start);
        const bool last = start + n >= numSamples;
        const double ppqAt = ppq + start * beatsPerSample;
        if (R != nullptr) { renderBlock (L + start, R + start, midi, start, n, last, reverb, delay, dist, stutter, master, bpm, ppqAt, isPlaying); continue; }
        renderBlock (outL.data(), outR.data(), midi, start, n, last, reverb, delay, dist, stutter, master, bpm, ppqAt, isPlaying);
        for (int i = 0; i < n; ++i) L[start + i] = 0.5f * (outL[(size_t) i] + outR[(size_t) i]);
    }
}

void Engine::renderBlock (float* L, float* R, const juce::MidiBuffer& midi, int start, int numSamples, bool lastChunk,
                          float reverb, float delay, float dist, float stutter, float master, double bpm, double ppq, bool isPlaying)
{
    acquireProgram();
    if (panic.exchange (false)) { for (auto& v : voices) v.release (true); arpNumHeld = 0; arpNote = -1; arpToGate = -1; }
    // arpégiateur : actif selon le preset ; pas calé sur le tempo (et la grille) de l'hôte
    {
        const bool want = playing != nullptr && playing->params.arp.on;
        if (want != arpActive) { arpNumHeld = 0; if (arpNote >= 0) for (auto& v : voices) if (v.getNote() == arpNote) v.release (false); arpNote = -1; arpToGate = -1; arpActive = want; }
        curBpm = juce::jlimit (40.0, 300.0, bpm > 0 ? bpm : 120.0);
        if (arpActive)
        {
            const int div = playing->params.arp.div;
            arpStepLen = sr * 60.0 / curBpm / div;
            if (isPlaying && arpNumHeld > 0)
            {
                // recalage sur la grille de l'hôte (sans double déclenchement au bord d'un bloc)
                const double stepPos = ppq * div, fr = stepPos - std::floor (stepPos);
                double to = (fr < 1e-9 ? 0.0 : (1.0 - fr)) * arpStepLen;
                if (to < 0.5 && arpSinceStep < arpStepLen * 0.5) to += arpStepLen;
                if (std::abs (to - arpToStep) > 2.0) arpToStep = to;
            }
        }
        hostPlaying = isPlaying;
    }
    // finition du son : recalculée quand le preset change
    if (playing != nullptr && eqFor != playing) { updateEq (playing->params); eqFor = playing; }
    // pré-écoute : une nouvelle remplace la précédente ; elle se relâche seule, sa queue est bornée ; Stop ne touche qu'elle
    {
        const int pn = previewReq.exchange (-1);
        if (pn >= 0)
        {
            for (auto& v : voices) if (v.isActive() && v.preview) v.release (true);
            if (startVoice (pn, 0.8f, true) != nullptr) { previewAge = 0; previewReleased = false; }
        }
        if (previewStopReq.exchange (false)) for (auto& v : voices) if (v.isActive() && v.preview) v.release (true);
        bool any = false;
        for (auto& v : voices) if (v.isActive() && v.preview) any = true;
        if (any)
        {
            previewAge += numSamples / sr;
            if (! previewReleased && previewAge >= previewHold) { for (auto& v : voices) if (v.preview && v.isActive()) v.release (false); previewReleased = true; }
            if (previewAge >= previewMax) for (auto& v : voices) if (v.preview && v.isActive()) v.release (true);
        }
        previewOn.store (any);
    }
    jassert (numSamples <= (int) mono.size());
    std::fill (mono.begin(), mono.begin() + numSamples, 0.f);
    std::fill (side.begin(), side.begin() + numSamples, 0.f);

    int pos = 0;
    for (const auto meta : midi)
    {
        const int rel = meta.samplePosition - start;
        if (rel < 0) continue;                         // événement d'un morceau précédent
        if (rel >= numSamples && ! lastChunk) break;   // il appartient à un morceau suivant
        const int at = juce::jmin (numSamples, rel);
        const auto m = meta.getMessage();
        if (at > pos) { renderSpan (mono.data() + pos, side.data() + pos, at - pos); pos = at; }
        if (m.isNoteOn()) noteOn (m.getNoteNumber(), juce::jlimit (0.05f, 1.f, m.getFloatVelocity()));
        else if (m.isNoteOff()) noteOff (m.getNoteNumber());
        else if (m.isSustainPedalOn()) sustainPedal = true;
        else if (m.isSustainPedalOff())
        {
            sustainPedal = false;
            for (int k = 0; k < 128; ++k) if (heldBySustain[(size_t) k]) { heldBySustain[(size_t) k] = false; noteOff (k); }
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff()) for (auto& v : voices) v.release (true);
    }
    if (pos < numSamples) renderSpan (mono.data() + pos, side.data() + pos, numSamples - pos);

    for (int i = 0; i < numSamples; ++i)
    {
        if (! std::isfinite (mono[(size_t) i])) mono[(size_t) i] = 0.f;
        if (! std::isfinite (side[(size_t) i])) side[(size_t) i] = 0.f;
    }
    // gain automatique du preset (lissé quand on change de preset)
    sTrim.setTargetValue (playing != nullptr ? playing->trim : 1.f);
    for (int i = 0; i < numSamples; ++i)
    {
        const float g = sTrim.getNextValue();
        mono[(size_t) i] = eqAir[0].run (eqMud[0].run (eqHp[0].run (mono[(size_t) i] * g)));
        side[(size_t) i] = eqAir[1].run (eqMud[1].run (eqHp[1].run (side[(size_t) i] * g)));
    }
    // couleur du preset (ancienne saturation par voix) : fusionnée dans l'unique étage de saturation du bus
    const float colour = playing != nullptr ? playing->params.sat : 0.f;
    for (size_t k = 0; k < fx.slotCfg.size(); ++k)
    {
        auto& c = fx.slotCfg[k];
        if (playing != nullptr) { const auto& sl = playing->params.slots[k]; c.type = sl.type; c.on = sl.on; c.mix = sl.mix; c.p1 = sl.p1; c.p2 = sl.p2; }
        else c.on = false;
    }
    fx.tail = playing != nullptr ? playing->params.tail : 0.6f;
    fx.process (mono.data(), side.data(), L, R, numSamples, reverb, delay, dist, colour, stutter, master, bpm, ppq, isPlaying);

    // niveaux par note pour l'interface (orbe, touches)
    std::array<float, 128> lv {};
    int act = 0;
    for (auto& v : voices)
        if (v.isActive())
        {
            ++act;
            const float l = v.isReleased() ? v.getVelocity() * juce::jmin (1.f, v.getLevel()) : v.getVelocity();
            auto& slot = lv[(size_t) juce::jlimit (0, 127, v.getNote())];
            slot = juce::jmax (slot, l);
        }
    for (int k = 0; k < 128; ++k) levels[(size_t) k].store (lv[(size_t) k], std::memory_order_relaxed);
    numActive = act;
    // emplacements encore lus : le preset courant et celui de chaque note active (setProgram ne les libère pas)
    juce::uint32 mask = playingSlot >= 0 ? (1u << playingSlot) : 0u;
    for (auto& v : voices) if (v.isActive() && v.progSlot >= 0) mask |= 1u << v.progSlot;
    inUse.store (mask);
}
}
