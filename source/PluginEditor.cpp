#include "PluginEditor.h"
#include <BinaryData.h>

static const char* mimeFor (const juce::String& path)
{
    if (path.endsWith (".html")) return "text/html; charset=utf-8";
    if (path.endsWith (".js")) return "text/javascript; charset=utf-8";   // rl_license_ui.js
    if (path.endsWith (".css")) return "text/css";
    if (path.endsWith (".webp")) return "image/webp";
    if (path.endsWith (".png")) return "image/png";
    if (path.endsWith (".json")) return "application/json";
    return "application/octet-stream";
}

// l'interface envoie ses objets en JSON ASCII (accents en \uXXXX) : identique sous Windows, macOS et Linux
static juce::var asObject (const juce::var& v) { return v.isString() ? juce::JSON::parse (v.toString()) : v; }

std::optional<juce::WebBrowserComponent::Resource> KamehamehaEditor::serve (const juce::String& url)
{
    auto path = url.upToFirstOccurrenceOf ("?", false, false);
    if (path == "/" || path.isEmpty()) path = "/index.html";
    const auto fileName = path.fromLastOccurrenceOf ("/", false, false);
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        if (fileName != BinaryData::originalFilenames[i]) continue;
        int size = 0;
        auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
        const bool text = path.endsWith (".html");
        const size_t off = text ? 3 : 0;                 // BOM UTF-8 : accents corrects partout
        std::vector<std::byte> bytes ((size_t) size + off);
        if (text) { bytes[0] = std::byte { 0xEF }; bytes[1] = std::byte { 0xBB }; bytes[2] = std::byte { 0xBF }; }
        std::memcpy (bytes.data() + off, data, (size_t) size);
        return juce::WebBrowserComponent::Resource { std::move (bytes), mimeFor (path) };
    }
    return std::nullopt;
}

juce::var KamehamehaEditor::paramsVar() const
{
    auto* o = new juce::DynamicObject();
    for (auto* p : proc.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
            o->setProperty (r->getParameterID(), r->convertFrom0to1 (r->getValue()));
    return juce::var (o);
}

juce::var KamehamehaEditor::initData()
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("library", proc.library.listAll());
    o->setProperty ("current", proc.getCurrentPreset());
    o->setProperty ("params", paramsVar());
    o->setProperty ("version", KMH_VERSION_STRING);
    o->setProperty ("folder", proc.library.getRoot().getFullPathName());
    return juce::var (o);
}

void KamehamehaEditor::setParamFromUi (const juce::String& id, float value)
{
    auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.state.getParameter (id));
    if (prm == nullptr) return;
    const bool own = ! inGesture.count (id);
    if (own) prm->beginChangeGesture();
    prm->setValueNotifyingHost (prm->convertTo0to1 (value));
    if (own) prm->endChangeGesture();
    sent[id] = prm->convertFrom0to1 (prm->getValue());
}

