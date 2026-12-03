#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

namespace
{
    constexpr double twoPi = juce::MathConstants<double>::twoPi;
    inline double qFromDb (double db) { return std::pow (10.0, db / 20.0); }   // Web Audio cut-filter Q is in dB

    struct Room { float bright, dens, er; bool mod; };
    const Room rooms[6] = { { .85f, .55f, .5f, false },  // Snow Globe
                            { .30f, .40f, .9f, false },  // Chimney
                            { .60f, .80f, .6f, false },  // Sleigh Hall
                            { .45f, 1.0f, .35f, false }, // Cathedral
                            { 1.0f, .70f, .45f, false }, // Ice Cave
                            { .80f, 1.0f, .15f, true } };// Aurora

    // Butterworth stage Qs (linear) for 12 / 24 / 48 dB per octave cuts
    const double bw12[1] = { 0.70710678 };
    const double bw24[2] = { 0.54119610, 1.30656296 };
    const double bw48[4] = { 0.50979558, 0.60134489, 0.89997622, 2.56291545 };

    const int patterns[5][8] = { { 12, 0, 12, 0, 12, 0, 12, 0 },        // Hop
                                 { 0, 7, 12, 19, 24, 19, 12, 7 },      // Arpeggio
                                 { 0, 12, 24, 12, 0, 12, 24, 12 },     // Bounce
                                 { 12, 19, 24, 31, 24, 19, 12, 19 },   // Sparkle run
                                 { 0, -12, 0, 12, 0, -12, 0, 12 } };   // Up and down
    const int chaos[7] = { -12, 0, 7, 12, 19, 24, 31 };

