#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_dsp/juce_dsp.h>
#include <set>
#include "PluginProcessor.h"

// The whole interface is the How Bleood Stole Xmas page (Resources/index.html) in a native web view.
// Page -> C++: "ready", "set" {values}, "gesture" {id, begin}, "meta" {preset, dirty, prefs}, "custom" {json}
// C++ -> page: "init" once, then "state" ~30x per second (all parameters, levels, spectra, note events).
class BleoodEditor : public juce::AudioProcessorEditor,
                     private juce::Timer
{
public:
    explicit BleoodEditor (BleoodProcessor&);
    ~BleoodEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int designW = 980;
    static constexpr int designH = 1140;

private:
    void timerCallback() override;
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);
    juce::WebBrowserComponent::Options makeOptions();
    juce::var paramSnapshot() const;
    void sendInit();
    static juce::File presetFile();
    juce::Array<juce::var> spectrum (const std::array<std::atomic<float>, BleoodProcessor::tapSize>& tap, std::vector<float>& smooth);

    BleoodProcessor& proc;
    juce::WebBrowserComponent browser;
    juce::StringArray ids;
    std::set<juce::String> openGestures;

    juce::dsp::FFT fft { 12 };
    juce::dsp::WindowingFunction<float> window { BleoodProcessor::tapSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> fftData, smoothPre, smoothPost;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BleoodEditor)
};
