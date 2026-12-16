#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "engine/Engine.h"
#include "library/Library.h"
#include "RLLicense.h"
#include <deque>

class KamehamehaProcessor : public juce::AudioProcessor
{
public:
    KamehamehaProcessor();
    ~KamehamehaProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }
    // pas de liste de programmes côté hôte (leçon Tortue Génial : FL Studio change de programme au chargement)
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // preset courant (thread message)
    bool loadPreset (const juce::var& preset, bool applyFx);
    // tiroir d'édition : nouveaux réglages du son en cours, appliqués sans couper les notes (sample et gain automatique conservés)
    bool applyEdit (const juce::var& params);
    bool canEdit() const;              // licence payante (ou licences pas encore configurées : mode test)
    juce::var getCurrentPreset() const { return currentPreset; }
    juce::String getCurrentId() const { return currentPreset.getProperty ("id", "").toString(); }
    void flushUsage();

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    juce::AudioProcessorValueTreeState state;
    juce::MidiKeyboardState keyboard;
    kmh::Engine engine;
    kmh::Library library;
    std::atomic<double> hostBpm { 120.0 };
    rl::License license;                        // Moonbase (réglages : licensing.json)

private:
    juce::var currentPreset;
    bool wasLicensed = true;
    juce::AudioBuffer<float> monoTmp;          // sortie mono : tampon stéréo préparé d'avance (aucune allocation dans le fil audio)
    std::deque<std::shared_ptr<const kmh::Program>> graveyard;
    std::atomic<float>* pReverb = nullptr; std::atomic<float>* pDelay = nullptr; std::atomic<float>* pDist = nullptr;
    std::atomic<float>* pStutter = nullptr; std::atomic<float>* pMaster = nullptr;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KamehamehaProcessor)
};