    inline void panGains (float pan, float& l, float& r)
    {
        const float a = (pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        l = std::cos (a); r = std::sin (a);
    }
}

// ------------------------------------------------------------------------------------------------
void Biquad::set (Type t, double fs, double f, double q, double g)
{
    f = juce::jlimit (1.0, fs * 0.4999, f);
    q = juce::jmax (1.0e-4, q);
    const double w0 = twoPi * f / fs, c = std::cos (w0), s = std::sin (w0);
    double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
    switch (t)
    {
        case lowpass:  { const double al = s / (2 * q); B0 = (1 - c) / 2; B1 = 1 - c;    B2 = (1 - c) / 2; A0 = 1 + al; A1 = -2 * c; A2 = 1 - al; break; }
        case highpass: { const double al = s / (2 * q); B0 = (1 + c) / 2; B1 = -(1 + c); B2 = (1 + c) / 2; A0 = 1 + al; A1 = -2 * c; A2 = 1 - al; break; }
        case notch:    { const double al = s / (2 * q); B0 = 1; B1 = -2 * c; B2 = 1; A0 = 1 + al; A1 = -2 * c; A2 = 1 - al; break; }
        case peaking:
        {
            const double A = std::pow (10.0, g / 40.0), al = s / (2 * q);
            B0 = 1 + al * A; B1 = -2 * c; B2 = 1 - al * A; A0 = 1 + al / A; A1 = -2 * c; A2 = 1 - al / A; break;
        }
        case lowshelf:
        {
            const double A = std::pow (10.0, g / 40.0), sa = 2 * std::sqrt (A) * (s / 2 * std::sqrt (2.0));
            B0 = A * ((A + 1) - (A - 1) * c + sa); B1 = 2 * A * ((A - 1) - (A + 1) * c); B2 = A * ((A + 1) - (A - 1) * c - sa);
            A0 = (A + 1) + (A - 1) * c + sa;       A1 = -2 * ((A - 1) + (A + 1) * c);  A2 = (A + 1) + (A - 1) * c - sa; break;
        }
        case highshelf:
        {
            const double A = std::pow (10.0, g / 40.0), sa = 2 * std::sqrt (A) * (s / 2 * std::sqrt (2.0));
            B0 = A * ((A + 1) + (A - 1) * c + sa); B1 = -2 * A * ((A - 1) + (A + 1) * c); B2 = A * ((A + 1) + (A - 1) * c - sa);
            A0 = (A + 1) - (A - 1) * c + sa;       A1 = 2 * ((A - 1) - (A + 1) * c);       A2 = (A + 1) - (A - 1) * c - sa; break;
        }
    }
    b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
}

// ------------------------------------------------------------------------------------------------
juce::StringArray BleoodProcessor::allParamIds()
{
    juce::StringArray ids { "jolly", "decay", "size", "room", "jumpy", "speed", "sync", "pattern", "voice", "oct", "swing",
                            "sparkle", "gloss", "width", "air", "mix", "vol", "ab", "eqOn", "eqMode" };
    for (int b = 1; b <= 6; ++b)
        for (auto s : { "t", "f", "g", "q", "s", "on" })
            ids.add ("b" + juce::String (b) + s);
    return ids;
}

juce::AudioProcessorValueTreeState::ParameterLayout BleoodProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    auto F = [&] (const String& id, const String& name, float lo, float hi, float def, float step, float centre = 0.0f, const String& label = {})
    {
        NormalisableRange<float> r (lo, hi, step);
        if (centre > 0.0f) r.setSkewForCentre (centre);
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, AudioParameterFloatAttributes().withLabel (label)));
    };
    auto C = [&] (const String& id, const String& name, const StringArray& items, int def)
    { layout.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };
    auto B = [&] (const String& id, const String& name, bool def)
    { layout.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };

    F ("jolly", "Jolly", 0.0f, 10.0f, 6.0f, 0.01f);
    F ("decay", "Decay", 0.4f, 10.0f, 1.4f, 0.01f, 2.5f, "s");
    F ("size", "Size", 0.0f, 100.0f, 20.0f, 0.1f, 0.0f, "%");
    C ("room", "Room", { "Snow Globe", "Chimney", "Sleigh Hall", "Cathedral", "Ice Cave", "Aurora" }, 0);
    F ("jumpy", "Jumpy", 0.0f, 100.0f, 45.0f, 0.1f, 0.0f, "%");
    F ("speed", "Speed", 70.0f, 180.0f, 132.0f, 0.1f, 0.0f, "bpm");
    B ("sync", "Follow DAW tempo", true);
    C ("pattern", "Jump pattern", { "Hop", "Arpeggio", "Bounce", "Sparkle run", "Up and down", "Chaos" }, 0);
    C ("voice", "Jumpy voice", { "Glockenspiel", "Music box", "Celesta", "Pluck" }, 1);
    C ("oct", "Octave range", { "1 octave", "2 octaves", "3 octaves" }, 0);
    F ("swing", "Swing", 0.0f, 60.0f, 10.0f, 0.1f, 0.0f, "%");
    F ("sparkle", "Sparkle", 0.0f, 100.0f, 75.0f, 0.1f, 0.0f, "%");
    F ("gloss", "Chroma reverb", 0.0f, 100.0f, 55.0f, 0.1f, 0.0f, "%");
    F ("width", "Width", 0.0f, 100.0f, 50.0f, 0.1f, 0.0f, "%");
    F ("air", "Air", 0.0f, 100.0f, 70.0f, 0.1f, 0.0f, "%");
    F ("mix", "Dry kept", 40.0f, 100.0f, 88.0f, 0.1f, 0.0f, "%");
    F ("vol", "Output", 0.0f, 100.0f, 80.0f, 0.1f, 0.0f, "%");
    B ("ab", "Effect bypass (A/B)", false);
    B ("eqOn", "EQ on", true);
    C ("eqMode", "EQ shapes", { "Reverb", "Whole sound" }, 0);

    const StringArray types { "Low cut", "Low shelf", "Bell", "Notch", "High shelf", "High cut" };
    const int   dT[6] = { 0, 1, 2, 2, 4, 5 };
    const float dF[6] = { 300, 250, 1200, 5000, 10000, 14000 };
    const float dG[6] = { 0, -2, -2, 3, 4, 0 };
    const float dQ[6] = { 1, 1, 1, 1.2f, 1, 1 };
    const int   dS[6] = { 1, 1, 1, 1, 1, 0 };
    for (int b = 0; b < 6; ++b)
    {
        const String n = String (b + 1), nm = "Band " + n + " ";
        C ("b" + n + "t", nm + "type", types, dT[b]);
        F ("b" + n + "f", nm + "frequency", 20.0f, 20000.0f, dF[b], 0.1f, 632.0f, "Hz");
        F ("b" + n + "g", nm + "gain", -18.0f, 18.0f, dG[b], 0.1f, 0.0f, "dB");
        F ("b" + n + "q", nm + "Q", 0.1f, 18.0f, dQ[b], 0.01f, 1.34f);
        C ("b" + n + "s", nm + "slope", { "12 dB/oct", "24 dB/oct", "48 dB/oct" }, dS[b]);
        B ("b" + n + "on", nm + "on", true);
    }
    return layout;
}

