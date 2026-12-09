#include <set>
#include "Library.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace kmh
{
namespace
{
    // champs gardés dans index.json ; le reste (params, source_features) vit dans kmh_XXXX.json
    const char* indexKeys[] = { "id", "name", "date", "source", "tags", "usage_count", "last_used", "locked", "archived",
                                "mode", "generator_module", "sample_ref", "timbre", "algo", "src", "fp", "family", "recipe" };

    juce::String safeHash (const juce::String& h) { return h.retainCharacters ("0123456789abcdefABCDEF").substring (0, 16); }
}

Library::Library (juce::File r) : root (std::move (r)) { root.createDirectory(); }

juce::File Library::defaultRoot()
{
    if (overrideRoot() != juce::File()) return overrideRoot();
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("Room Labs").getChildFile ("Kamehameha").getChildFile ("presets").getChildFile ("kamehameha");
}

juce::File Library::presetFile (const juce::String& id, bool archived) const
{
    auto dir = archived ? root.getChildFile ("_archive") : root;
    return dir.getChildFile (id.retainCharacters ("kmh_0123456789") + ".json");
}

juce::File Library::sampleFile (const juce::String& hash) const { return root.getChildFile ("samples").getChildFile (safeHash (hash) + ".wav"); }

bool Library::writeJson (const juce::File& f, const juce::var& v)
{
    f.getParentDirectory().createDirectory();
    juce::TemporaryFile tmp (f);
    if (! tmp.getFile().replaceWithText (juce::JSON::toString (v, false))) return false;
    return tmp.overwriteTargetFileWithTemporary();
}

juce::var Library::readIndex() const
{
    auto v = juce::JSON::parse (root.getChildFile ("index.json"));
    if (! v.isObject()) { v = juce::var (new juce::DynamicObject()); }
    auto* o = v.getDynamicObject();
    if (! o->hasProperty ("presets") || ! o->getProperty ("presets").isArray()) o->setProperty ("presets", juce::Array<juce::var>());
    if (! o->hasProperty ("counter")) o->setProperty ("counter", 0);
    o->setProperty ("format", 1);
    return v;
}

bool Library::writeIndex (const juce::var& index) const { return writeJson (root.getChildFile ("index.json"), index); }

bool Library::hasSample (const juce::String& hash) const { return hash.isNotEmpty() && sampleFile (hash).existsAsFile(); }

juce::var Library::merged (const juce::var& entry) const
{
    const auto id = entry.getProperty ("id", "").toString();
    const bool archived = (bool) entry.getProperty ("archived", false);
    auto full = juce::JSON::parse (presetFile (id, archived));
    if (! full.isObject()) full = juce::JSON::parse (presetFile (id, ! archived));
    auto* out = new juce::DynamicObject();
    if (auto* f = full.getDynamicObject()) for (auto& kv : f->getProperties()) out->setProperty (kv.name, kv.value);
    if (auto* e = entry.getDynamicObject()) for (auto& kv : e->getProperties()) out->setProperty (kv.name, kv.value);
    const auto hash = entry.getProperty ("sample_ref", juce::var()).getProperty ("hash", "").toString();
    out->setProperty ("orphan", entry.getProperty ("mode", "").toString() == "sample" && ! hasSample (hash));
    out->setProperty ("missing", ! full.isObject());
    return juce::var (out);
}

juce::var Library::listAll()
{
    const juce::ScopedLock sl (lock);
    juce::Array<juce::var> out;
    auto idx = readIndex();
    // samples présents : un seul parcours du dossier (au lieu d'un accès disque par preset)
    std::set<juce::String> have;
    for (auto& f : getRoot().getChildFile ("samples").findChildFiles (juce::File::findFiles, false, "*.wav"))
        have.insert (f.getFileNameWithoutExtension());
    // liste légère : l'index seul (jusqu'à 2 500 presets), sans les empreintes (lues à la génération) ;
    // le contenu complet d'un preset est lu au chargement (get)
    if (auto* arr = idx.getProperty ("presets", juce::var()).getArray())
        for (auto& e : *arr)
        {
            auto* o = new juce::DynamicObject();
            if (auto* eo = e.getDynamicObject()) for (auto& kv : eo->getProperties()) if (kv.name.toString() != "fp") o->setProperty (kv.name, kv.value);
            const auto hash = safeHash (e.getProperty ("sample_ref", juce::var()).getProperty ("hash", "").toString());
            o->setProperty ("orphan", e.getProperty ("mode", "").toString() == "sample" && have.count (hash) == 0);
            out.add (juce::var (o));
        }
    return out;
}

juce::var Library::fingerprints (const juce::String& hash)
{
    const juce::ScopedLock sl (lock);
    auto idx = readIndex();
    juce::Array<juce::var> file, recent;
    std::vector<std::pair<juce::String, juce::var>> all;
    if (auto* arr = idx.getProperty ("presets", juce::var()).getArray())
        for (auto& e : *arr)
        {
            const auto fp = e.getProperty ("fp", juce::var());
            if (! fp.isArray()) continue;
            if (hash.isNotEmpty() && e.getProperty ("sample_ref", juce::var()).getProperty ("hash", "").toString() == hash) file.add (fp);
            all.push_back ({ e.getProperty ("date", "").toString() + e.getProperty ("id", "").toString(), fp });
        }
    std::sort (all.begin(), all.end(), [] (auto& a, auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < all.size() && i < 20; ++i) recent.add (all[i].second);
    auto* o = new juce::DynamicObject();
    o->setProperty ("file", file); o->setProperty ("recent", recent);
    return juce::var (o);
}

juce::var Library::archiveMany (const juce::StringArray& ids)
{
    const juce::ScopedLock sl (lock);
    const juce::InterProcessLock::ScopedLockType ipl (ipLock);
    auto idx = readIndex();
    int n = 0;
    if (auto* arr = idx.getProperty ("presets", juce::var()).getArray())
        for (auto& e : *arr)
        {
            auto* eo = e.getDynamicObject();
            const auto id = eo->getProperty ("id").toString();
            if (! ids.contains (id) || (bool) eo->getProperty ("locked") || (bool) eo->getProperty ("archived")) continue;
            eo->setProperty ("archived", true);
            auto from = presetFile (id, false), to = presetFile (id, true);
            to.getParentDirectory().createDirectory();
            if (from.existsAsFile()) from.moveFileTo (to);
            ++n;
        }
    writeIndex (idx);
    return n;
}

juce::var Library::get (const juce::String& id)
{
    const juce::ScopedLock sl (lock);
    auto idx = readIndex();
    if (auto* arr = idx.getProperty ("presets", juce::var()).getArray())
        for (auto& e : *arr) if (e.getProperty ("id", "").toString() == id) return merged (e);
    return {};
}

juce::var Library::save (juce::var preset, const juce::AudioBuffer<float>* sample, double sampleRate)
{
    const juce::ScopedLock sl (lock);
    const juce::InterProcessLock::ScopedLockType ipl (ipLock);       // compteur atomique entre instances
    auto idx = readIndex();
    auto* io = idx.getDynamicObject();
    auto* arr = io->getProperty ("presets").getArray();
    if (! preset.isObject()) return {};
    auto* p = preset.getDynamicObject();

    // ID immuable
    const int n = (int) io->getProperty ("counter") + 1;
    io->setProperty ("counter", n);
    const auto id = "kmh_" + juce::String (n).paddedLeft ('0', 4);
    p->setProperty ("id", id);

    // nom lisible unique : suffixe _b, _c… jamais d'écrasement
    juce::StringArray names;
    for (auto& e : *arr) names.add (e.getProperty ("name", "").toString());
    const auto base = p->getProperty ("name").toString().isNotEmpty() ? p->getProperty ("name").toString() : juce::String ("Kaméhaméha_") + id;
    auto name = base;
    for (int i = 1; names.contains (name) && i < 26; ++i) name = base + "_" + juce::String::charToString ((juce::juce_wchar) ('a' + i));
    if (names.contains (name)) name = base + "_" + id;
    p->setProperty ("name", name);
    if (! p->hasProperty ("date")) p->setProperty ("date", juce::Time::getCurrentTime().toISO8601 (true));
    p->setProperty ("usage_count", (int) p->getProperty ("usage_count"));
    p->setProperty ("locked", (bool) p->getProperty ("locked"));
    p->setProperty ("archived", false);
    p->removeProperty ("orphan");
    const auto prm = p->getProperty ("params");
    p->setProperty ("timbre", prm.getProperty ("timbre", ""));
    p->setProperty ("algo", prm.getProperty ("algo", ""));
    if (prm.hasProperty ("fp")) p->setProperty ("fp", prm.getProperty ("fp", juce::var()));
    if (prm.hasProperty ("family")) { p->setProperty ("family", prm.getProperty ("family", "")); p->setProperty ("recipe", prm.getProperty ("recipe", "")); }   // empreinte : régénérations différentes

    // sample source (fenêtre analysée) : samples/<hash>.wav
    const auto hash = safeHash (p->getProperty ("sample_ref").getProperty ("hash", "").toString());
    if (sample != nullptr && sample->getNumSamples() > 0 && hash.isNotEmpty() && ! hasSample (hash))
    {
        auto f = sampleFile (hash);
        f.getParentDirectory().createDirectory();
        juce::WavAudioFormat wav;
        if (auto os = f.createOutputStream())
        {
            std::unique_ptr<juce::OutputStream> stream (os.release());
            const auto opts = juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (24);
            if (auto w = wav.createWriterFor (stream, opts))
                w->writeFromAudioSampleBuffer (*sample, 0, sample->getNumSamples());
        }
    }
    if (auto* sr = p->getProperty ("sample_ref").getDynamicObject())
        if (hash.isNotEmpty()) sr->setProperty ("file", "samples/" + hash + ".wav");

    writeJson (presetFile (id, false), preset);

    auto* entry = new juce::DynamicObject();
    for (auto* k : indexKeys) if (p->hasProperty (k)) entry->setProperty (k, p->getProperty (k));
    arr->insert (0, juce::var (entry));
    writeIndex (idx);
    return merged (juce::var (entry));
}

juce::var Library::update (const juce::String& id, const juce::var& fields)
{
    const juce::ScopedLock sl (lock);
    const juce::InterProcessLock::ScopedLockType ipl (ipLock);
    auto idx = readIndex();
    auto* arr = idx.getProperty ("presets", juce::var()).getArray();
    for (auto& e : *arr)
    {
        if (e.getProperty ("id", "").toString() != id) continue;
        auto* eo = e.getDynamicObject();
        const bool wasArchived = (bool) eo->getProperty ("archived");
        auto full = juce::JSON::parse (presetFile (id, wasArchived));
        if (auto* fo = fields.getDynamicObject())
            for (auto& kv : fo->getProperties())
            {
                const auto key = kv.name.toString();
                if (key == "id" || key == "name") continue;             // ID immuable, pas de renommage automatique
                if (key == "params" || key == "source_features")
                { if (auto* f = full.getDynamicObject()) f->setProperty (kv.name, kv.value); continue; }
                eo->setProperty (kv.name, kv.value);
                if (auto* f = full.getDynamicObject()) f->setProperty (kv.name, kv.value);
            }
        const bool nowArchived = (bool) eo->getProperty ("archived");
        if (nowArchived && (bool) eo->getProperty ("locked")) { eo->setProperty ("archived", false); }   // verrou : jamais archivé
        const bool arch = (bool) eo->getProperty ("archived");
        if (full.isObject())
        {
            writeJson (presetFile (id, arch), full);
            if (arch != wasArchived) presetFile (id, wasArchived).deleteFile();     // déplacé dans / hors de _archive
        }
        writeIndex (idx);
        return merged (e);
    }
    return {};
}

void Library::addUsage (const juce::String& id, int notes)
{
    if (notes <= 0 || id.isEmpty()) return;
    const juce::ScopedLock sl (lock);
    const juce::InterProcessLock::ScopedLockType ipl (ipLock);
    auto idx = readIndex();
    if (auto* arr = idx.getProperty ("presets", juce::var()).getArray())
        for (auto& e : *arr)
            if (e.getProperty ("id", "").toString() == id)
            {
                auto* eo = e.getDynamicObject();
                eo->setProperty ("usage_count", (int) eo->getProperty ("usage_count") + notes);
                eo->setProperty ("last_used", (double) juce::Time::currentTimeMillis());
                writeIndex (idx);
                return;
            }
}

bool Library::loadSample (const juce::String& hash, juce::AudioBuffer<float>& dest, double& sampleRate) const
{
    auto f = sampleFile (hash);
    if (! f.existsAsFile()) return false;
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0) return false;
    const int n = (int) juce::jmin<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 10));
    juce::AudioBuffer<float> tmp ((int) r->numChannels, n);
    r->read (&tmp, 0, n, 0, true, true);
    dest.setSize (1, n);
    dest.clear();
    for (int c = 0; c < tmp.getNumChannels(); ++c) dest.addFrom (0, 0, tmp, c, 0, n, 1.f / (float) tmp.getNumChannels());
    sampleRate = r->sampleRate;
    return true;
}
}
