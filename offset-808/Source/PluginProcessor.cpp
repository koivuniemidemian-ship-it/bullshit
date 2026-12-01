#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

namespace
{
    // The shared per-sample DSP, used live and for offline renders.
    struct Chain
    {
        float glideCoef = 0.0f, driveGain = 1.0f, driveNorm = 1.0f, outGain = 1.0f, range = 0.5f;
        bool drive = false;

        void setup (float rangeIn, float glideMs, float driveDb, float outDb, double rate)
        {
            range     = rangeIn;
            glideCoef = glideMs > 0.0f ? (float) std::exp (-1.0 / (rate * glideMs / 1000.0)) : 0.0f;
            drive     = driveDb > 0.001f;
            driveGain = juce::Decibels::decibelsToGain (driveDb);
            driveNorm = drive ? std::tanh (driveGain) : 1.0f;
            outGain   = juce::Decibels::decibelsToGain (outDb);
        }

        float shape (float x, float offset) const
        {
            float y = x + offset;
            if (drive)
                y = std::tanh (y * driveGain) / driveNorm;
            return y * outGain;
        }
    };

    float curveAt (const std::array<std::atomic<float>, OffsetProcessor::curveSize>& c, double t)
    {
        constexpr int n = OffsetProcessor::curveSize;
        const double p = juce::jlimit (0.0, 1.0, t) * (n - 1);
        const int i = juce::jmin (n - 2, (int) p);
        const float f = (float) (p - i);
        return c[(size_t) i].load (std::memory_order_relaxed) * (1.0f - f)
             + c[(size_t) i + 1].load (std::memory_order_relaxed) * f;
    }
}

OffsetProcessor::OffsetProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    formats.registerBasicFormats();

    // default curve: a quick push up on the hit that falls away
    for (int i = 0; i < curveSize; ++i)
    {
        const float ms = (float) i / (curveSize - 1) * 1500.0f;
        curve[(size_t) i].store (ms < 2.0f ? ms / 2.0f * 0.9f : 0.9f * std::exp (-(ms - 2.0f) / 18.0f));
    }

    pRange     = apvts.getRawParameterValue ("range");
    pGlide     = apvts.getRawParameterValue ("glide");
    pDrive     = apvts.getRawParameterValue ("drive");
    pOut       = apvts.getRawParameterValue ("output");
    pLength    = apvts.getRawParameterValue ("length");
    pThreshold = apvts.getRawParameterValue ("threshold");
}

juce::AudioProcessorValueTreeState::ParameterLayout OffsetProcessor::createLayout()
{
    using P = juce::AudioParameterFloat;
    using R = juce::NormalisableRange<float>;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> ps;

    auto attr = [] (const juce::String& unit, int decimals)
    {
        return juce::AudioParameterFloatAttributes()
            .withLabel (unit)
            .withStringFromValueFunction ([decimals] (float v, int) { return juce::String (v, decimals); });
    };

    ps.push_back (std::make_unique<P> (juce::ParameterID { "range", 1 },     "Range",     R (0.05f, 1.0f, 0.01f), 0.5f, attr ("", 2)));
    ps.push_back (std::make_unique<P> (juce::ParameterID { "glide", 1 },     "Glide",     R (0.0f, 40.0f, 0.1f), 3.0f, attr ("ms", 1)));
    ps.push_back (std::make_unique<P> (juce::ParameterID { "drive", 1 },     "Drive",     R (0.0f, 30.0f, 0.1f), 6.0f, attr ("dB", 1)));
    ps.push_back (std::make_unique<P> (juce::ParameterID { "output", 1 },    "Output",    R (-18.0f, 6.0f, 0.1f), -3.0f, attr ("dB", 1)));
    auto lenRange = R (20.0f, maxLengthMs, 1.0f);
    lenRange.setSkewForCentre (600.0f);
    ps.push_back (std::make_unique<P> (juce::ParameterID { "length", 1 },    "Length",    lenRange, 1500.0f, attr ("ms", 0)));
    ps.push_back (std::make_unique<P> (juce::ParameterID { "threshold", 1 }, "Trigger",   R (-60.0f, 0.0f, 0.1f), -30.0f, attr ("dB", 1)));
    return { ps.begin(), ps.end() };
}

OffsetProcessor::Settings OffsetProcessor::readSettings() const
{
    return { pRange->load(), pGlide->load(), pDrive->load(), pOut->load(), pLength->load(), pThreshold->load() };
}

bool OffsetProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void OffsetProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate > 0 ? sampleRate : 44100.0;
    env = 0.0f;
    glideState = 0.0f;
    armed = true;
    pos = sinceTrigger = 1 << 30;
    previewing.store (false);   // the preview buffer was resampled for the old rate
}

void OffsetProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = getTotalNumOutputChannels();
    const int n = buffer.getNumSamples();
    for (int ch = getTotalNumInputChannels(); ch < numCh; ++ch)
        buffer.clear (ch, 0, n);

    const auto s = readSettings();
    Chain chain;
    chain.setup (s.range, s.glideMs, s.driveDb, s.outDb, sr);

    const int64_t lenS = juce::jmax<int64_t> (1, (int64_t) (s.lengthMs / 1000.0 * sr));
    const float thr = juce::Decibels::decibelsToGain (s.thresholdDb);
    const float rearm = thr * 0.5f;
    const float atk = (float) std::exp (-1.0 / (sr * 0.0005));
    const float rel = (float) std::exp (-1.0 / (sr * 0.05));
    const int64_t minRetrig = (int64_t) (0.03 * sr);

    auto pv = std::atomic_load (&preview);
    const bool doPreview = previewing.load() && pv != nullptr;
    const int pvLen = pv ? pv->getNumSamples() : 0;
    const int pvCh  = pv ? pv->getNumChannels() : 0;

    auto* const* data = buffer.getArrayOfWritePointers();
    float peak = 0.0f;

    int pvIdx = previewIndex.load();
    bool pvOn = doPreview;

    for (int i = 0; i < n; ++i)
    {
        if (pvOn && pvIdx < pvLen)
        {
            for (int ch = 0; ch < numCh; ++ch)
                data[ch][i] += pv->getSample (ch % pvCh, pvIdx);
            if (++pvIdx >= pvLen)
            {
                pvOn = false;
                previewing.store (false);
            }
        }

        float in = 0.0f;
        for (int ch = 0; ch < numCh; ++ch)
            in = juce::jmax (in, std::abs (data[ch][i]));
        env = in > env ? atk * env + (1.0f - atk) * in : rel * env + (1.0f - rel) * in;

        if (armed && env > thr && sinceTrigger > minRetrig)
        {
            pos = 0;
            sinceTrigger = 0;
            armed = false;
        }
        else if (! armed && env < rearm)
        {
            armed = true;
        }
        ++sinceTrigger;

        const double t = pos < lenS ? (double) pos / (double) lenS : 1.0;
        if (pos < lenS) ++pos;

        const float target = curveAt (curve, t) * chain.range;
        glideState = chain.glideCoef * glideState + (1.0f - chain.glideCoef) * target;

        for (int ch = 0; ch < numCh; ++ch)
        {
            const float y = chain.shape (data[ch][i], glideState);
            data[ch][i] = y;
            peak = juce::jmax (peak, std::abs (y));
        }
    }

    if (doPreview)
        previewIndex.store (pvIdx);

    curvePos.store (pos < lenS ? (float) ((double) pos / (double) lenS) : -1.0f);
    peakOut.store (juce::jmax (peak, peakOut.load() * 0.9f));
}

// ---------------------------------------------------------------- curve

void OffsetProcessor::setCurve (const std::vector<float>& c)
{
    for (int i = 0; i < curveSize && i < (int) c.size(); ++i)
        curve[(size_t) i].store (juce::jlimit (-1.0f, 1.0f, c[(size_t) i]));
    ++curveVersion;
}

std::vector<float> OffsetProcessor::getCurve() const
{
    std::vector<float> c ((size_t) curveSize);
    for (int i = 0; i < curveSize; ++i)
        c[(size_t) i] = curve[(size_t) i].load();
    return c;
}

// ---------------------------------------------------------------- sample

bool OffsetProcessor::loadSample (const juce::File& file, bool setLengthFromSample)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 0)
        return false;

    const int maxSamples = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 30.0));
    const int ch = (int) juce::jlimit (1u, 2u, reader->numChannels);
    juce::AudioBuffer<float> buf (ch, maxSamples);
    reader->read (&buf, 0, maxSamples, 0, true, ch > 1);

    stopPreview();
    sample = std::move (buf);
    fileRate = reader->sampleRate > 0 ? reader->sampleRate : 44100.0;
    sampleFile = file;
    ++sampleVersion;

    if (setLengthFromSample)
    {
        const float ms = juce::jlimit (20.0f, maxLengthMs, (float) (sample.getNumSamples() / fileRate * 1000.0));
        if (auto* p = apvts.getParameter ("length"))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (ms));
            p->endChangeGesture();
        }
    }
    return true;
}