BleoodProcessor::BleoodProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pJolly = P ("jolly"); pDecay = P ("decay"); pSize = P ("size"); pRoom = P ("room"); pJumpy = P ("jumpy");
    pSpeed = P ("speed"); pSync = P ("sync"); pPattern = P ("pattern"); pVoice = P ("voice"); pOct = P ("oct");
    pSwing = P ("swing"); pSparkle = P ("sparkle"); pGloss = P ("gloss"); pWidth = P ("width"); pAir = P ("air");
    pMix = P ("mix"); pVol = P ("vol"); pAb = P ("ab"); pEqOn = P ("eqOn"); pEqMode = P ("eqMode");
    for (int b = 0; b < 6; ++b)
    {
        const juce::String n = "b" + juce::String (b + 1);
        bT[(size_t) b] = apvts.getRawParameterValue (n + "t");  bF[(size_t) b] = apvts.getRawParameterValue (n + "f");
        bG[(size_t) b] = apvts.getRawParameterValue (n + "g");  bQ[(size_t) b] = apvts.getRawParameterValue (n + "q");
        bS[(size_t) b] = apvts.getRawParameterValue (n + "s");  bOn[(size_t) b] = apvts.getRawParameterValue (n + "on");
    }
    steps.reserve (64);
    startTimer (60);
}

BleoodProcessor::~BleoodProcessor() { stopTimer(); }

double BleoodProcessor::getTailLengthSeconds() const { return (double) pDecay->load() + 2.5; }

bool BleoodProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

// ------------------------------------------------------------------------------------------------
void BleoodProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    maxBlock = juce::jmax (64, samplesPerBlock);
    wIn.setSize (2, maxBlock); wRev.setSize (2, maxBlock); wEx.setSize (2, maxBlock);
    const juce::dsp::ProcessSpec spec2 { sr, (juce::uint32) maxBlock, 2 };

    reverb.reset();
    reverb.prepare (spec2);
    rebuildImpulse();
    prepared = true;

    exOver = std::make_unique<juce::dsp::Oversampling<float>> (2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false);
    exOver->initProcessing ((size_t) maxBlock);

    comp.prepare (spec2);
    comp.setThreshold (-10.0f); comp.setRatio (3.0f); comp.setAttack (10.0f); comp.setRelease (200.0f);

    exHp1.set (Biquad::highpass, sr, 2800, qFromDb (.7), 0);  exHp2.set (Biquad::highpass, sr, 3500, qFromDb (.7), 0);
    chHp.set (Biquad::highpass, sr, 250, qFromDb (.7), 0);    rvHp.set (Biquad::highpass, sr, 60, qFromDb (.7), 0);
    rvShelf.set (Biquad::highshelf, sr, 4000, 1, 5);          dlHp.set (Biquad::highpass, sr, 1200, qFromDb (.7), 0);
    dlLp0.set (Biquad::lowpass, sr, 7000, qFromDb (.5), 0);
    for (auto* b : { &exHp1, &exHp2, &chHp, &rvHp, &rvShelf, &dlHp, &dlLp0, &airShelf, &presence }) b->reset();
    lastAirDb = lastPresDb = -999.0f;
    for (auto& band : eq) for (auto& st : band) st.reset();
    eqLast.fill (-12345.0f);

    ch1.prepare ((int) (sr * 0.1) + 8); ch2.prepare ((int) (sr * 0.1) + 8);
    dl0.prepare ((int) (sr * 2.0) + 8); dl1.prepare ((int) (sr * 2.0) + 8);
    fb0 = fb1 = 0.0f; lfo1 = lfo2 = 0.0;

    for (auto* s : { &gDry, &gEx, &gCh, &gRv, &gDl, &gOut }) s->reset (sr, 0.05);
    dTime0.reset (sr, 0.25); dTime1.reset (sr, 0.25);
    gDry.setCurrentAndTargetValue (1.0f);
    for (auto* s : { &gEx, &gCh, &gRv, &gDl }) s->setCurrentAndTargetValue (0.0f);
    gOut.setCurrentAndTargetValue (std::pow (pVol->load() / 100.0f, 1.5f) * 1.15f);
    dTime0.setCurrentAndTargetValue ((float) (sr * 60.0 / 132.0 * 0.75));
    dTime1.setCurrentAndTargetValue ((float) (sr * 60.0 / 132.0));

    decim = juce::jmax (1, (int) std::round (sr / 11025.0));
    decimCount = 0; decimAcc = 0.0f; yinWrite = 0; yinHopCount = 0; yinRing.fill (0.0f);
    recentCount = 0; curNote = -1; pendingCount = 0; prevRms = peakRms = 0.0f;
    steps.clear(); sampleClock = 0.0;
    for (auto& v : voices) v.on = false;
}