KamehamehaEditor::KamehamehaEditor (KamehamehaProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    using WBC = juce::WebBrowserComponent;
    using Args = const juce::Array<juce::var>&;
    using Done = WBC::NativeFunctionCompletion;
    auto opts = WBC::Options{}
        .withBackend (WBC::Options::Backend::webview2)
        .withWinWebView2Options (WBC::Options::WinWebView2{}
            .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("RoomLabs_Kamehameha"))
            .withStatusBarDisabled())
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withNativeIntegrationEnabled()
        .withResourceProvider ([this] (const juce::String& url) { return serve (url); })
        .withNativeFunction ("getInit", [this] (Args, Done done) { done (initData()); })
        .withNativeFunction ("getFps", [this] (Args a, Done done) { done (proc.library.fingerprints (a.size() > 0 ? a[0].toString() : juce::String())); })
        .withNativeFunction ("getLibrary", [this] (Args, Done done) { proc.flushUsage(); done (proc.library.listAll()); })
        .withNativeFunction ("savePreset", [this] (Args a, Done done)
        {
            // a[0] : preset (objet) ; a[1] : fenêtre du sample en base64 (Float32, mono) ; a[2] : fréquence d'échantillonnage
            juce::AudioBuffer<float> smp; const double sr = a.size() > 2 ? (double) a[2] : 44100.0;
            if (a.size() > 1 && a[1].toString().isNotEmpty())
            {
                juce::MemoryOutputStream mo;
                if (juce::Base64::convertFromBase64 (mo, a[1].toString()))
                {
                    const int n = (int) (mo.getDataSize() / sizeof (float));
                    smp.setSize (1, juce::jmin (n, (int) (sr * 10)));
                    std::memcpy (smp.getWritePointer (0), mo.getData(), (size_t) smp.getNumSamples() * sizeof (float));
                }
            }
            proc.flushUsage();
            auto saved = proc.library.save (asObject (a[0]), smp.getNumSamples() > 0 ? &smp : nullptr, sr);
            if (saved.isObject()) proc.loadPreset (saved, true);
            done (saved);
        })
        .withNativeFunction ("editParams", [this] (Args a, Done done) { done (proc.applyEdit (asObject (a[0]))); })
        .withNativeFunction ("canEdit", [this] (Args, Done done) { done (proc.canEdit()); })
        .withNativeFunction ("preview", [this] (Args a, Done done) { proc.engine.requestPreview (a.size() > 0 ? juce::jlimit (24, 108, (int) a[0]) : 60); done ({}); })
        .withNativeFunction ("previewStop", [this] (Args, Done done) { proc.engine.requestPreviewStop(); done ({}); })
        .withNativeFunction ("loadPreset", [this] (Args a, Done done)
        {
            proc.flushUsage();
            auto pr = proc.library.get (a[0].toString());
            const bool ok = pr.isObject() && proc.loadPreset (pr, true);
            done (ok ? pr : juce::var());
        })
        .withNativeFunction ("updatePreset", [this] (Args a, Done done)
        {
            auto pr = proc.library.update (a[0].toString(), asObject (a[1]));
            if (pr.isObject() && a[0].toString() == proc.getCurrentId()) proc.loadPreset (pr, false);
            done (pr);
        })
        .withNativeFunction ("setParam", [this] (Args a, Done done)
        {
            if (a.size() >= 2) setParamFromUi (a[0].toString(), (float) (double) a[1]);
            done ({});
        })
        .withNativeFunction ("gesture", [this] (Args a, Done done)
        {
            if (a.size() >= 2)
                if (auto* prm = proc.state.getParameter (a[0].toString()))
                {
                    const auto id = a[0].toString();
                    if ((bool) a[1] && ! inGesture.count (id)) { inGesture.insert (id); prm->beginChangeGesture(); }
                    else if (! (bool) a[1] && inGesture.count (id)) { inGesture.erase (id); prm->endChangeGesture(); }
                }
            done ({});
        })
        .withNativeFunction ("noteOn", [this] (Args a, Done done)
        {
            proc.keyboard.noteOn (1, juce::jlimit (0, 127, (int) a[0]), juce::jlimit (0.05f, 1.f, (float) (double) a[1]));
            done ({});
        })
        .withNativeFunction ("noteOff", [this] (Args a, Done done)
        {
            proc.keyboard.noteOff (1, juce::jlimit (0, 127, (int) a[0]), 0.f);
            done ({});
        })
        .withNativeFunction ("pickFile", [this] (Args, Done done)
        {
            chooser = std::make_unique<juce::FileChooser> ("Choisir un son",
                         juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [done] (const juce::FileChooser& fc)
                {
                    const auto f = fc.getResult();
                    if (! f.existsAsFile() || f.getSize() > 80 * 1024 * 1024) { done ({}); return; }
                    juce::MemoryBlock mb; f.loadFileAsData (mb);
                    auto* o = new juce::DynamicObject();
                    o->setProperty ("name", f.getFileName());
                    o->setProperty ("data", juce::Base64::toBase64 (mb.getData(), mb.getSize()));
                    done (juce::var (o));
                });
        })
        .withNativeFunction ("getPreset", [this] (Args a, Done done) { done (proc.library.get (a[0].toString())); })
        .withNativeFunction ("archiveMany", [this] (Args a, Done done)
        {
            juce::StringArray ids;
            if (auto* arr = asObject (a[0]).getArray()) for (auto& v : *arr) ids.add (v.toString());
            ids.removeString (proc.getCurrentId());               // jamais le preset en cours
            done (proc.library.archiveMany (ids));
        })
        .withNativeFunction ("license", [this] (Args, Done done) { done (proc.license.status()); })
        .withNativeFunction ("licensePanel", [this] (Args, Done done)
        {
            proc.license.showPanel (*this);     // activation en ligne / hors ligne, détails, désactivation de l'ordinateur
            done ({});
        })
        .withNativeFunction ("openUrl", [this] (Args a, Done done)
        {
            const auto u = a[0].toString();
            if (u.startsWith ("https://") || u.startsWith ("http://")) juce::URL (u).launchInDefaultBrowser();
            done ({});
        })
        .withNativeFunction ("openFolder", [this] (Args, Done done)
        {
            proc.library.getRoot().startAsProcess();
            done ({});
        });

    web = std::make_unique<WBC> (opts);
    addAndMakeVisible (*web);
    proc.license.onChanged = [this] { if (web) web->emitEventIfBrowserIsVisible ("license", proc.license.status()); };
    setResizable (true, true);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) baseW / baseH);
    setResizeLimits (baseW / 2, baseH / 2, 1920, 1280);   // max 1920 × 1280 (instrument grand format, ratio 3:2) ; ouverture 900 × 600
    setSize (baseW * 3 / 4, baseH * 3 / 4);
    web->goToURL (WBC::getResourceProviderRoot());
    startTimerHz (30);
}

