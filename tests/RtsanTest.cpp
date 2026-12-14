// RealtimeSanitizer test for Kamehameha Engine::render (DSP only, no plug-in framework).
// Every module (1 additive / granular, 2 FM / modal, 3 hybrid with pluck, formants, unison, extras), the arpeggiator,
// the effect slots, live edits (keepNotes), preview notes, sustain pedal, voice stealing and blocks larger than the
// prepared size all run inside a [[clang::nonblocking]] function: any allocation, free or lock there aborts the test.
// Build and run with tests/run_rtsan.sh.
#include "engine/Engine.h"
#include <iostream>
#include <cstdlib>

#if defined(__has_feature)
 #if __has_feature(realtime_sanitizer)
  #define KMH_NONBLOCKING [[clang::nonblocking]]
 #else
  #error "RTSan is NOT active (__has_feature(realtime_sanitizer) == 0)"
 #endif
#else
 #error "Compiler does not support __has_feature"
#endif

static void* volatile gRtsanSink = nullptr;

static void runAudioBlock (kmh::Engine& eng, juce::AudioBuffer<float>& out, const juce::MidiBuffer& midi, int n, double ppq) KMH_NONBLOCKING
{
#ifdef KMH_RTSAN_POSITIVE_CONTROL
    gRtsanSink = std::malloc (64);
    std::free (gRtsanSink);
#endif
    eng.render (out, midi, n, 0.35f, 0.25f, 0.15f, 0.2f, 1.0f, 120.0, ppq, true);
}

enum class Kind { additive, granular, fm, modal, hybrid, hybridPartials, hybridArp };

static juce::var obj (std::initializer_list<std::pair<const char*, juce::var>> props)
{
    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    for (auto& [k, v] : props) o->setProperty (k, v);
    return juce::var (o.get());
}

static std::shared_ptr<kmh::Program> makeProgram (Kind kind)
{
    auto prog = std::make_shared<kmh::Program>();
    juce::var p = obj ({ { "root", 220.0 }, { "vibrato", 12.0 }, { "morph", 0.3 }, { "sustain", kind == Kind::modal ? 0.0 : 0.7 } });
    auto* o = p.getDynamicObject();

    juce::Array<juce::var> parts, hidden, slots;
    for (int i = 1; i <= 8; ++i) parts.add (obj ({ { "r", i }, { "a", 1.0 / i } }));
    for (auto role : { "sub", "pair", "motion" }) hidden.add (obj ({ { "role", role }, { "lvl", 0.1 }, { "det", 8 }, { "w", 0.5 } }));
    for (auto t : { "chorus", "flanger", "room" }) slots.add (obj ({ { "t", t }, { "mix", 0.5 } }));
    o->setProperty ("partials", parts);
    o->setProperty ("hidden", hidden);
    o->setProperty ("slots", slots);

    switch (kind)
    {
        case Kind::additive: o->setProperty ("generator_module", 1); break;
        case Kind::granular: o->setProperty ("generator_module", 1); o->setProperty ("mode", "sample"); o->setProperty ("reverse", 0.3); o->setProperty ("grainPan", 0.5); break;
        case Kind::fm:       o->setProperty ("generator_module", 2); o->setProperty ("algo", "fm"); o->setProperty ("mod2", 0.3); o->setProperty ("sub", 0.3); break;
        case Kind::modal:    o->setProperty ("generator_module", 2); o->setProperty ("algo", "modal"); o->setProperty ("mode", "sample"); o->setProperty ("bow", 0.4); break;
        case Kind::hybrid: case Kind::hybridPartials: case Kind::hybridArp:
        {
            o->setProperty ("generator_module", 3);
            auto osc = [] (juce::var w, double lvl, double pm) { return obj ({ { "on", true }, { "w", w }, { "w2", 4 }, { "m", 0.3 }, { "lvl", lvl }, { "pm", pm } }); };
            juce::Array<juce::var> xs;
            for (auto role : { "octave", "attack", "mod", "air" }) xs.add (obj ({ { "role", role }, { "lvl", 0.3 }, { "pm", 2.0 }, { "oct", 1 } }));
            juce::var h = obj ({ { "a", osc (kind == Kind::hybridPartials ? juce::var ("partials") : juce::var (2), 1.0, 0.0) },
                                 { "b", osc (0, 0.3, 3.0) }, { "sub", osc (0, 0.4, 0.0) }, { "x", xs },
                                 { "uni", obj ({ { "n", 5 }, { "det", 12 }, { "w", 0.7 } }) },
                                 { "lfo", obj ({ { "rate", 5 }, { "vib", 10 }, { "morph", 0.5 }, { "delay", 0.2 } }) },
                                 { "pitch", obj ({ { "amt", 7 } }) },
                                 { "ks", obj ({ { "lvl", 0.6 } }) },
                                 { "form", obj ({ { "mix", 0.5 }, { "v", 1.5 } }) } });
            o->setProperty ("hyb", h);
            if (kind == Kind::hybridArp)
                o->setProperty ("arp", obj ({ { "on", true }, { "div", 4 }, { "pat", 2 }, { "oct", 3 }, { "swing", 0.2 } }));
            break;
        }
    }
    prog->params = kmh::SoundParams::fromVar (p);

    const double sr = 44100.0;
    prog->sampleRate = sr;
    prog->sample.setSize (1, (int) sr);
    for (int i = 0; i < prog->sample.getNumSamples(); ++i)
    {
        const double ph = std::fmod (220.0 * i / sr, 1.0);
        prog->sample.setSample (0, i, (float) (2.0 * ph - 1.0) * 0.5f);
    }
    prog->prepareSample();
    prog->prepareTables();
    kmh::Engine::calibrate (*prog);
    return prog;
}

