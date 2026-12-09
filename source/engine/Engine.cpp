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
    double power = 0;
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
        }
        power += best / 3.0;
    }
    prog.measured = (float) std::sqrt (juce::jmax (0.0, power));
    prog.trim = prog.measured > 1e-5f ? juce::jlimit (0.35f, 3.f, targetLevel / prog.measured) : 1.f;
}

void Engine::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate;
    sTrim.reset (sr, 0.02);
    mono.assign ((size_t) juce::jmax (16, maxBlock), 0.f);
    side.assign ((size_t) juce::jmax (16, maxBlock), 0.f);
    fx.prepare (sr, maxBlock);
    for (auto& v : voices) v.release (true);
    for (auto& l : levels) l.store (0.f);
}

void Engine::setProgram (std::shared_ptr<const Program> prog, bool keepNotes)
{
    const juce::SpinLock::ScopedLockType sl (progLock);
    program = std::move (prog);
    if (! keepNotes) panic = true;     // les notes en cours s'arrêtent vite (changement de preset)
}

std::shared_ptr<const Program> Engine::getProgram() const
{
    const juce::SpinLock::ScopedLockType sl (progLock);
    return program;
}

void Engine::allNotesOff() { panic = true; }

void Engine::noteOn (int note, float vel) { startVoice (note, vel, false); }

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
    target->order = ++counter;
    target->preview = preview;
    if (! preview) { heldBySustain[(size_t) note] = false; notesPlayed.fetch_add (1); }
    return target;
}

void Engine::noteOff (int note)
{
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
    {
        const juce::SpinLock::ScopedTryLockType sl (progLock);
        if (sl.isLocked() && playing != program)
        {
            retired = playing;          // les voix qui s'éteignent lisent encore l'ancien sample
            playing = program;
        }
    }
    if (panic.exchange (false)) for (auto& v : voices) v.release (true);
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
    if ((int) mono.size() < numSamples) mono.resize ((size_t) numSamples);
    if ((int) side.size() < numSamples) side.resize ((size_t) numSamples);
    std::fill (mono.begin(), mono.begin() + numSamples, 0.f);
    std::fill (side.begin(), side.begin() + numSamples, 0.f);

    int pos = 0;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        const int at = juce::jlimit (0, numSamples, meta.samplePosition);
        if (at > pos) { renderVoices (mono.data() + pos, side.data() + pos, at - pos); pos = at; }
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
    if (pos < numSamples) renderVoices (mono.data() + pos, side.data() + pos, numSamples - pos);

    for (int i = 0; i < numSamples; ++i)
    {
        if (! std::isfinite (mono[(size_t) i])) mono[(size_t) i] = 0.f;
        if (! std::isfinite (side[(size_t) i])) side[(size_t) i] = 0.f;
    }
    // gain automatique du preset (lissé quand on change de preset)
    sTrim.setTargetValue (playing != nullptr ? playing->trim : 1.f);
    for (int i = 0; i < numSamples; ++i) { const float g = sTrim.getNextValue(); mono[(size_t) i] *= g; side[(size_t) i] *= g; }
    // couleur du preset (ancienne saturation par voix) : fusionnée dans l'unique étage de saturation du bus
    const float colour = playing != nullptr ? playing->params.sat : 0.f;
    for (size_t k = 0; k < fx.slotCfg.size(); ++k)
    {
        auto& c = fx.slotCfg[k];
        if (playing != nullptr) { const auto& sl = playing->params.slots[k]; c.type = sl.type; c.on = sl.on; c.mix = sl.mix; c.p1 = sl.p1; c.p2 = sl.p2; }
        else c.on = false;
    }
    fx.process (mono.data(), side.data(), out, numSamples, reverb, delay, dist, colour, stutter, master, bpm, ppq, isPlaying);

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
    if (act == 0 && retired != nullptr) retired.reset();
}
}
