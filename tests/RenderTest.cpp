// Outil de test hors DAW : charge les presets de test (fabriqués par l'analyse réelle de l'interface),
// les joue et vérifie le son. Usage : KamehamehaRenderTest <dossier fixtures> <rapport.md> [dossier wav]
#include "PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

namespace
{
struct Result { juce::String name, info; float rms[3] {}, peak = 0; bool nan = false; double cpu = 0; };

void renderNotes (KamehamehaProcessor& proc, const std::vector<int>& notes, double holdSec, double tailSec, double sr,
                  juce::AudioBuffer<float>* record, float& peak, bool& nan, std::vector<float>* rmsPerNote, double& cpuSec)
{
    const int block = 256;
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    int recPos = 0;
    auto run = [&] (double sec, std::vector<int> on, std::vector<int> off, double* sumSq, int* count)
    {
        const int blocks = (int) (sec * sr / block);
        for (int b = 0; b < blocks; ++b)
        {
            midi.clear();
            if (b == 0) { for (int n : off) midi.addEvent (juce::MidiMessage::noteOff (1, n), 0); for (int n : on) midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 110), 0); }
            buf.clear();
            const auto t0 = juce::Time::getHighResolutionTicks();
            proc.processBlock (buf, midi);
            cpuSec += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                {
                    const float v = buf.getSample (c, i);
                    if (! std::isfinite (v)) nan = true;
                    peak = juce::jmax (peak, std::abs (v));
                    if (sumSq != nullptr && b > blocks / 10) { *sumSq += (double) v * v; ++*count; }
                }
            if (record != nullptr && recPos + block <= record->getNumSamples())
            { for (int c = 0; c < 2; ++c) record->copyFrom (c, recPos, buf, c, 0, block); recPos += block; }
        }
    };
    for (int n : notes)
    {
        double ss = 0; int cnt = 0;
        run (holdSec, { n }, {}, &ss, &cnt);
        if (rmsPerNote) rmsPerNote->push_back ((float) std::sqrt (ss / juce::jmax (1, cnt)));
        run (tailSec, {}, { n }, nullptr, nullptr);
    }
}
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File fixtures (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]) : juce::File());
    const juce::File report (argc > 2 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]) : juce::File::getCurrentWorkingDirectory().getChildFile ("RAPPORT-TESTS.md"));
    const juce::File wavDir = argc > 3 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[3]) : juce::File();
    if (wavDir != juce::File()) wavDir.createDirectory();

    const double sr = 48000.0;
    juce::TemporaryFile tmpRoot; auto libRoot = tmpRoot.getFile(); libRoot.createDirectory();
    kmh::Library::overrideRoot() = libRoot;           // bibliothèque de test, jamais celle de l'utilisateur
    juce::String md; md << "# Rapport de tests Kaméhaméha " << KMH_VERSION_STRING << "\n\n";
    int failures = 0;

    // ---------- 1) chaque preset de test : 3 notes (grave, médium, aigu)
    auto files = fixtures.findChildFiles (juce::File::findFiles, false, "*.json");
    files.sort();
    md << "## Son des presets (" << files.size() << " presets générés par l'analyse de l'interface)\n\n| Preset | Module | Type | RMS do2 / do4 / do6 | Crête | CPU | Résultat |\n|---|---|---|---|---|---|---|\n";
    double worstCpu = 0;
    for (auto& f : files)
    {
        KamehamehaProcessor proc;
        
        proc.setRateAndBufferSizeDetails (sr, 256);
        proc.prepareToPlay (sr, 256);
        auto preset = juce::JSON::parse (f);
        juce::MemoryBlock mb; f.withFileExtension ("f32").loadFileAsData (mb);
        juce::AudioBuffer<float> smp (1, (int) (mb.getSize() / sizeof (float)));
        if (smp.getNumSamples() > 0) std::memcpy (smp.getWritePointer (0), mb.getData(), mb.getSize());
        auto saved = proc.library.save (preset, smp.getNumSamples() > 0 ? &smp : nullptr, 44100.0);
        proc.loadPreset (saved, true);
        float peak = 0; bool nan = false; std::vector<float> rms; double cpu = 0;
        juce::AudioBuffer<float> rec (2, (int) (sr * 3 * 2.6));
        renderNotes (proc, { 36, 60, 84 }, 1.2, 1.4, sr, &rec, peak, nan, &rms, cpu);
        const double audioSec = 3 * 2.6;
        const double cpuPct = cpu / audioSec * 100.0;
        worstCpu = juce::jmax (worstCpu, cpuPct);
        const bool silent = *std::max_element (rms.begin(), rms.end()) < 0.003f;
        const bool ok = ! nan && ! silent && peak <= 1.0f;
        if (! ok) ++failures;
        const auto params = saved.getProperty ("params", {});
        md << "| " << f.getFileNameWithoutExtension() << " | M" << (int) saved.getProperty ("generator_module", 1)
           << (params.getProperty ("algo", "").toString().isNotEmpty() ? " " + params.getProperty ("algo", "").toString() : juce::String())
           << " | " << saved.getProperty ("mode", "").toString() << " | "
           << juce::String (rms[0], 3) << " / " << juce::String (rms[1], 3) << " / " << juce::String (rms[2], 3)
           << " | " << juce::String (peak, 2) << " | " << juce::String (cpuPct, 2) << " % | "
           << (ok ? "OK" : (nan ? "ÉCHEC (NaN)" : silent ? "ÉCHEC (silence)" : "ÉCHEC (saturation)")) << " |\n";
        if (wavDir != juce::File())
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (wavDir.getChildFile (f.getFileNameWithoutExtension() + ".wav").createOutputStream().release());
            if (os) if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (16)))
                w->writeFromAudioSampleBuffer (rec, 0, rec.getNumSamples());
        }
    }
    md << "\nPire charge processeur (un cœur, 3 notes successives + effets) : " << juce::String (worstCpu, 2) << " %\n\n";

    // ---------- 2) polyphonie : accord de 10 notes (8 voix max, vol de voix)
    {
        KamehamehaProcessor proc; 
        proc.setRateAndBufferSizeDetails (sr, 256); proc.prepareToPlay (sr, 256);
        auto all = proc.library.listAll();
        proc.loadPreset (proc.library.get ((*all.getArray())[0].getProperty ("id", "").toString()), true);
        juce::AudioBuffer<float> buf (2, 256); juce::MidiBuffer midi; bool nan = false; float peak = 0;
        for (int n = 48; n < 58; ++n) midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 120), 0);
        for (int b = 0; b < 200; ++b) { buf.clear(); proc.processBlock (buf, midi); midi.clear();
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 256; ++i) { const float v = buf.getSample (c, i); if (! std::isfinite (v)) nan = true; peak = juce::jmax (peak, std::abs (v)); } }
        const bool ok = ! nan && peak <= 1.f && proc.engine.activeVoices() <= kmh::Engine::maxVoices;
        if (! ok) ++failures;
        md << "## Polyphonie\n- [" << (ok ? "OK" : "ÉCHEC") << "] accord de 10 notes : " << proc.engine.activeVoices() << " voix actives (max 8), crête " << juce::String (peak, 2) << "\n";
    }

    // ---------- 3) bibliothèque : ID uniques, noms sans écrasement, verrou, archive, orphelin, état du projet
    {
        kmh::Library a (libRoot), b (libRoot);
        auto p = juce::JSON::parse (files[0]);
        auto s1 = a.save (p, nullptr, 44100), s2 = b.save (juce::JSON::parse (files[0]), nullptr, 44100);
        const bool idsOk = s1.getProperty ("id", "") != s2.getProperty ("id", "");
        const bool namesOk = s1.getProperty ("name", "") != s2.getProperty ("name", "");
        auto obj = new juce::DynamicObject(); obj->setProperty ("locked", true); obj->setProperty ("archived", true);
        auto locked = a.update (s1.getProperty ("id", "").toString(), juce::var (obj));
        const bool lockOk = (bool) locked.getProperty ("locked", false) && ! (bool) locked.getProperty ("archived", true);
        auto obj2 = new juce::DynamicObject(); obj2->setProperty ("archived", true);
        auto arch = a.update (s2.getProperty ("id", "").toString(), juce::var (obj2));
        const bool archOk = (bool) arch.getProperty ("archived", false) && libRoot.getChildFile ("_archive").getChildFile (s2.getProperty ("id", "").toString() + ".json").existsAsFile();
        a.addUsage (s1.getProperty ("id", "").toString(), 5);
        const bool usageOk = (int) a.get (s1.getProperty ("id", "").toString()).getProperty ("usage_count", 0) == 5;
        // orphelin : preset sample dont le wav a disparu
        auto sp = juce::JSON::parse (files[0]); sp.getDynamicObject()->setProperty ("mode", "sample");
        sp.getProperty ("sample_ref", {}).getDynamicObject()->setProperty ("hash", "deadbeef");
        auto orph = a.save (sp, nullptr, 44100);
        const bool orphanOk = (bool) orph.getProperty ("orphan", false);
        // état du projet : sauvegarde / rechargement
        KamehamehaProcessor p1; 
        p1.prepareToPlay (sr, 256); p1.loadPreset (a.get (s1.getProperty ("id", "").toString()), true);
        juce::MemoryBlock st; p1.getStateInformation (st);
        KamehamehaProcessor p2; 
        p2.prepareToPlay (sr, 256); p2.setStateInformation (st.getData(), (int) st.getSize());
        const bool stateOk = p2.getCurrentId() == p1.getCurrentId() && p2.getCurrentId().isNotEmpty();
        const bool indexOk = libRoot.getChildFile ("index.json").existsAsFile();
        // nettoyage : archiver tout ce qui n'a pas de cadenas, en une fois
        auto s3 = a.save (juce::JSON::parse (files[0]), nullptr, 44100);
        const auto listing = a.listAll();
        juce::StringArray all; for (auto& e : *listing.getArray()) all.add (e.getProperty ("id", "").toString());
        const int archivedN = (int) a.archiveMany (all);
        const bool cleanOk = archivedN >= 1 && ! (bool) a.get (s1.getProperty ("id", "").toString()).getProperty ("archived", true)
                             && (bool) a.get (s3.getProperty ("id", "").toString()).getProperty ("archived", false);
        const auto listing2 = a.listAll();
        const bool lightOk = listing2.size() > 0 && ! listing2[0].hasProperty ("params");
        for (auto [ok, label] : std::vector<std::pair<bool, const char*>> {
                 { idsOk, "deux instances : ID différents (compteur protégé)" }, { namesOk, "même nom : suffixe _b, jamais d'écrasement" },
                 { lockOk, "preset verrouillé : jamais archivé" }, { archOk, "archivage dans _archive/ (récupérable)" },
                 { usageOk, "compteur d'utilisation" }, { orphanOk, "sample disparu : preset marqué orphelin" },
                 { stateOk, "projet sauvegardé puis rechargé : même preset" }, { indexOk, "index.json unique" },
                 { cleanOk, "nettoyage : presets sans cadenas archivés en une fois, presets verrouillés gardés" },
                 { lightOk, "liste de la bibliothèque légère (prévue pour 2 500 presets)" } })
        { if (! ok) ++failures; md << "- [" << (ok ? "OK" : "ÉCHEC") << "] " << label << "\n"; }
    }

    md << "\n**" << (failures == 0 ? "Tous les tests sont OK." : juce::String (failures) + " test(s) en échec.") << "**\n";
    report.replaceWithText (md);
    std::cout << md << std::endl;
    libRoot.deleteRecursively();
    return failures == 0 ? 0 : 1;
}
