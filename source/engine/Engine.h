#pragma once
#include "Voice.h"
#include "FxChain.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>
#include <atomic>
#include <mutex>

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
    void prepareSample() { clean.build (sample, sampleRate, (double) params.root); }
};

class Engine
{
public:
    static constexpr int maxVoices = 8;

    static constexpr int numProgramSlots = 16;      // > voix + preset courant + preset publié : un emplacement est toujours libre

    void prepare (double sampleRate, int maxBlock);
    // fils hors audio uniquement (keepNotes : édition en direct). Ne bloque jamais le fil audio et ne libère jamais
    // un Program qu'une note lit encore : les anciens sont libérés ici, sur le fil appelant.
    void setProgram (std::shared_ptr<const Program> prog, bool keepNotes = false);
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

    void renderBlock (float* L, float* R, const juce::MidiBuffer& midi, int start, int n, bool lastChunk,
                      float reverb, float delay, float dist, float stutter, float master, double bpm, double ppq, bool playing);
    void acquireProgram() noexcept;

    double sr = 44100, clock = 0;
    int maxBlock = 512;                       // les blocs plus longs sont rendus en morceaux (aucune allocation)
    std::array<Voice, maxVoices> voices;
    juce::uint64 counter = 0; juce::uint32 seed = 0x1234567;
    std::vector<float> mono, side, outL, outR;
    FxChain fx;

    // Passage des presets sans verrou ni libération sur le fil audio.
    // Le fil message possède les shared_ptr (slots) ; le fil audio ne lit que des pointeurs bruts.
    // Un emplacement n'est réutilisé (donc son Program libéré) que s'il n'est ni publié, ni lu par le fil audio,
    // ni joué par une note encore active (masque inUse publié par le fil audio à chaque bloc).
    mutable std::mutex slotWriteLock;                                                    // fils hors audio entre eux
    std::array<std::shared_ptr<const Program>, numProgramSlots> slots {};
    std::array<const Program*, numProgramSlots> slotPtr {};
    std::array<std::atomic<bool>, numProgramSlots> slotKeepNotes {};
    std::atomic<int> published { -1 }, audioSlot { -1 };
    std::atomic<juce::uint32> inUse { 0 };
    const Program* playing = nullptr; int playingSlot = -1;
    std::array<std::atomic<float>, 128> levels {};
    std::atomic<int> numActive { 0 };
    std::atomic<bool> panic { false };
    std::atomic<int> previewReq { -1 }; std::atomic<bool> previewStopReq { false }, previewOn { false };
    double previewAge = 0; bool previewReleased = false;
    static constexpr double previewHold = 0.7, previewMax = 3.0;      // durée tenue, durée maximale avec la queue
    Voice* startVoice (int note, float vel, bool preview);
    juce::SmoothedValue<float> sTrim { 1.f };
    // 0.5.0 : finition du son (EQ de mixage par preset : coupe-grave, creux bas-médium, brillance)
    struct Bq { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
                inline float run (float x) noexcept { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float) y; }
                void setFrom (const Bq& c) noexcept { b0 = c.b0; b1 = c.b1; b2 = c.b2; a1 = c.a1; a2 = c.a2; } };
    Bq eqHp[2], eqMud[2], eqAir[2]; const Program* eqFor = nullptr;
    void updateEq (const SoundParams& p);
    // 0.5.0 : arpégiateur
    void arpNoteOn (int note, float vel);
    void arpNoteOff (int note);
    void arpStep();
    void renderSpan (float* mid, float* side, int n);
    std::array<int, 128> arpHeld {}; int arpNumHeld = 0; float arpVel = 0.8f;   // touches tenues (ordre joué), sans allocation
    std::array<int, 128 * 3> arpSeq {}; int arpIndex = 0, arpDir = 1, arpNote = -1;
    double arpToStep = 0, arpToGate = -1, arpStepLen = 0, arpSinceStep = 1e9, curBpm = 120; bool arpActive = false, hostPlaying = false; long long arpCount = 0;
    bool sustainPedal = false; std::array<bool, 128> heldBySustain {};
};
}
