// Rendu d'extraits d'écoute : joue une courte phrase musicale avec chaque preset donné et écrit un WAV.
// N'utilise que l'API publique du processeur (compile aussi sur les anciennes versions).
// Usage : KamehamehaDemo <sortie.wav> <preset1.json> [preset2.json …]
#include "PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

namespace
{
struct Ev { double t; int note; bool on; };

std::vector<Ev> phraseFor (const juce::String& fam, double bpm)
{
    const double b = 60.0 / bpm;           // durée d'un temps
    std::vector<Ev> e;
    auto note = [&] (double start, double len, int n) { e.push_back ({ start * b, n, true }); e.push_back ({ (start + len) * b, n, false }); };
    auto chord = [&] (double start, double len, std::initializer_list<int> ns) { for (int n : ns) note (start, len, n); };
    if (fam == "_tenue") { note (0, 8, 57); note (9, 8, 64); }
    else if (fam == "pad" || fam == "cordes" || fam == "arp")
    {
        chord (0, 3.8, { 57, 60, 64, 67 }); chord (4, 3.8, { 53, 57, 60, 65 });
        chord (8, 3.8, { 55, 59, 62, 67 }); chord (12, 3.8, { 52, 55, 60, 64 });
    }
    else if (fam == "basse" || fam == "sub")
    {
        const int ln[] = { 33, 33, 45, 33, 29, 29, 41, 31, 31, 43, 36, 38 };
        const double st[] = { 0, 1.5, 2.5, 3, 4, 5.5, 6.5, 8, 9.5, 10.5, 12, 14 };
        for (int i = 0; i < 12; ++i) note (st[i], 0.9, ln[i]);
    }
    else if (fam == "keys")
    {
        chord (0, 1.8, { 60, 64, 67 }); chord (2, 1.8, { 60, 64, 69 }); chord (4, 1.8, { 57, 60, 65 }); chord (6, 1.8, { 59, 62, 67 });
        note (8, 0.5, 72); note (8.5, 0.5, 71); note (9, 0.5, 67); note (9.5, 2, 64); chord (12, 3.5, { 48, 55, 60, 64 });
    }
    else
    {
        // mélodie (pluck, lead, sax, spécial, sample…)
        const int mel[] = { 69, 72, 76, 74, 72, 69, 67, 69, 72, 71, 67, 64, 69 };
        const double st[] = { 0, 0.5, 1, 2, 2.5, 3, 4, 5, 6, 7, 8, 9, 10 };
        const double ln[] = { 0.45, 0.45, 0.9, 0.45, 0.45, 0.9, 0.9, 0.9, 0.9, 0.9, 0.9, 0.9, 3.5 };
        for (int i = 0; i < 13; ++i) note (st[i], ln[i], mel[i]);
    }
    std::sort (e.begin(), e.end(), [] (const Ev& a, const Ev& c) { return a.t < c.t || (a.t == c.t && ! a.on && c.on); });
    return e;
}
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3) { std::cout << "Usage : KamehamehaDemo <sortie.wav> <preset.json> …\n"; return 1; }
    const double sr = 44100.0, bpm = 110.0; const int block = 256;
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    juce::AudioBuffer<float> all (2, 0);
    for (int a = 2; a < argc; ++a)
    {
        const juce::File f = cwd.getChildFile (argv[a]);
        auto proc = std::make_unique<KamehamehaProcessor>();
        proc->setRateAndBufferSizeDetails (sr, block); proc->prepareToPlay (sr, block);
        auto preset = juce::JSON::parse (f);
        juce::MemoryBlock mb; f.withFileExtension ("f32").loadFileAsData (mb);
        juce::AudioBuffer<float> smp (1, (int) (mb.getSize() / sizeof (float)));
        if (smp.getNumSamples() > 0) std::memcpy (smp.getWritePointer (0), mb.getData(), mb.getSize());
        auto saved = proc->library.save (preset, smp.getNumSamples() > 0 ? &smp : nullptr, sr);
        proc->loadPreset (saved, true);
        auto params = preset.getProperty ("params", juce::var());
        const juce::String fam = params.getProperty ("family", "").toString();
        const auto ev = phraseFor (fam, bpm);
        const double len = ev.back().t + 2.2;
        const int total = (int) (len * sr);
        juce::AudioBuffer<float> rec (2, total); rec.clear();
        juce::AudioBuffer<float> buf (2, block); juce::MidiBuffer midi;
        size_t k = 0;
        for (int pos = 0; pos < total; pos += block)
        {
            midi.clear();
            while (k < ev.size() && ev[k].t * sr < pos + block)
            {
                const int off = juce::jlimit (0, block - 1, (int) (ev[k].t * sr) - pos);
                midi.addEvent (ev[k].on ? juce::MidiMessage::noteOn (1, ev[k].note, (juce::uint8) 100) : juce::MidiMessage::noteOff (1, ev[k].note), off);
                ++k;
            }
            buf.clear(); proc->processBlock (buf, midi);
            const int n = juce::jmin (block, total - pos);
            for (int c = 0; c < 2; ++c) rec.copyFrom (c, pos, buf, c, 0, n);
        }
        // petit fondu final + 0,4 s de silence entre deux extraits
        rec.applyGainRamp (total - (int) (0.3 * sr), (int) (0.3 * sr), 1.f, 0.f);
        const int at = all.getNumSamples();
        all.setSize (2, at + total + (int) (0.4 * sr), true, true);
        for (int c = 0; c < 2; ++c) { all.copyFrom (c, at, rec, c, 0, total); all.clear (c, at + total, (int) (0.4 * sr)); }
        std::cout << f.getFileName() << " (" << fam << ") crête " << juce::Decibels::gainToDecibels (rec.getMagnitude (0, total)) << " dB\n";
    }
    juce::File out = cwd.getChildFile (argv[1]); out.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (out), sr, 2, 24, {}, 0));
    if (w == nullptr) return 2;
    w->writeFromAudioSampleBuffer (all, 0, all.getNumSamples());
    return 0;
}
