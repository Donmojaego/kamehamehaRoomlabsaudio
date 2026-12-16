#include "PluginProcessor.h"
#if ! KMH_HEADLESS
 #include "PluginEditor.h"
#endif

juce::AudioProcessorValueTreeState::ParameterLayout KamehamehaProcessor::createLayout()
{
    using P = juce::AudioParameterFloat;
    using ID = juce::ParameterID;
    auto pct = juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v * 100)) + " %"; });
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<P> (ID { "reverb", 1 }, "Reverb", juce::NormalisableRange<float> (0.f, 1.f), 0.4f, pct));
    l.add (std::make_unique<P> (ID { "delay", 1 }, "Delay", juce::NormalisableRange<float> (0.f, 1.f), 0.2f, pct));
    l.add (std::make_unique<P> (ID { "dist", 1 }, "Distorsion", juce::NormalisableRange<float> (0.f, 1.f), 0.f, pct));
    l.add (std::make_unique<P> (ID { "stutter", 1 }, "Stutter", juce::NormalisableRange<float> (0.f, 1.f), 0.f, pct));
    // MASTER : gain linéaire 0 → 2 (+6 dB de marge), 0 dB par défaut ; affiché en dB
    auto db = juce::AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction ([] (float v, int)
        { return v < 0.001f ? juce::String ("-inf dB") : juce::String (juce::Decibels::gainToDecibels (v), 1) + " dB"; });
    l.add (std::make_unique<P> (ID { "master", 1 }, "Master", juce::NormalisableRange<float> (0.f, 2.f), 1.f, db));
    return l;
}

KamehamehaProcessor::KamehamehaProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "KMH", createLayout())
{
    kmh::WaveBank::get();          // tables d'ondes construites ici (jamais sur le fil audio à la première note)
    pReverb = state.getRawParameterValue ("reverb");  pDelay = state.getRawParameterValue ("delay");
    pDist = state.getRawParameterValue ("dist");      pStutter = state.getRawParameterValue ("stutter");
    pMaster = state.getRawParameterValue ("master");
    license.start();
}

bool KamehamehaProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void KamehamehaProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    monoTmp.setSize (2, juce::jmax (16, samplesPerBlock));
    setLatencySamples (engine.getLatencySamples());          // suréchantillonnage + anticipation du limiteur (≈ 1,6 ms)
    keyboard.reset();
}

void KamehamehaProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    keyboard.processNextMidiBuffer (midi, 0, n, true);      // notes jouées à la souris / au clavier de l'interface

    double bpm = 120.0, ppq = 0.0; bool playing = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto q = pos->getPpqPosition()) ppq = *q;
            playing = pos->getIsPlaying();
        }
    hostBpm = bpm;

    if (buffer.getNumChannels() >= 2)
        engine.render (buffer, midi, n, pReverb->load(), pDelay->load(), pDist->load(), pStutter->load(), pMaster->load(), bpm, ppq, playing);
    else
    {
        if (monoTmp.getNumSamples() < n) monoTmp.setSize (2, n, false, false, true);   // seulement si l'hôte dépasse la taille annoncée
        juce::AudioBuffer<float> tmp (monoTmp.getArrayOfWritePointers(), 2, n);
        engine.render (tmp, midi, n, pReverb->load(), pDelay->load(), pDist->load(), pStutter->load(), pMaster->load(), bpm, ppq, playing);
        buffer.copyFrom (0, 0, tmp, 0, 0, n); buffer.addFrom (0, 0, tmp, 1, 0, n); buffer.applyGain (0.5f);
    }
    for (int c = buffer.getNumChannels(); --c >= 2;) buffer.clear (c, 0, n);
    if (! license.allowed()) { if (wasLicensed) buffer.applyGainRamp (0, n, 1.f, 0.f); else buffer.clear(); wasLicensed = false; }
    else wasLicensed = true;
}

