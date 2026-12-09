#pragma once
#include "Voice.h"
#include "FxChain.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>
#include <atomic>

namespace kmh
{
// Un preset prêt à jouer : paramètres + sample source éventuel (mono).
struct Program
{
    SoundParams params;
    juce::AudioBuffer<float> sample;   // sample d'origine conservé tel quel (vide si synthèse pure ou sample absent)
    double sampleRate = 44100;
    SampleData clean;                  // version nettoyée / normalisée / filtrée, la seule lue par le moteur
    std::shared_ptr<WaveTable> partialsTable;   // forme d'onde tirée des partiels du son déposé (Module 3)
    void prepareTables();
    float trim = 1.f;                  // gain automatique du preset (niveaux cohérents d'un preset à l'autre)
    float measured = 0.f;              // niveau mesuré avant correction (rapport de tests)
    bool hasSample() const { return sample.getNumSamples() > 64; }
    void prepareSample() { clean.build (sample, sampleRate); }
};

class Engine
{
public:
    static constexpr int maxVoices = 8;

    void prepare (double sampleRate, int maxBlock);
    void setProgram (std::shared_ptr<const Program> prog, bool keepNotes = false);   // thread message (keepNotes : édition en direct)
    // pré-écoute (tiroir d'édition) : une note courte qui s'arrête seule ; Stop ne coupe que la pré-écoute
    void requestPreview (int note) noexcept { previewReq.store (note); }
    void requestPreviewStop() noexcept      { previewStopReq.store (true); }
    bool previewActive() const noexcept     { return previewOn.load(); }
    std::shared_ptr<const Program> getProgram() const;
    void render (juce::AudioBuffer<float>& out, const juce::MidiBuffer& midi, int numSamples,
                 float reverb, float delay, float dist, float stutter, float master, double bpm, double ppq, bool playing);
    void allNotesOff();
    // joue une note d'étalonnage hors ligne (do4, vélocité 0,8, sans effets) et calcule le gain automatique du preset
    static void calibrate (Program& prog);
    static constexpr float targetLevel = 0.11f;      // RMS court terme visé (≈ -19 dBFS avant effets et MASTER)
    int getLatencySamples() const noexcept { return fx.getLatencySamples(); }

    int activeVoices() const noexcept { return numActive.load(); }
    float noteLevel (int note) const noexcept { return levels[(size_t) juce::jlimit (0, 127, note)].load (std::memory_order_relaxed); }
    std::atomic<int> notesPlayed { 0 };      // compteur d'utilisation du preset

private:
    void noteOn (int note, float vel);
    void noteOff (int note);
    void renderVoices (float* mid, float* side, int n);

    double sr = 44100, clock = 0;
    std::array<Voice, maxVoices> voices;
    juce::uint64 counter = 0; juce::uint32 seed = 0x1234567;
    std::vector<float> mono, side;
    FxChain fx;
    mutable juce::SpinLock progLock;
    std::shared_ptr<const Program> program, playing, retired;
    std::array<std::atomic<float>, 128> levels {};
    std::atomic<int> numActive { 0 };
    std::atomic<bool> panic { false };
    std::atomic<int> previewReq { -1 }; std::atomic<bool> previewStopReq { false }, previewOn { false };
    double previewAge = 0; bool previewReleased = false;
    static constexpr double previewHold = 0.7, previewMax = 3.0;      // durée tenue, durée maximale avec la queue
    Voice* startVoice (int note, float vel, bool preview);
    juce::SmoothedValue<float> sTrim { 1.f };
    bool sustainPedal = false; std::array<bool, 128> heldBySustain {};
};
}
