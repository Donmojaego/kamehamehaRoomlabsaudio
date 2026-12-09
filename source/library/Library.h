#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>

namespace kmh
{
// Bibliothèque des presets générés : presets/kamehameha/
//   index.json            point de vérité unique (ID, nom, date, source, tags, utilisation, verrou, archive…)
//   kmh_0001.json …       contenu complet de chaque preset (paramètres + features d'analyse)
//   _archive/             presets archivés (récupérables)
//   samples/<hash>.wav    fenêtre du sample source (presets sample-based)
// Le compteur d'ID est protégé par un verrou inter-processus : deux instances du plugin ne créent jamais le même ID.
class Library
{
public:
    explicit Library (juce::File root = defaultRoot());
    static juce::File defaultRoot();
    static juce::File& overrideRoot() { static juce::File f; return f; }   // tests
    juce::File getRoot() const { return root; }

    juce::var listAll();
    juce::var fingerprints (const juce::String& hash);   // empreintes : même son + 20 derniers sons acceptés                                          // liste légère (index.json) de tous les presets, archivés compris
    juce::var archiveMany (const juce::StringArray& ids);          // nettoyage : un seul passage sur l'index
    juce::var get (const juce::String& id);
    juce::var save (juce::var preset, const juce::AudioBuffer<float>* sample, double sampleRate);   // attribue ID + nom unique
    juce::var update (const juce::String& id, const juce::var& fields);
    void addUsage (const juce::String& id, int notes);
    bool loadSample (const juce::String& hash, juce::AudioBuffer<float>& dest, double& sampleRate) const;
    bool hasSample (const juce::String& hash) const;

private:
    juce::var readIndex() const;
    bool writeIndex (const juce::var& index) const;
    juce::File presetFile (const juce::String& id, bool archived) const;
    juce::File sampleFile (const juce::String& hash) const;
    static bool writeJson (const juce::File& f, const juce::var& v);
    juce::var merged (const juce::var& entry) const;

    juce::File root;
    juce::CriticalSection lock;
    juce::InterProcessLock ipLock { "RoomLabsKamehamehaLibrary" };
};
}
