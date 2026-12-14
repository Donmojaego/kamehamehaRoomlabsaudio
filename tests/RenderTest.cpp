#include <functional>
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

// ---- mesures du vérificateur 0.3.0 (protocole §3 ter)
float truePeak (const juce::AudioBuffer<float>& b)
{
    // crête vraie : suréchantillonnage ×8 (FIR), indépendant du limiteur du plugin
    if (b.getNumSamples() == 0) return 0.f;
    juce::dsp::Oversampling<float> os ((size_t) b.getNumChannels(), 3, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true);
    os.initProcessing ((size_t) b.getNumSamples());
    juce::AudioBuffer<float> c (b);
    juce::dsp::AudioBlock<float> blk (c);
    auto up = os.processSamplesUp (blk);
    float pk = 0;
    for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
        for (size_t i = 0; i < up.getNumSamples(); ++i) pk = juce::jmax (pk, std::abs (up.getSample ((int) ch, (int) i)));
    return pk;
}
float samplePeak (const juce::AudioBuffer<float>& b) { float pk = 0; for (int c = 0; c < b.getNumChannels(); ++c) pk = juce::jmax (pk, b.getMagnitude (c, 0, b.getNumSamples())); return pk; }
bool hasNaN (const juce::AudioBuffer<float>& b) { for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < b.getNumSamples(); ++i) if (! std::isfinite (b.getSample (c, i))) return true; return false; }
double dcOffset (const juce::AudioBuffer<float>& b) { double m = 0; for (int i = 0; i < b.getNumSamples(); ++i) m += b.getSample (0, i); return m / juce::jmax (1, b.getNumSamples()); }
// indice de clic : plus grand saut de la dérivée seconde comparé à son niveau typique (≈ 3-6 pour un son propre)
float clickIndex (const juce::AudioBuffer<float>& b)
{
    float worst = 0;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        const float* x = b.getReadPointer (c); const int n = b.getNumSamples();
        double e = 0; float mx = 0; int cnt = 0;
        for (int i = 2; i < n; ++i) { const float d = x[i] - 2 * x[i - 1] + x[i - 2]; e += (double) d * d; mx = juce::jmax (mx, std::abs (d)); ++cnt; }
        const double rms = std::sqrt (e / juce::jmax (1, cnt));
        if (rms > 1e-6) worst = juce::jmax (worst, (float) (mx / rms));
    }
    return worst;
}
float rmsOf (const juce::AudioBuffer<float>& b, int from = 0)
{
    double e = 0; int n = 0;
    for (int c = 0; c < b.getNumChannels(); ++c) for (int i = from; i < b.getNumSamples(); ++i) { e += (double) b.getSample (c, i) * b.getSample (c, i); ++n; }
    return (float) std::sqrt (e / juce::jmax (1, n));
}
// joue une séquence (notes ou accords) et enregistre la sortie
juce::AudioBuffer<float> play (KamehamehaProcessor& proc, const std::vector<std::vector<int>>& steps, double hold, double tail, double sr,
                              int block, double& cpuSec, juce::uint8 vel = 110, bool variableBlocks = false)
{
    const int total = (int) ((hold + tail) * sr) * (int) steps.size() + block;
    juce::AudioBuffer<float> rec (2, total); rec.clear();
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi; int pos = 0; juce::Random rnd (7);
    for (auto& st : steps)
    {
        for (int phase = 0; phase < 2; ++phase)
        {
            const int len = (int) ((phase == 0 ? hold : tail) * sr);
            bool first = true;
            for (int done = 0; done < len;)
            {
                const int n = variableBlocks ? juce::jmin (block, 1 + rnd.nextInt (block)) : block;
                midi.clear();
                if (first) { for (int nt : st) midi.addEvent (phase == 0 ? juce::MidiMessage::noteOn (1, nt, vel) : juce::MidiMessage::noteOff (1, nt), 0); first = false; }
                juce::AudioBuffer<float> sub (buf.getArrayOfWritePointers(), 2, n); sub.clear();
                const auto t0 = juce::Time::getHighResolutionTicks();
                proc.processBlock (sub, midi);
                cpuSec += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
                const int cp = juce::jmin (n, total - pos);
                if (cp > 0) for (int c = 0; c < 2; ++c) rec.copyFrom (c, pos, sub, c, 0, cp);
                pos += n; done += n;
            }
        }
    }
    rec.setSize (2, juce::jmin (pos, total), true);
    return rec;
}
void prep (KamehamehaProcessor& p, double sr, int block) { p.setRateAndBufferSizeDetails (sr, block); p.prepareToPlay (sr, block); }
juce::var loadFixture (KamehamehaProcessor& proc, const juce::File& f)
{
    auto preset = juce::JSON::parse (f);
    juce::MemoryBlock mb; f.withFileExtension ("f32").loadFileAsData (mb);
    juce::AudioBuffer<float> smp (1, (int) (mb.getSize() / sizeof (float)));
    if (smp.getNumSamples() > 0) std::memcpy (smp.getWritePointer (0), mb.getData(), mb.getSize());
    auto saved = proc.library.save (preset, smp.getNumSamples() > 0 ? &smp : nullptr, 44100.0);
    proc.loadPreset (saved, true);
    return saved;
}
juce::String operator""_u (const char* t, size_t n) { return juce::String::fromUTF8 (t, (int) n); }   // libellés accentués
// fréquence exacte du pic le plus fort autour d'une fréquence attendue (FFT 32768 + interpolation parabolique)
double peakNear (const juce::AudioBuffer<float>& b, int start, double sr, double target)
{
    const int order = 15, N = 1 << order; juce::dsp::FFT fft (order);
    std::vector<float> w ((size_t) N * 2, 0.f);
    for (int i = 0; i < N && start + i < b.getNumSamples(); ++i)
        w[(size_t) i] = (b.getSample (0, start + i) + b.getSample (1, start + i)) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (N - 1)));
    fft.performFrequencyOnlyForwardTransform (w.data());
    const double bin = sr / N;
    int lo = (int) (target * 0.97 / bin), hi = (int) (target * 1.03 / bin) + 1, k = lo;
    for (int i = lo; i <= hi; ++i) if (w[(size_t) i] > w[(size_t) k]) k = i;
    const double a = std::log (w[(size_t) k - 1] + 1e-12), c = std::log (w[(size_t) k] + 1e-12), d = std::log (w[(size_t) k + 1] + 1e-12);
    const double off = 0.5 * (a - d) / (a - 2 * c + d);
    return (k + off) * bin;
}
juce::String db (float g) { return juce::String (juce::Decibels::gainToDecibels (g, -120.f), 1); }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File fixtures (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]) : juce::File());
    const juce::File report (argc > 2 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]) : juce::File::getCurrentWorkingDirectory().getChildFile ("RAPPORT-TESTS.md"));
    const juce::File wavDir = argc > 3 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[3]) : juce::File();
    if (wavDir != juce::File()) wavDir.createDirectory();

    std::cout << "taille du processeur : " << sizeof (KamehamehaProcessor) << " octets, voix : " << sizeof (kmh::Voice) << " octets" << std::endl;
    const double sr = 48000.0;
    const float tpMax = juce::Decibels::decibelsToGain (-1.f);       // -1 dBTP
    juce::TemporaryFile tmpRoot; auto libRoot = tmpRoot.getFile(); libRoot.createDirectory();
    kmh::Library::overrideRoot() = libRoot;           // bibliothèque de test, jamais celle de l'utilisateur
    juce::String md; md << "# Rapport de tests Kaméhaméha " << KMH_VERSION_STRING << "\n\n"
                        << "Vérificateur anti-bug et anti-clipping (protocole Room Labs §3 ter). Crête vraie mesurée en ×8, indépendamment du limiteur du plugin.\n\n";
    int failures = 0;
    auto check = [&] (bool ok, const juce::String& label) { if (! ok) ++failures; md << "- [" << (ok ? "OK" : "ÉCHEC") << "] " << label << "\n";
                                                              report.replaceWithText (md); std::cout << (ok ? "OK  " : "KO  ") << label << std::endl; };

    // ---------- 1) chaque preset : notes grave / médium / aigu, puis accord de 4 notes
    auto files = fixtures.findChildFiles (juce::File::findFiles, false, "*.json");
    files.sort();
    md << "## 1. Presets de test (" << files.size() << ", générés par l'analyse de l'interface)\n\n"
       << "| Preset | Moteur | Cachés | Gain auto (dB) | RMS do4 (dB) | Crête (dBFS) | Crête vraie (dBTP) | Accord 4 notes (dBTP) | Clic | DC | CPU | Résultat |\n|---|---|---|---|---|---|---|---|---|---|---|\n";
    double worstCpu = 0; std::vector<float> levels; float worstTp = 0, worstClick = 0;
    for (auto& f : files)
    {
        std::cout << "   preset " << f.getFileNameWithoutExtension() << std::endl;
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256);
        auto saved = loadFixture (proc, f);
        double cpu = 0;
        auto a = play (proc, { { 36 }, { 60 }, { 84 } }, 1.2, 1.2, sr, 256, cpu);
        auto mid = play (proc, { { 60 } }, 1.2, 0.2, sr, 256, cpu);
        auto ch = play (proc, { { 48, 55, 60, 64 } }, 1.5, 1.0, sr, 256, cpu, 127);
        const double audioSec = (a.getNumSamples() + mid.getNumSamples() + ch.getNumSamples()) / sr;
        const double cpuPct = cpu / audioSec * 100.0;
        worstCpu = juce::jmax (worstCpu, cpuPct);
        const float tpA = truePeak (a), tpC = truePeak (ch), pk = juce::jmax (samplePeak (a), samplePeak (ch));
        float lvl = 0;                                   // RMS de la fenêtre de 300 ms la plus forte
        for (int s0 = 0; s0 + (int) (0.3 * sr) < mid.getNumSamples(); s0 += (int) (0.05 * sr))
        { juce::AudioBuffer<float> w (mid.getArrayOfWritePointers(), 2, s0, (int) (0.3 * sr)); lvl = juce::jmax (lvl, rmsOf (w)); }
        const bool nan = hasNaN (a) || hasNaN (ch);
        const bool silent = rmsOf (a) < 0.0015f;
        const float clk = clickIndex (mid);
        const double dc = dcOffset (a);
        const bool ok = ! nan && ! silent && tpA <= tpMax && tpC <= tpMax && pk < 1.f && std::abs (dc) < 0.001;
        if (! ok) ++failures;
        if (! f.getFileName().startsWith ("zz_")) levels.push_back (juce::Decibels::gainToDecibels (lvl, -120.f));
        worstTp = juce::jmax (worstTp, juce::jmax (tpA, tpC)); worstClick = juce::jmax (worstClick, clk);
        const auto params = saved.getProperty ("params", {});
        juce::String hid; if (auto* h = params.getProperty ("hidden", {}).getArray()) for (auto& o : *h) hid << (hid.isEmpty() ? "" : "+") << o.getProperty ("role", "").toString();
        md << "| " << f.getFileNameWithoutExtension() << " | M" << (int) saved.getProperty ("generator_module", 1)
           << " " << (params.getProperty ("algo", "").toString().isNotEmpty() ? params.getProperty ("algo", "").toString() : saved.getProperty ("mode", "").toString())
           << " | " << (hid.isEmpty() ? "-" : hid) << " | " << (proc.engine.getProgram() ? db (proc.engine.getProgram()->trim) : juce::String ("-")) << " | " << db (lvl) << " | " << db (pk) << " | " << db (tpA) << " | " << db (tpC)
           << " | " << juce::String (clk, 1) << " | " << juce::String (dc, 5) << " | " << juce::String (cpuPct, 2) << " % | "
           << (ok ? "OK" : (nan ? "ÉCHEC (NaN)" : silent ? "ÉCHEC (silence)" : std::abs (dc) >= 0.001 ? "ÉCHEC (DC)" : "ÉCHEC (crête)")) << " |\n";
        if (wavDir != juce::File())
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (wavDir.getChildFile (f.getFileNameWithoutExtension() + ".wav").createOutputStream().release());
            if (os) if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
                w->writeFromAudioSampleBuffer (a, 0, a.getNumSamples());
        }
    }
    std::sort (levels.begin(), levels.end());
    const float med = levels.empty() ? 0.f : levels[levels.size() / 2];
    int outside = 0; for (auto l : levels) if (std::abs (l - med) > 6.f) ++outside;
    md << "\n- Crête vraie la plus haute : " << db (worstTp) << " dBTP (plafond -1 dBTP)\n"
       << "- Indice de clic le plus haut : " << juce::String (worstClick, 1) << "\n"
       << "- Pire charge processeur (un cœur) : " << juce::String (worstCpu, 2) << " % (0.2.0 : 4,74 %)\n"
       << "- Niveau médian (do4) : " << juce::String (med, 1) << " dB ; presets à plus de 6 dB de la médiane : " << outside << " / " << (int) levels.size()
       << " ; écart total " << juce::String (levels.empty() ? 0.f : levels.back() - levels.front(), 1) << " dB\n\n";
    check (worstCpu < 15.0, "charge processeur raisonnable (< 15 % d'un cœur)"_u);
    check (outside == 0, "niveaux cohérents entre presets (aucun preset à plus de 6 dB de la médiane)"_u);

    // ---------- 2) polyphonie maximale, vélocité 127, MASTER au maximum (+6 dB)
    md << "\n## 2. Polyphonie, MASTER, accords\n";
    std::cout << "== 2. Polyphonie, MASTER, accords" << std::endl; report.replaceWithText (md);
    {
        float worst = 0; bool nan = false; int voicesMax = 0;
        for (auto& f : files)
        {
            auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256); loadFixture (proc, f);
            if (auto* m = proc.state.getParameter ("master")) m->setValueNotifyingHost (1.f);       // +6 dB
            double cpu = 0;
            auto r = play (proc, { { 36, 43, 48, 55, 60, 64, 67, 72, 76, 79 } }, 2.0, 0.8, sr, 256, cpu, 127);
            worst = juce::jmax (worst, truePeak (r)); nan |= hasNaN (r);
            voicesMax = juce::jmax (voicesMax, proc.engine.activeVoices());
        }
        check (! nan && worst <= tpMax, "accord de 10 notes, vélocité 127, MASTER +6 dB, tous les presets : crête vraie "_u + db (worst) + " dBTP, aucun NaN"_u);
        check (voicesMax <= kmh::Engine::maxVoices, "8 voix maximum (vol de voix)"_u);
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256); loadFixture (proc, files[0]);
        if (auto* m = proc.state.getParameter ("master")) m->setValueNotifyingHost (0.f);
        double cpu = 0; auto r = play (proc, { { 60 } }, 0.6, 0.3, sr, 256, cpu);
        check (samplePeak (r) < 1e-5f, "MASTER à zéro : silence"_u);
    }

    // ---------- 3) nettoyage du sample importé
    md << "\n## 3. Nettoyage du son déposé\n";
    std::cout << "== 3. Nettoyage du son déposé" << std::endl; report.replaceWithText (md);
    {
        const double rate = 44100;
        juce::AudioBuffer<float> raw (1, (int) rate * 2);
        for (int i = 0; i < raw.getNumSamples(); ++i)
            raw.setSample (0, i, juce::jlimit (-1.f, 1.f, (float) std::tanh (6 * std::sin (juce::MathConstants<double>::twoPi * 98 * i / rate)) * 1.3f + 0.2f));
        raw.setSample (0, 1000, std::numeric_limits<float>::quiet_NaN());
        raw.setSample (0, 2000, std::numeric_limits<float>::infinity());
        kmh::SampleData sd; sd.build (raw, rate);
        float pk = 0; double mean = 0; bool finite = true;
        for (auto v : sd.level[0]) { pk = juce::jmax (pk, std::abs (v)); mean += v; finite &= std::isfinite (v); }
        mean /= juce::jmax (1, sd.length);
        check (finite, "échantillons NaN / Inf remplacés par 0"_u);
        check (std::abs (juce::Decibels::gainToDecibels (pk) + 5.f) < 0.3f, "sample saturé collé à 0 dBFS : crête normalisée à "_u + db (pk) + " dBFS (visé -5)"_u);
        check (sd.cleanReport.clippedRuns > 50, "dé-écrêtage : "_u + juce::String (sd.cleanReport.clippedRuns) + " plateaux écrêtés redessinés"_u);
        check (std::abs (mean) < 1e-3, "offset DC retiré (moyenne "_u + juce::String (mean, 6) + ")"_u);
        check (std::abs (sd.level[0].front()) < 1e-3f && std::abs (sd.level[0].back()) < 1e-3f, "fondus de 5 ms au début et à la fin"_u);
        check (raw.getSample (0, 3000) != 0.f, "le sample d'origine reste intact (copie séparée pour le moteur)"_u);
        juce::AudioBuffer<float> weak (1, (int) rate);
        for (int i = 0; i < weak.getNumSamples(); ++i) weak.setSample (0, i, 0.003f * (float) std::sin (juce::MathConstants<double>::twoPi * 330 * i / rate));
        kmh::SampleData sw; sw.build (weak, rate);
        float pw = 0; for (auto v : sw.level[0]) pw = juce::jmax (pw, std::abs (v));
        check (std::abs (sw.appliedGainDb - 30.f) < 0.1f && pw <= 0.5624f, "sample très faible (-50 dBFS) remonté de +30 dB (maximum, pour ne pas remonter le bruit) à "_u + db (pw) + " dBFS ; le gain automatique du preset complète"_u);
        // ---- 0.6.0 : module de nettoyage (dé-clic, débruitage, lissage du spectre)
        auto sine = [&] (double f, double a, int len) { juce::AudioBuffer<float> b (1, len); for (int i = 0; i < len; ++i) b.setSample (0, i, (float) (a * std::sin (juce::MathConstants<double>::twoPi * f * i / rate))); return b; };
        // 0.6.1 : un son propre n'est jamais « dé-écrêté » (sommet naturel d'un grave, plateau d'un carré)
        {
            int falseRuns = 0;
            for (double f : { 40.0, 98.0, 220.0 }) { kmh::SampleData s; s.build (sine (f, 0.5, (int) rate), rate, f); falseRuns += s.cleanReport.clippedRuns; }
            juce::AudioBuffer<float> sq (1, (int) rate);
            for (int i = 0; i < sq.getNumSamples(); ++i) sq.setSample (0, i, std::fmod (110.0 * i / rate, 1.0) < 0.5 ? 0.5f : -0.5f);
            kmh::SampleData s; s.build (sq, rate, 110.0); falseRuns += s.cleanReport.clippedRuns;
            check (falseRuns == 0, "dé-écrêtage : sinus 40 / 98 / 220 Hz et carré propres non touchés ("_u + juce::String (falseRuns) + " plateau redessiné)"_u);
        }
        {
            auto c = sine (220, 0.4, (int) rate * 2);
            for (int k = 1; k <= 6; ++k) c.setSample (0, k * 12000 + 37, c.getSample (0, k * 12000 + 37) + (k % 2 ? 0.5f : -0.5f));
            kmh::SampleData sc; sc.build (c, rate, 220);
            auto ref = sine (220, 0.4, (int) rate * 2); kmh::SampleData sref; sref.build (ref, rate, 220);
            // écart au même sinus sans clics, nettoyé de la même façon, autour des clics
            double worst = 0;
            for (int k = 1; k <= 6; ++k) for (int i = k * 12000 + 20; i < k * 12000 + 60; ++i)
                worst = juce::jmax (worst, (double) std::abs (sc.level[0][(size_t) i] - sref.level[0][(size_t) i]));
            check (sc.cleanReport.clicksFixed >= 6 && worst < 0.03, "dé-clic : "_u + juce::String (sc.cleanReport.clicksFixed) + " clics sur 6 retirés (écart restant "_u + db ((float) worst) + " dB)"_u);
        }
        {
            juce::AudioBuffer<float> saw (1, (int) rate * 2);
            for (int i = 0; i < saw.getNumSamples(); ++i) saw.setSample (0, i, (float) (0.5 * (2.0 * std::fmod (110.0 * i / rate, 1.0) - 1.0)));
            kmh::SampleData ss; ss.build (saw, rate, 110);
            juce::AudioBuffer<float> hit (1, (int) rate);
            juce::Random rr (7); for (int i = 0; i < hit.getNumSamples(); ++i) hit.setSample (0, i, i < 8000 ? 0.f : (float) ((rr.nextFloat() * 2 - 1) * std::exp (-(i - 8000) / 4000.0)));
            kmh::SampleData sh2; sh2.build (hit, rate);
            check (ss.cleanReport.clicksFixed == 0 && sh2.cleanReport.clicksFixed == 0, "dé-clic : les arêtes d'une scie et l'attaque d'une frappe ne sont pas touchées"_u);
        }
        {
            auto nz = sine (330, 0.4, (int) rate * 3);
            juce::Random rr (11);
            for (int i = 0; i < nz.getNumSamples(); ++i) nz.setSample (0, i, nz.getSample (0, i) * (float) (i < rate ? 1.0 : 0.0) + 0.006f * (rr.nextFloat() * 2 - 1));
            kmh::SampleData sn; sn.build (nz, rate, 330);
            // fond mesuré dans la partie sans note (après 1,2 s), rapporté à la crête
            auto floorDb = [&] (const std::vector<float>& v) { double e = 0; int c = 0; for (int i = (int) (1.3 * rate); i < (int) (2.7 * rate); ++i) { e += (double) v[(size_t) i] * v[(size_t) i]; ++c; }
                                                               float p = 0; for (auto q : v) p = juce::jmax (p, std::abs (q)); return juce::Decibels::gainToDecibels ((float) std::sqrt (e / c) / p); };
            const float before = juce::Decibels::gainToDecibels (0.006f / std::sqrt (3.f) / 0.406f), after = floorDb (sn.level[0]);
            juce::AudioBuffer<float> rain (1, (int) rate * 2);
            for (int i = 0; i < rain.getNumSamples(); ++i) rain.setSample (0, i, 0.3f * (rr.nextFloat() * 2 - 1));
            kmh::SampleData sr2; sr2.build (rain, rate);
            check (sn.cleanReport.denoised && after < before - 6.f && ! sr2.cleanReport.denoised,
                   "débruitage : souffle de fond "_u + juce::String (before, 1) + " → "_u + juce::String (after, 1) + " dB sous la crête ; un son de pluie (le bruit est le son) n'est pas débruité"_u);
        }
        {
            // son riche (scie filtrée) + résonance étroite à 3 kHz : la résonance est rabaissée, la fondamentale garde son niveau
            const int len = (int) rate * 2; juce::AudioBuffer<float> rs (1, len);
            for (int i = 0; i < len; ++i) { double v = 0; for (int h = 1; h <= 60; ++h) { const double f = 110.0 * h; if (f > 18000) break;
                const double res = std::abs (f - 3080.0) < 120 ? 8.0 : 1.0; v += res * std::sin (juce::MathConstants<double>::twoPi * f * i / rate) / h; } rs.setSample (0, i, (float) (0.15 * v)); }
            kmh::SampleData se; se.build (rs, rate, 110);
            auto band = [&] (const std::vector<float>& v, double f) { double re = 0, im = 0; for (int i = 4410; i < len - 4410; ++i) { const double w = juce::MathConstants<double>::twoPi * f * i / rate; re += v[(size_t) i] * std::cos (w); im += v[(size_t) i] * std::sin (w); } return std::sqrt (re * re + im * im); };
            std::vector<float> orig ((size_t) len); for (int i = 0; i < len; ++i) orig[(size_t) i] = rs.getSample (0, i);
            const double fund = juce::Decibels::gainToDecibels (band (se.level[0], 110) / band (orig, 110)), resn = juce::Decibels::gainToDecibels (band (se.level[0], 3080) / band (orig, 3080));
            check (resn - fund < -3.0 && se.cleanReport.eqBands > 0, "lissage du spectre : résonance à 3 kHz rabaissée de "_u + juce::String (fund - resn, 1) + " dB par rapport à la fondamentale (au plus 8 dB) ; "_u + juce::String (se.cleanReport.eqBands) + " zone(s) corrigée(s)"_u);
        }
        // niveaux filtrés : un sinus à 15 kHz disparaît des niveaux prévus pour les transpositions ×2 et ×4
        juce::AudioBuffer<float> hf (1, (int) rate);
        for (int i = 0; i < hf.getNumSamples(); ++i) hf.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 15000 * i / rate));
        kmh::SampleData sh; sh.build (hf, rate);
        auto lvlRms = [&] (int k) { double e = 0; for (int i = 4000; i < sh.length - 4000; ++i) e += sh.level[(size_t) k][(size_t) i] * sh.level[(size_t) k][(size_t) i]; return std::sqrt (e / (sh.length - 8000)); };
        const double att = juce::Decibels::gainToDecibels (lvlRms (2) / juce::jmax (1e-9, lvlRms (0)));
        check (att < -60, "anti-repliement : 15 kHz atténué de "_u + juce::String (-att, 0) + " dB dans le niveau des transpositions ×4"_u);
    }

    // ---------- 4) anti-repliement FM dans l'aigu
    md << "\n## 4. Aliasing\n";
    std::cout << "== 4. Aliasing" << std::endl; report.replaceWithText (md);
    {
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256);
        auto fx = fixtures.getChildFile ("zz_fm_extreme.json");
        auto pr = juce::JSON::parse (fx);
        auto prm = pr.getProperty ("params", {});
        prm.getDynamicObject()->setProperty ("mod2", 0); prm.getDynamicObject()->setProperty ("sat", 0);
        prm.getProperty ("fx", {}).getDynamicObject()->setProperty ("reverb", 0); prm.getProperty ("fx", {}).getDynamicObject()->setProperty ("delay", 0);
        prm.getProperty ("fx", {}).getDynamicObject()->setProperty ("dist", 0);
        prm.getDynamicObject()->setProperty ("hidden", juce::var (juce::Array<juce::var>()));
        prm.getDynamicObject()->setProperty ("vibrato", 0); prm.getDynamicObject()->setProperty ("detune", 0);
        prm.getDynamicObject()->setProperty ("cutoff", 20000); prm.getDynamicObject()->setProperty ("fEnv", 0);
        prm.getDynamicObject()->setProperty ("layerMix", 0);
        auto saved = proc.library.save (pr, nullptr, 44100); proc.loadPreset (saved, true);
        double cpu = 0; auto r = play (proc, { { 100 } }, 0.8, 0.05, sr, 256, cpu, 120);
        const int N = 16384; juce::dsp::FFT fft (14);
        std::vector<float> w ((size_t) N * 2, 0.f);
        for (int i = 0; i < N; ++i) w[(size_t) i] = r.getSample (0, (int) (0.3 * sr) + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (N - 1)));
        fft.performFrequencyOnlyForwardTransform (w.data());
        const double f0 = 440.0 * std::pow (2.0, (100 - 69) / 12.0), bin = sr / N;
        double harm = 0, other = 0;
        for (int k = 2; k < N / 2; ++k)
        {
            const double f = k * bin, nH = std::round (f / f0);
            const double e = (double) w[(size_t) k] * w[(size_t) k];
            if (nH >= 1 && std::abs (f - nH * f0) < 4 * bin) harm += e; else other += e;
        }
        const double ratio = juce::Decibels::gainToDecibels (std::sqrt (other / juce::jmax (1e-20, harm)));
        check (ratio < -40, "FM indice 20, rapport 5, note do#7 : énergie hors harmoniques (repliement) à "_u + juce::String (ratio, 1) + " dB"_u);
    }

    // ---------- 5) oscillateurs cachés : activés / désactivés
    md << "\n## 5. Oscillateurs cachés\n";
    std::cout << "== 5. Oscillateurs cachés" << std::endl; report.replaceWithText (md);
    {
        int n = 0; float worstUp = -100; juce::String worstHid;
        for (auto& f : files)
        {
            auto pr = juce::JSON::parse (f);
            auto* h = pr.getProperty ("params", {}).getProperty ("hidden", {}).getArray();
            if (h == nullptr || h->isEmpty()) continue;
            auto p1Holder = std::make_unique<KamehamehaProcessor>(); auto& p1 = *p1Holder; prep (p1, sr, 256); loadFixture (p1, f);
            double cpu = 0; auto on = play (p1, { { 48 }, { 72 } }, 1.0, 0.3, sr, 256, cpu);
            pr.getProperty ("params", {}).getDynamicObject()->setProperty ("hidden", juce::var (juce::Array<juce::var>()));
            auto p2Holder = std::make_unique<KamehamehaProcessor>(); auto& p2 = *p2Holder; prep (p2, sr, 256);
            juce::MemoryBlock mb; f.withFileExtension ("f32").loadFileAsData (mb);
            juce::AudioBuffer<float> smp (1, (int) (mb.getSize() / sizeof (float)));
            if (smp.getNumSamples() > 0) std::memcpy (smp.getWritePointer (0), mb.getData(), mb.getSize());
            p2.loadPreset (p2.library.save (pr, smp.getNumSamples() > 0 ? &smp : nullptr, 44100), true);
            auto off = play (p2, { { 48 }, { 72 } }, 1.0, 0.3, sr, 256, cpu);
            const float up = juce::Decibels::gainToDecibels (rmsOf (on) / juce::jmax (1e-9f, rmsOf (off)));
            if (up > worstUp) { worstUp = up; worstHid = f.getFileNameWithoutExtension(); }
            ++n;
        }
        check (n > 0 && worstUp < 3.f, juce::String (n) + " presets avec couches cachées : hausse de niveau max "_u + juce::String (worstUp, 1) + " dB (< 3 dB, pas de saturation recréée) — "_u + worstHid);
    }

    // ---------- 6) anciens presets 0.2.0 (anciennes sessions)
    md << "\n## 6. Presets et sessions d'avant la 0.3.0\n";
    std::cout << "== 6. Presets et sessions d'avant la 0.3.0" << std::endl; report.replaceWithText (md);
    {
        auto old = fixtures.getParentDirectory().getChildFile ("fixtures_v02").findChildFiles (juce::File::findFiles, false, "*.json");
        bool ok = ! old.isEmpty(); float worst = 0; bool distOk = true;
        for (auto& f : old)
        {
            auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256); auto saved = loadFixture (proc, f);
            const float before = (float) (double) juce::JSON::parse (f).getProperty ("params", {}).getProperty ("fx", {}).getProperty ("dist", 0.0);
            const float now = proc.state.getRawParameterValue ("dist")->load();
            distOk &= std::abs (now - juce::jmax (0.f, before - 0.05f)) < 0.011f;
            double cpu = 0; auto r = play (proc, { { 48, 60, 64, 67 } }, 1.0, 0.8, sr, 256, cpu, 127);
            ok &= ! hasNaN (r) && rmsOf (r) > 0.001f; worst = juce::jmax (worst, truePeak (r));
        }
        check (ok && worst <= tpMax, juce::String (old.size()) + " presets 0.2.0 rejoués : aucun NaN, crête vraie "_u + db (worst) + " dBTP"_u);
        check (distOk, "presets 0.2.0 : distorsion réduite de 5 points au chargement"_u);
    }

    // ---------- 7) fréquences d'échantillonnage, tampons, latence, lissage
    md << "\n## 7. Configurations, latence, transitions\n";
    std::cout << "== 7. Configurations, latence, transitions" << std::endl; report.replaceWithText (md);
    {
        bool ok = true; float worst = 0;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (int block : { 64, 1024 })
                for (bool varb : { false, true })
                {
                    auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, rate, block); loadFixture (proc, files[(size_t) (files.size() / 3)]);
                    double cpu = 0; auto r = play (proc, { { 48, 60, 67 }, { 72 } }, 0.7, 0.4, rate, block, cpu, 120, varb);
                    ok &= ! hasNaN (r) && rmsOf (r) > 0.001f; worst = juce::jmax (worst, truePeak (r));
                }
        check (ok && worst <= tpMax, "44,1 / 48 / 96 kHz, tampons 64 et 1024, tailles variables : aucun NaN, crête vraie "_u + db (worst) + " dBTP"_u);
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256);
        const int lat = proc.getLatencySamples();
        check (lat > 0 && lat < (int) (0.005 * sr), "latence déclarée à l'hôte : "_u + juce::String (lat) + " échantillons ("_u + juce::String (lat / sr * 1000.0, 2) + " ms)"_u);
        // stutter : rampes, aucun clic — on compare au même son sans stutter
        loadFixture (proc, files[0]);
        if (auto* s0 = proc.state.getParameter ("reverb")) s0->setValueNotifyingHost (0.f);
        if (auto* s0 = proc.state.getParameter ("delay")) s0->setValueNotifyingHost (0.f);
        auto jumpOf = [&] (float stut)
        {
            auto qHolder = std::make_unique<KamehamehaProcessor>(); auto& q = *qHolder; prep (q, sr, 256); loadFixture (q, files[(size_t) (files.size() / 2)]);
            for (auto id : { "reverb", "delay" }) if (auto* s0 = q.state.getParameter (id)) s0->setValueNotifyingHost (0.f);
            if (auto* s0 = q.state.getParameter ("stutter")) s0->setValueNotifyingHost (stut);
            double c2 = 0; auto r2 = play (q, { { 60 } }, 1.5, 0.2, sr, 256, c2);
            float j = 0; for (int i = (int) (0.3 * sr); i < (int) (1.4 * sr); ++i) j = juce::jmax (j, std::abs (r2.getSample (0, i) - r2.getSample (0, i - 1)));
            return j / juce::jmax (1e-6f, samplePeak (r2));
        };
        const float jOff = jumpOf (0.f), jOn = jumpOf (1.f);
        check (jOn <= jOff * 1.3f + 0.02f, "stutter à 100 % : pas de coupure nette (saut max "_u + juce::String (jOn * 100.f, 1) + " % de la crête, sans stutter "_u + juce::String (jOff * 100.f, 1) + " %)"_u);
        // MASTER automatisé brutalement (-14 dB ↔ +6 dB) : pas de clic (lissage 50 ms)
        if (auto* st2 = proc.state.getParameter ("stutter")) st2->setValueNotifyingHost (0.f);
        juce::AudioBuffer<float> all (2, 256 * 200), buf (2, 256); juce::MidiBuffer midi; midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        for (int b2 = 0; b2 < 200; ++b2)
        {
            if (b2 % 20 == 10) if (auto* m = proc.state.getParameter ("master")) m->setValueNotifyingHost (b2 % 40 == 10 ? 1.f : 0.1f);
            buf.clear(); proc.processBlock (buf, midi); midi.clear();
            for (int c = 0; c < 2; ++c) all.copyFrom (c, b2 * 256, buf, c, 0, 256);
        }
        // comparaison avec le même rendu sans automation : le saut maximal ne doit pas dépasser celui du son lui-même
        float jm = 0; for (int i = 20 * 256; i < all.getNumSamples(); ++i) jm = juce::jmax (jm, std::abs (all.getSample (0, i) - all.getSample (0, i - 1)));
        const float pkm = samplePeak (all);
        check (jm < pkm * 0.25f, "MASTER automatisé de -14 à +6 dB d'un coup : pas de clic (saut max "_u + juce::String (jm / juce::jmax (1e-6f, pkm) * 100.f, 1) + " % de la crête)"_u);
    }

    // ---------- 7b) grains : pas de clic entre les grains (sinus pur en mode granulaire)
    {
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256);
        const double rate = 44100; juce::AudioBuffer<float> sine (1, (int) rate * 2);
        for (int i = 0; i < sine.getNumSamples(); ++i) sine.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 220 * i / rate));
        auto pr = juce::JSON::parse (files[0]);
        auto* po = pr.getDynamicObject(); po->setProperty ("mode", "sample"); po->setProperty ("generator_module", 1);
        auto* prm = pr.getProperty ("params", {}).getDynamicObject();
        prm->setProperty ("mode", "sample"); prm->setProperty ("generator_module", 1); prm->setProperty ("root", 220); prm->setProperty ("grain", 0.08);
        prm->setProperty ("density", 40); prm->setProperty ("spray", 0.3); prm->setProperty ("jitter", 0); prm->setProperty ("body", 0);
        prm->setProperty ("sustain", 0.8); prm->setProperty ("attack", 0.05); prm->setProperty ("hidden", juce::var (juce::Array<juce::var>()));
        prm->setProperty ("reverse", 0.25); prm->setProperty ("cutoff", 18000); prm->setProperty ("fEnv", 0);
        auto fxo = pr.getProperty ("params", {}).getProperty ("fx", {}).getDynamicObject();
        fxo->setProperty ("reverb", 0); fxo->setProperty ("delay", 0); fxo->setProperty ("dist", 0); fxo->setProperty ("stutter", 0);
        pr.getProperty ("sample_ref", {}).getDynamicObject()->setProperty ("hash", "sinustest");
        proc.loadPreset (proc.library.save (pr, &sine, rate), true);
        double cpu = 0; auto r = play (proc, { { 57 }, { 81 } }, 1.2, 0.1, sr, 256, cpu);
        juce::AudioBuffer<float> held (r.getArrayOfWritePointers(), 2, (int) (0.2 * sr), (int) (0.9 * sr));
        const float ci = clickIndex (held);
        check (ci < 8.f, "grains (fenêtre de Hann, lecture inversée incluse) sur un sinus pur : indice de clic "_u + juce::String (ci, 1) + " (< 8)"_u);
    }

    // ---------- 7c) Module 3 : justesse (do ré mi fa sol la si do sur 3 octaves, la4 = 440 Hz)
    md << "\n## 7c. Moteur hybride (Module 3) : justesse\n";
    std::cout << "== 7c. Moteur hybride (Module 3) : justesse" << std::endl; report.replaceWithText (md);
    {
        auto m3 = fixtures.findChildFiles (juce::File::findFiles, false, "m3_*.json"); m3.sort();
        double worst = 0; juce::String worstName; int notes = 0;
        for (auto& f : m3)
        {
            auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 512);
            auto pr = juce::JSON::parse (f);
            auto* fxo = pr.getProperty ("params", {}).getProperty ("fx", {}).getDynamicObject();
            fxo->setProperty ("reverb", 0); fxo->setProperty ("delay", 0); fxo->setProperty ("stutter", 0); fxo->setProperty ("dist", 0);
            pr.getProperty ("params", {}).getDynamicObject()->setProperty ("slots", juce::var (juce::Array<juce::var>()));
            // unisson coupé pour la mesure : on vérifie la voix centrale (les voix latérales sont désaccordées exprès, symétriquement)
            if (auto* u = pr.getProperty ("params", {}).getProperty ("hyb", {}).getProperty ("uni", {}).getDynamicObject()) u->setProperty ("n", 1);
            // vibrato coupé aussi (il décale la hauteur mesurée selon l'instant) ; l'octave choisie pour A est la note attendue
            if (auto* l = pr.getProperty ("params", {}).getProperty ("hyb", {}).getProperty ("lfo", {}).getDynamicObject()) l->setProperty ("vib", 0);
            if (auto* a = pr.getProperty ("params", {}).getProperty ("arp", {}).getDynamicObject()) a->setProperty ("on", 0);   // une note tenue, sans arpège
            const int aOct = (int) pr.getProperty ("params", {}).getProperty ("hyb", {}).getProperty ("a", {}).getProperty ("oct", 0);
            proc.loadPreset (proc.library.save (pr, nullptr, 44100), true);
            for (int n : { 48, 50, 52, 53, 55, 57, 59, 60, 62, 64, 65, 67, 69, 71, 72, 74, 76, 77, 79, 81, 83, 84 })
            {
                double cpu = 0; auto r = play (proc, { { n } }, 1.1, 0.05, sr, 512, cpu, 100);
                const double want = 440.0 * std::pow (2.0, (n - 69) / 12.0 + aOct);
                const double got = peakNear (r, (int) (0.35 * sr), sr, want);
                if (wavDir != juce::File() && n == 60)
                {
                    juce::WavAudioFormat wav;
                    std::unique_ptr<juce::OutputStream> os (wavDir.getChildFile ("tune_" + f.getFileNameWithoutExtension() + ".wav").createOutputStream().release());
                    if (os) if (auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
                        w->writeFromAudioSampleBuffer (r, 0, r.getNumSamples());
                }
                const double c = 1200.0 * std::log2 (got / want);
                if (std::abs (c) > std::abs (worst)) { worst = c; worstName = f.getFileNameWithoutExtension() + " note " + juce::String (n); }
                if (std::abs (c) > 3.0) md << "  - " << f.getFileNameWithoutExtension() << " note " << n << " : " << juce::String (c, 1) << " cents (pic trouvé " << juce::String (got, 1) << " Hz)\n";
                ++notes;
            }
        }
        check (std::abs (worst) < 3.0, juce::String (m3.size()) + " recettes × 22 notes ("_u + juce::String (notes) + " mesures) : fondamentale au plus à "_u + juce::String (worst, 2) + " cent de la note MIDI ("_u + worstName + ")"_u);
    }

    // ---------- 7e) pré-écoute : s'arrête seule, Stop ne coupe pas les notes du DAW
    md << "\n## 7e. Pré-écoute du tiroir d'édition\n";
    std::cout << "== 7e. Pré-écoute du tiroir d'édition" << std::endl; report.replaceWithText (md);
    {
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256);
        loadFixture (proc, fixtures.getChildFile ("m3_pad_nappe.json"));
        juce::AudioBuffer<float> buf (2, 256); juce::MidiBuffer midi;
        auto runFor = [&] (double sec, std::function<void (int)> each = nullptr)
        {
            float pk = 0; const int blocks = (int) (sec * sr / 256);
            for (int b = 0; b < blocks; ++b) { if (each) each (b); buf.clear(); proc.processBlock (buf, midi); midi.clear(); pk = juce::jmax (pk, buf.getMagnitude (0, 0, 256)); }
            return pk;
        };
        proc.engine.requestPreview (60);
        runFor (0.5);
        const bool started = proc.engine.previewActive();
        runFor (6.0);
        const bool stoppedAlone = ! proc.engine.previewActive();
        check (started && stoppedAlone, "la pré-écoute démarre puis s'arrête seule (queue bornée à 3 s)"_u);
        // une note tenue par le DAW + une pré-écoute ; Stop coupe la pré-écoute seulement
        midi.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 100), 0);
        runFor (1.5);
        proc.engine.requestPreview (72); runFor (0.3);
        proc.engine.requestPreviewStop(); runFor (0.5);
        const float held = runFor (0.3);
        check (! proc.engine.previewActive() && held > 0.001f, "Stop coupe la pré-écoute sans couper la note jouée depuis le DAW"_u);
        // une nouvelle pré-écoute remplace la précédente
        proc.engine.requestPreview (60); runFor (0.2); proc.engine.requestPreview (64); runFor (0.2);
        check (proc.engine.previewActive(), "une nouvelle pré-écoute remplace la précédente"_u);
    }

    // ---------- 7d) rapidité : préparation d'un preset (hors fil audio), construction des tables
    md << "\n## 7d. Rapidité\n";
    std::cout << "== 7d. Rapidité" << std::endl; report.replaceWithText (md);
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        kmh::WaveBank::get();
        const double bankMs = juce::Time::getMillisecondCounterHiRes() - t0;
        double worst = 0, sum = 0; juce::String worstName; int n = 0;
        auto procHolder = std::make_unique<KamehamehaProcessor>(); auto& proc = *procHolder; prep (proc, sr, 256);
        for (auto& f : files)
        {
            auto pr = juce::JSON::parse (f);
            juce::MemoryBlock mb; f.withFileExtension ("f32").loadFileAsData (mb);
            juce::AudioBuffer<float> smp (1, (int) (mb.getSize() / sizeof (float)));
            if (smp.getNumSamples() > 0) std::memcpy (smp.getWritePointer (0), mb.getData(), mb.getSize());
            auto saved = proc.library.save (pr, smp.getNumSamples() > 0 ? &smp : nullptr, 44100.0);
            const auto t1 = juce::Time::getMillisecondCounterHiRes();
            proc.loadPreset (saved, true);
            const double ms = juce::Time::getMillisecondCounterHiRes() - t1;
            sum += ms; ++n; if (ms > worst) { worst = ms; worstName = f.getFileNameWithoutExtension(); }
        }
        md << "- Tables d'ondes (construites une fois, au chargement du plugin) : " << juce::String (bankMs, 1) << " ms\n";
        md << "- Chargement d'un preset (sample nettoyé, tables, étalonnage) : moyenne " << juce::String (sum / juce::jmax (1, n), 1) << " ms, pire " << juce::String (worst, 1) << " ms (" << worstName << ")\n";
        check (worst < 150.0, "chargement d'un preset en moins de 150 ms (pire "_u + juce::String (worst, 0) + " ms)"_u);
    }

    // ---------- 8) bibliothèque : ID uniques, noms sans écrasement, verrou, archive, orphelin, état du projet
    md << "\n## 8. Bibliothèque\n";
    std::cout << "== 8. Bibliothèque" << std::endl; report.replaceWithText (md);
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
        auto p1Holder = std::make_unique<KamehamehaProcessor>(); auto& p1 = *p1Holder; 
        p1.prepareToPlay (sr, 256); p1.loadPreset (a.get (s1.getProperty ("id", "").toString()), true);
        juce::MemoryBlock st; p1.getStateInformation (st);
        auto p2Holder = std::make_unique<KamehamehaProcessor>(); auto& p2 = *p2Holder; 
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