bool KamehamehaProcessor::loadPreset (const juce::var& preset, bool applyFx)
{
    if (! preset.isObject()) return false;
    auto prog = std::make_shared<kmh::Program>();
    auto params = preset.getProperty ("params", juce::var());
    prog->params = kmh::SoundParams::fromVar (params);
    {
        const int gm = (int) preset.getProperty ("generator_module", prog->params.module);
        prog->params.module = gm == 3 && params.getProperty ("hyb", juce::var()).isObject() ? 3 : gm == 2 ? 2 : 1;
    }
    prog->params.sampleMode = prog->params.module != 3 && preset.getProperty ("mode", params.getProperty ("mode", "synth")).toString() == "sample";
    const auto hash = preset.getProperty ("sample_ref", juce::var()).getProperty ("hash", "").toString();
    if (hash.isNotEmpty()) library.loadSample (hash, prog->sample, prog->sampleRate);
    if (prog->hasSample()) prog->prepareSample();            // nettoyage + normalisation + niveaux filtrés (le moteur ne lit jamais le brut)
    if (prog->params.sampleMode && ! prog->clean.ok()) prog->params.sampleMode = false;   // orphelin : rejoué en synthèse
    prog->prepareTables();
    kmh::Engine::calibrate (*prog);                            // niveau cohérent d'un preset à l'autre

    graveyard.push_back (engine.getProgram());
    while (graveyard.size() > 4) graveyard.pop_front();
    engine.setProgram (prog);
    currentPreset = preset;

    if (applyFx)
    {
        auto set = [this] (const char* id, float v)
        {
            if (auto* p = state.getParameter (id)) { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (v)); p->endChangeGesture(); }
        };
        set ("reverb", prog->params.fxReverb); set ("delay", prog->params.fxDelay);
        set ("dist", prog->params.fxDist);     set ("stutter", prog->params.fxStutter);
    }
    return true;
}

bool KamehamehaProcessor::applyEdit (const juce::var& params)
{
    auto cur = engine.getProgram();
    if (cur == nullptr || ! params.isObject()) return false;
    auto prog = std::make_shared<kmh::Program> (*cur);
    prog->params = kmh::SoundParams::fromVar (params);
    const int gm = (int) params.getProperty ("generator_module", cur->params.module);
    prog->params.module = gm == 3 && params.getProperty ("hyb", juce::var()).isObject() ? 3 : gm == 2 ? 2 : 1;
    prog->params.sampleMode = prog->params.module != 3 && params.getProperty ("mode", "synth").toString() == "sample" && prog->clean.ok();
    prog->prepareTables();
    graveyard.push_back (cur);
    while (graveyard.size() > 6) graveyard.pop_front();
    engine.setProgram (prog, true);
    auto copy = juce::JSON::parse (juce::JSON::toString (currentPreset));
    if (auto* o = copy.getDynamicObject()) o->setProperty ("params", params);
    currentPreset = copy;
    return true;
}

bool KamehamehaProcessor::canEdit() const
{
    const auto st = license.status();
    return ! (bool) st.getProperty ("configured", false) || (bool) st.getProperty ("licensed", false);
}

void KamehamehaProcessor::flushUsage()
{
    const int n = engine.notesPlayed.exchange (0);
    if (n > 0) library.addUsage (getCurrentId(), n);
}

void KamehamehaProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto st = state.copyState();
    st.setProperty ("preset", juce::JSON::toString (currentPreset, true), nullptr);
    if (auto xml = st.createXml()) copyXmlToBinary (*xml, destData);
}

void KamehamehaProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto st = juce::ValueTree::fromXml (*xml);
        if (! st.hasType (state.state.getType())) return;
        const auto json = st.getProperty ("preset").toString();
        st.removeProperty ("preset", nullptr);
        state.replaceState (st);
        if (json.isNotEmpty())
        {
            const auto preset = juce::JSON::parse (json);
            if (preset.isObject())
            {
                // le projet garde sa copie du preset : il sonne pareil même si la bibliothèque a changé
                auto fresh = library.get (preset.getProperty ("id", "").toString());
                loadPreset (fresh.isObject() && ! (bool) fresh.getProperty ("missing", false) ? fresh : preset, false);
            }
        }
    }
}

juce::AudioProcessorEditor* KamehamehaProcessor::createEditor()
{
#if KMH_HEADLESS
    return nullptr;
#else
    return new KamehamehaEditor (*this);
#endif
}

#if ! KMH_HEADLESS
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KamehamehaProcessor(); }
#endif
