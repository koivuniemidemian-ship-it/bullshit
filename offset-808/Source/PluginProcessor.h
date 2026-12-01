#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

// OFFSET/808: adds a hand-drawn DC offset curve to an 808, then drives it.
//
// Live (insert on the 808 track): every time a hit comes in (input crosses the
// trigger threshold), the drawn curve restarts and plays over "Length" ms.
//
// Sample (dropped on the plugin): the 808 is shown under the curve, can be
// previewed through the plugin, and rendered to a WAV you can drag into the DAW.
class OffsetProcessor : public juce::AudioProcessor
{
public:
    static constexpr int curveSize = 1024;

    OffsetProcessor();
    ~OffsetProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OFFSET 808"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;

    // ---- the curve (-1..1), written by the editor, read by the audio thread
    std::array<std::atomic<float>, curveSize> curve;
    void setCurve (const std::vector<float>&);
    std::vector<float> getCurve() const;
    std::atomic<int> curveVersion { 0 };   // bumps on every change, so the editor can re-render

    // ---- the dropped 808 (message thread only)
    bool loadSample (const juce::File&, bool setLengthFromSample);
    bool hasSample() const { return sample.getNumSamples() > 0; }
    const juce::AudioBuffer<float>& getSample() const { return sample; }
    double getSampleRateOfFile() const { return fileRate; }
    juce::File getSampleFile() const { return sampleFile; }
    std::atomic<int> sampleVersion { 0 };

    // Renders the dropped sample through the curve + drive, curve starting at the first sample.
    juce::AudioBuffer<float> renderSample() const;
    // Writes the rendered sample as a 24-bit WAV. Returns the file, or {} on failure.
    juce::File exportWav (const juce::File& target) const;
    juce::File defaultExportFile() const;

    // ---- preview: plays the dropped 808 into the plugin's input
    void startPreview();
    void stopPreview();
    std::atomic<bool> previewing { false };

    // ---- for the display
    std::atomic<float> curvePos { -1.0f };   // 0..1 while the curve is running, -1 when idle
    std::atomic<float> peakOut { 0.0f };

    static constexpr float maxLengthMs = 4000.0f;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    struct Settings
    {
        float range, glideMs, driveDb, outDb, lengthMs, thresholdDb;
    };
    Settings readSettings() const;

    juce::AudioFormatManager formats;
    juce::AudioBuffer<float> sample;
    double fileRate = 44100.0;
    juce::File sampleFile;

    // preview buffer resampled to the host rate; swapped atomically, old ones kept alive on the message thread
    std::shared_ptr<juce::AudioBuffer<float>> preview;
    std::vector<std::shared_ptr<juce::AudioBuffer<float>>> retired;
    std::atomic<int> previewIndex { 0 };

    // live DSP state
    double sr = 44100.0;
    float env = 0.0f, glideState = 0.0f;
    bool armed = true;
    int64_t pos = 1 << 30, sinceTrigger = 1 << 30;

    std::atomic<float>* pRange = nullptr;
    std::atomic<float>* pGlide = nullptr;
    std::atomic<float>* pDrive = nullptr;
    std::atomic<float>* pOut = nullptr;
    std::atomic<float>* pLength = nullptr;
    std::atomic<float>* pThreshold = nullptr;

    JUCE_DECLARE_WEAK_REFERENCEABLE (OffsetProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OffsetProcessor)
};