// ------------------------------------------------------------------------------------------------
void BleoodProcessor::timerCallback()
{
    // rebuild the reverb when the room, decay or size settle (debounced so knob drags stay smooth)
    const float r = pRoom->load(), d = pDecay->load(), s = pSize->load();
    const auto now = juce::Time::getMillisecondCounter();
    if (r != seenR || d != seenD || s != seenS)
    {
        seenR = r; seenD = d; seenS = s; irChangedAt = now; irPending = (r != irRoom || d != irDecay || s != irSize);
    }
    if (prepared && irPending && now - irChangedAt >= 150)
    {
        irPending = false;
        rebuildImpulse();
    }
}

void BleoodProcessor::rebuildImpulse()
{
    const int roomIx = juce::jlimit (0, 5, (int) std::round (pRoom->load()));
    const Room& R = rooms[roomIx];
    const double dec = juce::jlimit (0.4, 10.0, (double) pDecay->load()), size = pSize->load();
    irRoom = pRoom->load(); irDecay = pDecay->load(); irSize = pSize->load(); irRate = sr;

    const int len = (int) (sr * (dec + 0.3)), pre = (int) (sr * (0.004 + size / 100.0 * 0.11));
    juce::AudioBuffer<float> ir (2, len + pre);
    ir.clear();
    juce::Random rand;
    for (int c = 0; c < 2; ++c)
    {
        float* d = ir.getWritePointer (c);
        double y = 0.0;
        for (int i = 0; i < len; ++i)
        {
            const double t = i / sr;
            const double a = 0.08 + R.bright * 0.9 * std::exp (-t * (1.4 - R.bright) * 1.6);
            const double n = rand.nextDouble() * 2.0 - 1.0;
            y += a * (n - y);
            double sm = (R.bright > 0.95f ? n * 0.5 + y * 0.5 : y) * std::exp (-6.9 * t / dec);
            if (R.mod) sm *= 0.75 + 0.25 * std::sin (t * (2.1 + c * 0.7) * twoPi);
            if (rand.nextFloat() > R.dens) sm *= 0.25;
            d[pre + i] = (float) sm;
        }
        const int nEr = (int) std::round (6 + R.er * 14);
        const double sp = 0.006 + size / 100.0 * 0.05;
        for (int k = 0; k < nEr; ++k)
        {
            const int at = pre + (int) std::floor (sr * (k * sp + rand.nextDouble() * sp));
            if (at < ir.getNumSamples())
                d[at] += (rand.nextFloat() < 0.5f ? -1.0f : 1.0f) * R.er * 0.9f * (float) std::pow (0.82, k);
        }
    }
    // same loudness rule as a browser ConvolverNode, so the plugin matches the preview
    double power = 0.0;
    for (int c = 0; c < 2; ++c)
    {
        const float* d = ir.getReadPointer (c);
        for (int i = 0; i < ir.getNumSamples(); ++i) power += (double) d[i] * d[i];
    }
    power = std::sqrt (power / (2.0 * ir.getNumSamples()));
    if (! std::isfinite (power) || power < 0.000125) power = 0.000125;
    ir.applyGain ((float) (1.0 / power * 0.00125 * 44100.0 / sr));

    reverb.loadImpulseResponse (std::move (ir), sr, juce::dsp::Convolution::Stereo::yes,
                                juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
}

// ------------------------------------------------------------------------------------------------
void BleoodProcessor::updateFilters()
{
    eqActive = pEqOn->load() > 0.5f;
    for (int b = 0; b < 6; ++b)
    {
        const float t = bT[(size_t) b]->load(), f = bF[(size_t) b]->load(), g = bG[(size_t) b]->load(),
                    q = bQ[(size_t) b]->load(), s = bS[(size_t) b]->load(), on = bOn[(size_t) b]->load();
        float* last = &eqLast[(size_t) b * 6];
        if (last[0] == t && last[1] == f && last[2] == g && last[3] == q && last[4] == s && last[5] == on)
            continue;
        const bool structural = last[0] != t || last[4] != s || last[5] != on;
        last[0] = t; last[1] = f; last[2] = g; last[3] = q; last[4] = s; last[5] = on;
        auto& st = eq[(size_t) b];
        const int type = juce::jlimit (0, 5, (int) std::round (t));
        if (on < 0.5f) { eqStages[(size_t) b] = 0; continue; }
        if (type == 0 || type == 5)
        {
            const int slope = juce::jlimit (0, 2, (int) std::round (s));
            const double* qs = slope == 0 ? bw12 : slope == 1 ? bw24 : bw48;
            const int n = slope == 0 ? 1 : slope == 1 ? 2 : 4;
            for (int i = 0; i < n; ++i) st[(size_t) i].set (type == 0 ? Biquad::highpass : Biquad::lowpass, sr, f, qs[i], 0);
            eqStages[(size_t) b] = n;
        }
        else
        {
            const Biquad::Type bt = type == 1 ? Biquad::lowshelf : type == 2 ? Biquad::peaking : type == 3 ? Biquad::notch : Biquad::highshelf;
            st[0].set (bt, sr, f, q, g);
            eqStages[(size_t) b] = 1;
        }
        if (structural) for (auto& x : st) x.reset();
    }

    const float k = pAb->load() > 0.5f ? 0.0f : pJolly->load() / 10.0f;
    const float airDb = k * pAir->load() / 100.0f * 11.0f, presDb = k * pSparkle->load() / 100.0f * 3.0f;
    if (std::abs (airDb - lastAirDb) > 0.02f) { airShelf.set (Biquad::highshelf, sr, 9000, 1, airDb); lastAirDb = airDb; }
    if (std::abs (presDb - lastPresDb) > 0.02f) { presence.set (Biquad::peaking, sr, 3600, 0.8, presDb); lastPresDb = presDb; }
}

// ------------------------------------------------------------------------------------------------
void BleoodProcessor::pushEvent (int type, int midi, float amount)
{
    int s1, z1, s2, z2;
    eventFifo.prepareToWrite (1, s1, z1, s2, z2);
    if (z1 > 0) events[(size_t) s1] = { type, midi, amount };
    else if (z2 > 0) events[(size_t) s2] = { type, midi, amount };
    eventFifo.finishedWrite (z1 + z2);
}

void BleoodProcessor::detectPitch (const float* mono, int n)
{
    const double sr2 = sr / decim;
    const int tmin = juce::jmax (2, (int) std::floor (sr2 / 1200.0));
    const int tmax = juce::jmin (yinMax, (int) std::ceil (sr2 / 80.0));
    const int ringN = (int) yinRing.size();

    for (int i = 0; i < n; ++i)
    {
        decimAcc += mono[i];
        if (++decimCount < decim) continue;
        yinRing[(size_t) yinWrite] = decimAcc / (float) decim;
        yinWrite = (yinWrite + 1) % ringN;
        decimAcc = 0.0f; decimCount = 0;
        if (++yinHopCount < 128) continue;
        yinHopCount = 0;

        const int len = yinW + tmax;
        for (int j = 0; j < len; ++j)
            yinFrame[(size_t) j] = yinRing[(size_t) ((yinWrite - len + j + ringN * 2) % ringN)];

        float rms = 0.0f;
        for (int j = 0; j < yinW; ++j) rms += yinFrame[(size_t) j] * yinFrame[(size_t) j];
        rms = std::sqrt (rms / yinW);
        peakRms = juce::jmax (rms, peakRms * 0.998f);
        const float gate = juce::jmax (0.004f, peakRms * 0.08f);

        int best = -1;
        double run = 0.0;
        yinD[0] = 1.0f;
        for (int tau = 1; tau <= tmax; ++tau)
        {
            double s = 0.0;
            for (int j = 0; j < yinW; ++j) { const float q = yinFrame[(size_t) j] - yinFrame[(size_t) (j + tau)]; s += q * q; }
            run += s;
            yinD[(size_t) tau] = run > 0.0 ? (float) (s * tau / run) : 1.0f;
        }
        for (int tau = tmin; tau < tmax; ++tau)
            if (yinD[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < tmax && yinD[(size_t) (tau + 1)] < yinD[(size_t) tau]) ++tau;
                best = tau; break;
            }

        const bool voiced = best > 0 && rms >= gate;
        const bool onset = rms > prevRms * 1.8f && rms > gate * 2.0f;
        prevRms = rms;

        if (! voiced)
        {
            recentCount = 0; pendingCount = 0;
            if (curNote >= 0) { pushEvent (2, curNote, 0.0f); curNote = -1; currentNote = -1; steps.clear(); }
            continue;
        }

        const float a = yinD[(size_t) (best - 1)], c = yinD[(size_t) (best + 1)], den = a - 2.0f * yinD[(size_t) best] + c;
        const double shift = den != 0.0f ? (a - c) / (2.0 * den) : 0.0;
        const double midiF = 69.0 + 12.0 * std::log2 (sr2 / (best + shift) / 440.0);
        for (int k = 4; k > 0; --k) recentMidi[(size_t) k] = recentMidi[(size_t) (k - 1)];
        recentMidi[0] = (int) std::round (midiF);
        recentCount = juce::jmin (5, recentCount + 1);
        std::array<int, 5> tmp = recentMidi;
        std::sort (tmp.begin(), tmp.begin() + recentCount);
        const int m = tmp[(size_t) (recentCount / 2)];

        if (curNote < 0) startNote (m);
        else if (m != curNote || onset)
        {
            if (onset || ++pendingCount >= 2) startNote (m);
        }
        else pendingCount = 0;
    }
}

void BleoodProcessor::startNote (int m)
{
    curNote = m; pendingCount = 0; currentNote = m;
    pushEvent (1, m, 0.0f);
    steps.clear();

    const float k = pAb->load() > 0.5f ? 0.0f : pJolly->load() / 10.0f;
    const float A = k * pJumpy->load() / 100.0f;
    if (A < 0.02f) return;

    const double bpm = (pSync->load() > 0.5f && hostHasBpm.load()) ? hostBpm.load() : (double) pSpeed->load();
    const double step = 60.0 / juce::jlimit (40.0, 300.0, bpm) / 4.0 * sr;
    const int cnt = juce::jlimit (1, 8, 2 + (int) std::round (A * 6.0f));
    const int pat = juce::jlimit (0, 5, (int) std::round (pPattern->load()));
    const int top = 12 * (juce::jlimit (0, 2, (int) std::round (pOct->load())) + 1);
    const double swing = pSwing->load() / 100.0;

    for (int i = 0; i < cnt; ++i)
    {
        if (i > 0 && rng.nextFloat() > 0.3f + A * 0.7f) continue;
        int iv = pat < 5 ? patterns[pat][i % 8] : chaos[rng.nextInt (7)];
        if (A > 0.75f && rng.nextFloat() < A - 0.7f) iv += 12;
        while (iv > top) iv -= 12;
        const double at = sampleClock + i * step + ((i % 2) ? step * swing : 0.0);
        steps.push_back ({ at, m + iv, 0.07f + A * 0.11f, (float) std::sin (i * 1.7) * 0.6f });
    }
    std::sort (steps.begin(), steps.end(), [] (const Step& x, const Step& y) { return x.at < y.at; });
}

void BleoodProcessor::triggerVoice (int midi, float vel, float pan)
{
    const double f0 = 440.0 * std::pow (2.0, (midi - 69) / 12.0);
    if (f0 > 9000.0 || f0 < 60.0) return;
    const int type = juce::jlimit (0, 3, (int) std::round (pVoice->load()));
    // ratio, amplitude, seconds to fade out
    static const float defs[4][3][3] = { { { 1, 1, 1.1f }, { 2.76f, .4f, .495f }, { 5.4f, .2f, .275f } },     // glockenspiel
                                         { { 1, 1, .9f },  { 3.9f, .3f, .18f },   { 9.1f, .12f, .072f } },    // music box
                                         { { 1, 1, 1.3f }, { 2, .45f, .78f },     { 3, .18f, .52f } },        // celesta
                                         { { 1, 1.3f, .45f }, { 2, .35f, .25f },  { 3, .15f, .15f } } };      // pluck
    Voice& v = voices[(size_t) nextVoice];
    nextVoice = (nextVoice + 1) % (int) voices.size();
    v.np = 0;
    for (int i = 0; i < 3; ++i)
    {
        const double f = f0 * defs[type][i][0];
        if (f > sr * 0.45) continue;
        const float amp = vel * defs[type][i][1];
        auto& p = v.p[(size_t) v.np++];
        p.phase = 0.0; p.inc = twoPi * f / sr; p.amp = amp;
        p.mul = (float) std::pow (1.0e-4 / juce::jmax (1.0e-4f, amp), 1.0 / (defs[type][i][2] * sr));
    }
    panGains (pan, v.gl, v.gr);
    v.attack = 0.0f;
    v.attackInc = (float) (1.0 / ((type == 2 ? 0.012 : 0.003) * sr));
    v.on = v.np > 0;
}

float BleoodProcessor::renderVoices (float& left, float& right)
{
    left = right = 0.0f;
    for (auto& v : voices)
    {
        if (! v.on) continue;
        float s = 0.0f, peak = 0.0f;
        for (int i = 0; i < v.np; ++i)
        {
            auto& p = v.p[(size_t) i];
            s += (float) std::sin (p.phase) * p.amp;
            p.phase += p.inc; if (p.phase > twoPi) p.phase -= twoPi;
            p.amp *= p.mul; peak = juce::jmax (peak, p.amp);
        }
        if (v.attack < 1.0f) { s *= v.attack; v.attack = juce::jmin (1.0f, v.attack + v.attackInc); }
        left += s * v.gl; right += s * v.gr;
        if (peak < 1.0e-5f) v.on = false;
    }
    return left + right;
}

// ------------------------------------------------------------------------------------------------
void BleoodProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numIn = getTotalNumInputChannels(), numOut = getTotalNumOutputChannels();
    for (int ch = numIn; ch < numOut; ++ch) buffer.clear (ch, 0, buffer.getNumSamples());

    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto bpm = pos->getBpm()) { hostBpm = *bpm; hostHasBpm = true; }

    const int numCh = juce::jmin (2, numOut);
    if (numCh < 1) return;
    float* io[2] = { buffer.getWritePointer (0), buffer.getWritePointer (numCh > 1 ? 1 : 0) };

    float sumSq = 0.0f;
    for (int start = 0; start < buffer.getNumSamples(); start += maxBlock)
    {
        const int n = juce::jmin (maxBlock, buffer.getNumSamples() - start);
        float* chunk[2] = { io[0] + start, io[1] + start };
        processChunk (chunk, numCh, start, n);
    }
    for (int ch = 0; ch < numCh; ++ch)
        sumSq += buffer.getRMSLevel (ch, 0, buffer.getNumSamples());
    outDb = juce::Decibels::gainToDecibels (sumSq / (float) numCh, -100.0f);
}

