#pragma once
#include "PluginProcessor.h"
#include <set>
#include <map>

// Interface : la page web ui/index.html (identique à l'aperçu en ligne) affichée dans le WebView du plugin.
class KamehamehaEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit KamehamehaEditor (KamehamehaProcessor&);
    ~KamehamehaEditor() override;
    void resized() override;

private:
    void timerCallback() override;
    std::optional<juce::WebBrowserComponent::Resource> serve (const juce::String& url);
    juce::var initData();
    juce::var paramsVar() const;
    void setParamFromUi (const juce::String& id, float value);

    KamehamehaProcessor& proc;
    std::unique_ptr<juce::WebBrowserComponent> web;
    std::unique_ptr<juce::FileChooser> chooser;
    std::set<juce::String> inGesture;
    std::map<juce::String, float> sent;
    std::array<float, 128> lastLevels {};
    int usageTicks = 0, quietTicks = 0;
    static constexpr int baseW = 1200, baseH = 800;
    bool wasShowing = true;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KamehamehaEditor)
};
