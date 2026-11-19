#include "Engine.h"

namespace kmh
{
void Engine::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate;
    mono.assign ((size_t) juce::jmax (16, maxBlock), 0.f);
    fx.prepare (sr, maxBlock);
    for (auto& v : voices) v.release (true);
    for (auto& l : levels) l.store (0.f);
}

void Engine::setProgram (std::shared_ptr<const Program> prog)
{
    const juce::SpinLock::ScopedLockType sl (progLock);
    program = std::move (prog);
    panic = true;                      // les notes en cours s'arrêtent vite (changement de preset)
}

std::shared_ptr<const Program> Engine::getProgram() const
{
    const juce::SpinLock::ScopedLockType sl (progLock);
    return program;
}

void Engine::allNotesOff() { panic = true; }

void Engine::noteOn (int note, float vel)
{
    if (playing == nullptr) return;
    for (auto& v : voices) if (v.isActive() && v.getNote() == note) v.release (true);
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
    target->start (note, vel, P.params, P.hasSample() ? &P.sample : nullptr, P.sampleRate, sr, seed);
    target->order = ++counter;
    heldBySustain[(size_t) note] = false;
    notesPlayed.fetch_add (1);
}

void Engine::noteOff (int note)
{
    if (sustainPedal) { heldBySustain[(size_t) note] = true; return; }
    for (auto& v : voices) if (v.isActive() && ! v.isReleased() && v.getNote() == note) v.release (false);
}

void Engine::renderVoices (float* dst, int n)
{
    for (auto& v : voices) v.render (dst, n, clock);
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
    if ((int) mono.size() < numSamples) mono.resize ((size_t) numSamples);
    std::fill (mono.begin(), mono.begin() + numSamples, 0.f);

    int pos = 0;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        const int at = juce::jlimit (0, numSamples, meta.samplePosition);
        if (at > pos) { renderVoices (mono.data() + pos, at - pos); pos = at; }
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
    if (pos < numSamples) renderVoices (mono.data() + pos, numSamples - pos);

    for (int i = 0; i < numSamples; ++i) if (! std::isfinite (mono[(size_t) i])) mono[(size_t) i] = 0.f;
    fx.process (mono.data(), out, numSamples, reverb, delay, dist, stutter, master, bpm, ppq, isPlaying);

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