void BleoodProcessor::processChunk (float* const* io, int numCh, int, int n)
{
    updateFilters();
    const bool bypass = pAb->load() > 0.5f;
    const float k = bypass ? 0.0f : pJolly->load() / 10.0f;
    const bool mixMode = pEqMode->load() > 0.5f;

    gDry.setTargetValue (1.0f - k * (1.0f - pMix->load() / 100.0f));
    gEx.setTargetValue (k * pSparkle->load() / 100.0f * 0.55f);
    gCh.setTargetValue (k * pWidth->load() / 100.0f * 0.55f);
    gRv.setTargetValue (std::pow (k, 1.1f) * pGloss->load() / 100.0f * 1.05f);
    gDl.setTargetValue (k * pGloss->load() / 100.0f * 0.16f);
    gOut.setTargetValue (std::pow (pVol->load() / 100.0f, 1.5f) * 1.15f);
    const double bpm = (pSync->load() > 0.5f && hostHasBpm.load()) ? hostBpm.load() : (double) pSpeed->load();
    const double beat = 60.0 / juce::jlimit (40.0, 300.0, bpm);
    dTime0.setTargetValue ((float) juce::jmin (sr * 1.9, beat * 0.75 * sr));
    dTime1.setTargetValue ((float) juce::jmin (sr * 1.9, beat * sr));

    // 1) listen for melody notes (on the incoming audio only)
    float* mono = wEx.getWritePointer (0);
    for (int i = 0; i < n; ++i) mono[i] = numCh > 1 ? 0.5f * (io[0][i] + io[1][i]) : io[0][i];
    detectPitch (mono, n);

    // 2) input + jumpy bells
    float* inL = wIn.getWritePointer (0); float* inR = wIn.getWritePointer (1);
    for (int i = 0; i < n; ++i)
    {
        const double now = sampleClock + i;
        while (! steps.empty() && steps.front().at <= now)
        {
            const Step s = steps.front();
            steps.erase (steps.begin());
            if (! bypass) { triggerVoice (s.midi, s.vel, s.pan); pushEvent (3, s.midi, k * pJumpy->load() / 100.0f); }
        }
        float jl, jr; renderVoices (jl, jr);
        const float xl = io[0][i], xr = numCh > 1 ? io[1][i] : xl;
        inL[i] = xl + jl; inR[i] = xr + jr;
    }
    sampleClock += n;

    auto runEq = [this] (float& l, float& r)
    {
        for (int b = 0; b < 6; ++b)
            for (int s = 0; s < eqStages[(size_t) b]; ++s)
            { l = eq[(size_t) b][(size_t) s].process (0, l); r = eq[(size_t) b][(size_t) s].process (1, r); }
    };

    // 3) reverb path
    float* rL = wRev.getWritePointer (0); float* rR = wRev.getWritePointer (1);
    int tw = tapWrite.load (std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
    {
        float l = inL[i], r = inR[i];
        if (! mixMode) preTap[(size_t) ((tw + i) % tapSize)].store (0.5f * (l + r), std::memory_order_relaxed);
        if (! mixMode && eqActive) runEq (l, r);
        l = rvShelf.process (0, rvHp.process (0, l)); r = rvShelf.process (1, rvHp.process (1, r));
        rL[i] = l; rR[i] = r;
    }
    {
        juce::dsp::AudioBlock<float> rb (wRev);
        auto sub = rb.getSubBlock (0, (size_t) n);
        reverb.process (juce::dsp::ProcessContextReplacing<float> (sub));
    }

    // 4) sparkle exciter (2x oversampled so the tanh stays clean)
    float* eL = wEx.getWritePointer (0); float* eR = wEx.getWritePointer (1);
    for (int i = 0; i < n; ++i) { eL[i] = exHp1.process (0, inL[i]); eR[i] = exHp1.process (1, inR[i]); }
    {
        juce::dsp::AudioBlock<float> eb (wEx);
        auto sub = eb.getSubBlock (0, (size_t) n);
        auto up = exOver->processSamplesUp (sub);
        const float norm = 1.0f / std::tanh (6.0f);
        for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
        {
            float* d = up.getChannelPointer (ch);
            for (size_t i = 0; i < up.getNumSamples(); ++i) d[i] = std::tanh (juce::jlimit (-1.0f, 1.0f, d[i]) * 6.0f) * norm;
        }
        exOver->processSamplesDown (sub);
    }

    // 5) chorus + echoes + sum, EQ (whole-sound mode), air, presence
    float cl1, cr1, cl2, cr2, el0, er0, el1, er1;
    panGains (-0.85f, cl1, cr1); panGains (0.85f, cl2, cr2); panGains (-0.7f, el0, er0); panGains (0.7f, el1, er1);
    const double lfoInc1 = twoPi * 0.63 / sr, lfoInc2 = twoPi * 0.83 / sr;
    float revSq = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float m = 0.5f * (inL[i] + inR[i]);
        const float cIn = chHp.process (0, m);
        ch1.push (cIn); ch2.push (cIn);
        const float c1 = ch1.read ((float) ((0.019 + 0.0035 * std::sin (lfo1)) * sr));
        const float c2 = ch2.read ((float) ((0.026 + 0.0035 * std::sin (lfo2)) * sr));
        lfo1 += lfoInc1; lfo2 += lfoInc2; if (lfo1 > twoPi) lfo1 -= twoPi; if (lfo2 > twoPi) lfo2 -= twoPi;

        const float dIn = dlHp.process (0, m);
        const float t0 = dTime0.getNextValue(), t1 = dTime1.getNextValue();
        const float y0 = dlLp0.process (0, dl0.read (t0)), y1 = dlLp0.process (1, dl1.read (t1));
        dl0.push (dIn + y0 * 0.36f); dl1.push (dIn + y1 * 0.36f);

        const float gd = gDry.getNextValue(), ge = gEx.getNextValue(), gc = gCh.getNextValue(), gr = gRv.getNextValue(), gdl = gDl.getNextValue();
        const float rvl = rL[i] * gr, rvr = rR[i] * gr;
        revSq += rvl * rvl + rvr * rvr;
        float l = inL[i] * gd + eL[i] * ge + (c1 * cl1 + c2 * cl2) * gc + rvl + (y0 * el0 + y1 * el1) * gdl;
        float r = inR[i] * gd + eR[i] * ge + (c1 * cr1 + c2 * cr2) * gc + rvr + (y0 * er0 + y1 * er1) * gdl;

        const size_t ti = (size_t) ((tw + i) % tapSize);
        if (mixMode)
        {
            preTap[ti].store (0.5f * (l + r), std::memory_order_relaxed);
            if (eqActive) runEq (l, r);
            postTap[ti].store (0.5f * (l + r), std::memory_order_relaxed);
        }
        else postTap[ti].store (0.5f * (rvl + rvr), std::memory_order_relaxed);

        l = presence.process (0, airShelf.process (0, l)); r = presence.process (1, airShelf.process (1, r));
        inL[i] = l; inR[i] = r;
    }
    tapWrite.store ((tw + n) % tapSize, std::memory_order_release);
    revDb = juce::Decibels::gainToDecibels (std::sqrt (revSq / (2.0f * (float) juce::jmax (1, n))), -100.0f);

    // 6) glue compressor + output level
    {
        juce::dsp::AudioBlock<float> ob (wIn);
        auto sub = ob.getSubBlock (0, (size_t) n);
        comp.process (juce::dsp::ProcessContextReplacing<float> (sub));
    }
    for (int i = 0; i < n; ++i)
    {
        const float g = gOut.getNextValue();
        if (numCh > 1) { io[0][i] = inL[i] * g; io[1][i] = inR[i] * g; }
        else io[0][i] = 0.5f * (inL[i] + inR[i]) * g;
    }
}

// ------------------------------------------------------------------------------------------------
void BleoodProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void BleoodProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* BleoodProcessor::createEditor() { return new BleoodEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new BleoodProcessor(); }