KamehamehaEditor::~KamehamehaEditor()
{
    stopTimer();
    proc.license.onChanged = nullptr;
    proc.license.closePanel();
    for (auto& id : inGesture) if (auto* prm = proc.state.getParameter (id)) prm->endChangeGesture();
    proc.flushUsage();
}

void KamehamehaEditor::resized() { if (web) web->setBounds (getLocalBounds()); }

void KamehamehaEditor::timerCallback()
{
    // fenêtre cachée / réduite : l'animation de l'interface s'arrête et rien n'est envoyé
    const bool showing = isShowing();
    if (showing != wasShowing) { wasShowing = showing; web->evaluateJavascript (showing ? "window.kmhVisible&&kmhVisible(true)" : "window.kmhVisible&&kmhVisible(false)"); }
    if (++usageTicks >= 150) { usageTicks = 0; proc.flushUsage(); }
    if (! showing) return;

    // 1) effets changés par l'hôte (automation) → interface
    auto* changed = new juce::DynamicObject();
    for (auto* p : proc.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            const float v = r->convertFrom0to1 (r->getValue());
            auto it = sent.find (r->getParameterID());
            if (it == sent.end() || std::abs (it->second - v) > 1e-5f) { sent[r->getParameterID()] = v; changed->setProperty (r->getParameterID(), v); }
        }
    juce::var cv (changed);
    if (! changed->getProperties().isEmpty()) web->emitEventIfBrowserIsVisible ("params", cv);

    // 2) notes en cours (MIDI de l'hôte compris) : touches allumées + orbe
    juce::Array<juce::var> notes; bool diff = false;
    for (int k = 0; k < 128; ++k)
    {
        const float l = proc.engine.noteLevel (k);
        if (std::abs (l - lastLevels[(size_t) k]) > 0.02f) diff = true;
        lastLevels[(size_t) k] = l;
        if (l > 0.01f) notes.add (juce::Array<juce::var> { k, l });
    }
    if (diff || (! notes.isEmpty() && ++quietTicks % 10 == 0)) web->emitEventIfBrowserIsVisible ("notes", notes);

}