int main()
{
    constexpr double sr = 48000.0;
    constexpr int preparedBlock = 128;

    kmh::Engine eng;
    eng.prepare (sr, preparedBlock);

    const Kind kinds[] { Kind::additive, Kind::granular, Kind::fm, Kind::modal, Kind::hybrid, Kind::hybridPartials, Kind::hybridArp };
    std::vector<std::shared_ptr<kmh::Program>> progs;
    for (auto k : kinds) progs.push_back (makeProgram (k));

    juce::AudioBuffer<float> buf128 (2, 128);
    juce::AudioBuffer<float> buf2048 (2, 2048);                 // larger than the prepared block size
    juce::AudioBuffer<float> bufMono (1, 300);
    juce::MidiBuffer midiOn, midiOff, midiPedal, midiEmpty;
    for (int note : { 48, 55, 60, 64, 67, 72, 76, 79, 84 })   // 9 notes for 8 voices: voice stealing
        midiOn.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
    midiPedal.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
    for (int note : { 48, 55, 60, 64, 67, 72, 76, 79, 84 })
        midiOff.addEvent (juce::MidiMessage::noteOff (1, note), 4);
    midiOff.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 64);

    double ppq = 0.0;
    auto block = [&] (juce::AudioBuffer<float>& b, const juce::MidiBuffer& m)
    {
        runAudioBlock (eng, b, m, b.getNumSamples(), ppq);
        ppq += b.getNumSamples() / sr * 2.0;                    // 120 BPM
    };

    std::vector<std::shared_ptr<const kmh::Program>> keep;      // the message thread keeps old programs alive, as the plug-in does
    for (size_t i = 0; i < progs.size(); ++i)
    {
        keep.push_back (eng.getProgram());
        eng.setProgram (progs[i]);
        block (buf128, midiOn);
        block (buf128, midiPedal);
        for (int k = 0; k < 40; ++k) block (buf128, midiEmpty);  // arpeggiator steps
        block (buf2048, midiEmpty);
        // live edit while notes ring (keepNotes), then a preview note
        keep.push_back (eng.getProgram());
        eng.setProgram (progs[(i + 1) % progs.size()], true);
        eng.requestPreview (62);
        block (buf128, midiEmpty);
        block (buf128, midiOff);
        for (int k = 0; k < 60; ++k) block (buf128, midiEmpty);
        block (bufMono, midiOn);                                // mono output bus, odd size larger than the prepared block
        block (bufMono, midiOff);
        for (int k = 0; k < 10; ++k) block (bufMono, midiEmpty);
    }

    std::cout << "RTSan PASS: modules 1/2/3, granular, modal, hybrid (pluck, formants, unison, extras, partials table), "
                 "arpeggiator, effect slots, live edits, preview, sustain pedal, voice stealing, oversized blocks, mono output.\n";
    return 0;
}
