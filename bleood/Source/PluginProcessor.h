#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <vector>
#include <algorithm>

// ---------------------------------------------------------------------------------------------
// Small DSP helpers. The biquad formulas are the same RBJ / Web Audio ones the page uses to draw
// the EQ curve, so the curve on screen is exactly what the plugin does.
// ---------------------------------------------------------------------------------------------
struct Biquad
{
    enum Type { lowpass, highpass, peaking, lowshelf, highshelf, notch };
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<double, 2> z1 {}, z2 {};

    void set (Type t, double fs, double f, double qLinear, double gainDb);
    void reset() { z1 = {}; z2 = {}; }
    inline float process (int ch, float x) noexcept
    {
        const double y = b0 * x + z1[(size_t) ch];
        z1[(size_t) ch] = b1 * x - a1 * y + z2[(size_t) ch];
        z2[(size_t) ch] = b2 * x - a2 * y;
        return (float) y;
    }
};

struct DelayLine
{
    std::vector<float> buf;
    int w = 0;
    void prepare (int size) { buf.assign ((size_t) juce::jmax (4, size), 0.0f); w = 0; }
    inline void push (float x) noexcept { buf[(size_t) w] = x; w = (w + 1) % (int) buf.size(); }
    inline float read (float delaySamples) const noexcept   // linear interpolation, delay >= 1
    {
        const int n = (int) buf.size();
        const float d = juce::jlimit (1.0f, (float) (n - 2), delaySamples);
        const float pos = (float) w - d;
        const float fp = pos < 0 ? pos + (float) n : pos;
        const int i0 = (int) fp, i1 = (i0 + 1) % n;
        const float t = fp - (float) i0;
        return buf[(size_t) i0] * (1.0f - t) + buf[(size_t) i1] * t;
    }
};

class BleoodProcessor : public juce::AudioProcessor,
                        private juce::Timer
{
public:
    BleoodProcessor();
    ~BleoodProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "How Bleood Stole Xmas"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static juce::StringArray allParamIds();

    juce::AudioProcessorValueTreeState apvts;

    // ---- read by the editor on the message thread ----
    static constexpr int tapSize = 4096;
    std::array<std::atomic<float>, tapSize> preTap {}, postTap {};
    std::atomic<int> tapWrite { 0 };
    std::atomic<float> outDb { -100.0f }, revDb { -100.0f };
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<bool> hostHasBpm { false };
    std::atomic<int> currentNote { -1 };

    struct UiEvent { int type; int midi; float amount; };   // type: 1 note on, 2 note off, 3 jumpy note
    juce::AbstractFifo eventFifo { 256 };
    std::array<UiEvent, 256> events {};
    double currentRate() const { return sr; }

private:
    void timerCallback() override;
    void pushEvent (int type, int midi, float amount);
    void rebuildImpulse();
    void updateFilters();
    void processChunk (float* const* io, int numCh, int start, int n);
    void detectPitch (const float* mono, int n);
    void startNote (int midi);
    void triggerVoice (int midi, float vel, float pan);
    float renderVoices (float& left, float& right);

    // parameters (raw pointers into the tree)
    std::atomic<float>* P (const char* id) { return apvts.getRawParameterValue (id); }
    std::atomic<float> *pJolly, *pDecay, *pSize, *pRoom, *pJumpy, *pSpeed, *pSync, *pPattern, *pVoice, *pOct,
                       *pSwing, *pSparkle, *pGloss, *pWidth, *pAir, *pMix, *pVol, *pAb, *pEqOn, *pEqMode;
    std::array<std::atomic<float>*, 6> bT {}, bF {}, bG {}, bQ {}, bS {}, bOn {};

    double sr = 44100.0;
    int maxBlock = 512;

    // work buffers (2 channels each)
    juce::AudioBuffer<float> wIn, wRev, wEx;

    // EQ: up to 4 biquad stages per band
    std::array<std::array<Biquad, 4>, 6> eq;
    std::array<int, 6> eqStages {};
    std::array<float, 36> eqLast {};
    bool eqActive = true;

    Biquad exHp1, exHp2, chHp, rvHp, rvShelf, dlHp, dlLp0, dlLp1, airShelf, presence;
    float lastAirDb = -999.0f, lastPresDb = -999.0f;
    std::unique_ptr<juce::dsp::Oversampling<float>> exOver;
    juce::dsp::Convolution reverb;
    juce::dsp::Compressor<float> comp;

    DelayLine ch1, ch2, dl0, dl1;
    double lfo1 = 0.0, lfo2 = 0.0;
    float fb0 = 0.0f, fb1 = 0.0f;
    juce::SmoothedValue<float> gDry, gEx, gCh, gRv, gDl, gOut, dTime0, dTime1;

    // reverb rebuild bookkeeping (message thread)
    float irRoom = -1, irDecay = -1, irSize = -1; double irRate = 0;
    juce::uint32 irChangedAt = 0; bool irPending = false, prepared = false;
    float seenR = -1, seenD = -1, seenS = -1;

    // ---- jumpy notes ----
    int decim = 4, decimCount = 0; float decimAcc = 0.0f;
    static constexpr int yinW = 512, yinMax = 180;
    std::array<float, 1024> yinRing {}; int yinWrite = 0, yinHopCount = 0;
    std::array<float, yinW + yinMax> yinFrame {};
    std::array<float, yinMax + 1> yinD {};
    std::array<int, 5> recentMidi {}; int recentCount = 0;
    int curNote = -1, pendingCount = 0; float prevRms = 0.0f, peakRms = 0.0f;

    struct Step { double at; int midi; float vel, pan; };
    std::vector<Step> steps;
    double sampleClock = 0.0;
    juce::Random rng;

    struct Partial { double phase, inc; float amp, mul; };
    struct Voice { bool on = false; std::array<Partial, 3> p {}; int np = 0; float gl = 0, gr = 0, attack = 0, attackInc = 0; };
    std::array<Voice, 32> voices {};
    int nextVoice = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BleoodProcessor)
};