juce::AudioBuffer<float> OffsetProcessor::renderSample() const
{
    juce::AudioBuffer<float> out;
    if (! hasSample())
        return out;

    out.makeCopyOf (sample);
    const auto s = readSettings();
    Chain chain;
    chain.setup (s.range, s.glideMs, s.driveDb, s.outDb, fileRate);

    const int n = out.getNumSamples();
    const double lenS = juce::jmax (1.0, s.lengthMs / 1000.0 * fileRate);
    float g = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float target = curveAt (curve, i / lenS) * chain.range;
        g = i == 0 ? target : chain.glideCoef * g + (1.0f - chain.glideCoef) * target;
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            out.setSample (ch, i, chain.shape (out.getSample (ch, i), g));
    }
    return out;
}

juce::File OffsetProcessor::defaultExportFile() const
{
    const auto dir = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("OFFSET 808");
    const auto base = sampleFile.existsAsFile() ? sampleFile.getFileNameWithoutExtension() : juce::String ("808");
    return dir.getChildFile (base + "_offset.wav");
}

juce::File OffsetProcessor::exportWav (const juce::File& target) const
{
    if (! hasSample())
        return {};
    const auto rendered = renderSample();

    target.getParentDirectory().createDirectory();
    target.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (new juce::FileOutputStream (target));
    if (static_cast<juce::FileOutputStream*> (stream.get())->failedToOpen())
        return {};

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), fileRate,
                                                                          (unsigned int) rendered.getNumChannels(),
                                                                          24, {}, 0));
    if (writer == nullptr)
        return {};
    stream.release();   // the writer owns it now

    juce::AudioBuffer<float> clipped (rendered);
    for (int ch = 0; ch < clipped.getNumChannels(); ++ch)
        juce::FloatVectorOperations::clip (clipped.getWritePointer (ch), clipped.getReadPointer (ch), -1.0f, 1.0f, clipped.getNumSamples());
    if (! writer->writeFromAudioSampleBuffer (clipped, 0, clipped.getNumSamples()))
        return {};
    writer.reset();
    return target;
}

// ---------------------------------------------------------------- preview

void OffsetProcessor::startPreview()
{
    if (! hasSample())
        return;

    // resample the dry 808 to the host rate (linear is fine for auditioning)
    const double ratio = fileRate / sr;
    const int outLen = (int) (sample.getNumSamples() / ratio);
    auto buf = std::make_shared<juce::AudioBuffer<float>> (sample.getNumChannels(), juce::jmax (1, outLen));
    for (int ch = 0; ch < sample.getNumChannels(); ++ch)
    {
        const float* src = sample.getReadPointer (ch);
        float* dst = buf->getWritePointer (ch);
        for (int i = 0; i < buf->getNumSamples(); ++i)
        {
            const double p = i * ratio;
            const int k = (int) p;
            const float f = (float) (p - k);
            const float a = src[juce::jmin (k, sample.getNumSamples() - 1)];
            const float b = src[juce::jmin (k + 1, sample.getNumSamples() - 1)];
            dst[i] = a + (b - a) * f;
        }
    }

    previewing.store (false);
    if (preview) retired.push_back (preview);
    if (retired.size() > 8) retired.erase (retired.begin());
    previewIndex.store (0);
    std::atomic_store (&preview, buf);
    previewing.store (true);
}

void OffsetProcessor::stopPreview()
{
    previewing.store (false);
}

// ---------------------------------------------------------------- state

void OffsetProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    juce::ValueTree extra ("OFFSET808");
    const auto c = getCurve();
    juce::MemoryBlock mb (c.data(), c.size() * sizeof (float));
    extra.setProperty ("curve", mb.toBase64Encoding(), nullptr);
    extra.setProperty ("sample", sampleFile.getFullPathName(), nullptr);
    state.removeChild (state.getChildWithName ("OFFSET808"), nullptr);
    state.appendChild (extra, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void OffsetProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto extra = state.getChildWithName ("OFFSET808");
    if (extra.isValid())
    {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding (extra.getProperty ("curve").toString()) && mb.getSize() == curveSize * sizeof (float))
        {
            std::vector<float> c ((size_t) curveSize);
            std::memcpy (c.data(), mb.getData(), mb.getSize());
            setCurve (c);
        }

        const juce::File f (extra.getProperty ("sample").toString());
        if (f.existsAsFile())
        {
            juce::WeakReference<OffsetProcessor> weak (this);
            juce::MessageManager::callAsync ([weak, f]
            {
                if (auto* p = weak.get())
                    p->loadSample (f, false);
            });
        }
        state.removeChild (extra, nullptr);
    }
    apvts.replaceState (state);
}

juce::AudioProcessorEditor* OffsetProcessor::createEditor()
{
    return new OffsetEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new OffsetProcessor();
}
