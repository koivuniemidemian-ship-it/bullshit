#include "PluginEditor.h"
#include "BinaryData.h"
#include <cstring>
#include <optional>

namespace { constexpr int specPoints = 128; }

juce::File BleoodEditor::presetFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
             .getChildFile ("ballhogaudio").getChildFile ("How Bleood Stole Xmas").getChildFile ("presets.json");
}

juce::WebBrowserComponent::Options BleoodEditor::makeOptions()
{
    auto base = juce::WebBrowserComponent::Options{};
   #if JUCE_WINDOWS
    base = base.withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
               .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2{}
                   .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("BleoodWebView2")));
   #endif
    return base
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withResourceProvider ([this] (const juce::String& url) { return getResource (url); })
        .withEventListener ("ready", [this] (const juce::var&) { sendInit(); })
        .withEventListener ("set", [this] (const juce::var& v)
        {
            const auto values = v.getProperty ("values", juce::var());
            if (auto* obj = values.getDynamicObject())
                for (const auto& prop : obj->getProperties())
                {
                    const auto id = prop.name.toString();
                    auto* p = proc.apvts.getParameter (id);
                    if (p == nullptr) continue;
                    const float norm = p->convertTo0to1 ((float) (double) prop.value);
                    if (std::abs (p->getValue() - norm) < 1.0e-7f) continue;
                    const bool wrap = openGestures.count (id) == 0;
                    if (wrap) p->beginChangeGesture();
                    p->setValueNotifyingHost (norm);
                    if (wrap) p->endChangeGesture();
                }
        })
        .withEventListener ("gesture", [this] (const juce::var& v)
        {
            const auto id = v.getProperty ("id", "").toString();
            auto* p = proc.apvts.getParameter (id);
            if (p == nullptr) return;
            const bool begin = (bool) v.getProperty ("begin", false);
            if (begin && openGestures.count (id) == 0)      { p->beginChangeGesture(); openGestures.insert (id); }
            else if (! begin && openGestures.count (id) > 0) { p->endChangeGesture();   openGestures.erase (id); }
        })
        .withEventListener ("meta", [this] (const juce::var& v)
        {
            proc.apvts.state.setProperty ("preset", v.getProperty ("preset", "b:1"), nullptr);
            proc.apvts.state.setProperty ("dirty", v.getProperty ("dirty", false), nullptr);
            proc.apvts.state.setProperty ("prefs", v.getProperty ("prefs", "{}"), nullptr);
        })
        .withEventListener ("custom", [] (const juce::var& v)
        {
            const auto f = presetFile();
            f.getParentDirectory().createDirectory();
            f.replaceWithText (v.getProperty ("json", "[]").toString());
        });
}

BleoodEditor::BleoodEditor (BleoodProcessor& p)
    : AudioProcessorEditor (&p), proc (p), browser (makeOptions()), ids (BleoodProcessor::allParamIds())
{
    fftData.assign ((size_t) BleoodProcessor::tapSize * 2, 0.0f);
    smoothPre.assign ((size_t) specPoints, 0.0f);
    smoothPost.assign ((size_t) specPoints, 0.0f);

    addAndMakeVisible (browser);
    browser.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());

    setResizable (true, true);
    setResizeLimits (designW * 50 / 100, designH * 50 / 100, designW * 14 / 10, designH * 14 / 10);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) designW / (double) designH);
    setSize (designW * 70 / 100, designH * 70 / 100);

    startTimerHz (30);
}

BleoodEditor::~BleoodEditor()
{
    stopTimer();
    for (const auto& id : openGestures)
        if (auto* p = proc.apvts.getParameter (id)) p->endChangeGesture();
}

void BleoodEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff0d1714)); }
void BleoodEditor::resized() { browser.setBounds (getLocalBounds()); }

std::optional<juce::WebBrowserComponent::Resource> BleoodEditor::getResource (const juce::String& url)
{
    const auto path = url.fromLastOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false);
    auto make = [] (const char* data, int size, const char* mime)
    {
        std::vector<std::byte> bytes ((size_t) size);
        std::memcpy (bytes.data(), data, bytes.size());
        return juce::WebBrowserComponent::Resource { std::move (bytes), mime };
    };
    if (path.isEmpty() || path == "index.html") return make (BinaryData::index_html, BinaryData::index_htmlSize, "text/html");
    if (path == "bleood.jpg")                   return make (BinaryData::bleood_jpg, BinaryData::bleood_jpgSize, "image/jpeg");
    return std::nullopt;
}

juce::var BleoodEditor::paramSnapshot() const
{
    auto* o = new juce::DynamicObject();
    for (const auto& id : ids)
        if (auto* p = proc.apvts.getParameter (id))
            o->setProperty (id, (double) p->convertFrom0to1 (p->getValue()));
    return juce::var (o);
}

void BleoodEditor::sendInit()
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("p", paramSnapshot());
    o->setProperty ("preset", proc.apvts.state.getProperty ("preset", "b:1"));
    o->setProperty ("dirty", proc.apvts.state.getProperty ("dirty", false));
    o->setProperty ("prefs", proc.apvts.state.getProperty ("prefs", "{}"));
    const auto f = presetFile();
    o->setProperty ("custom", f.existsAsFile() ? f.loadFileAsString() : juce::String ("[]"));
    o->setProperty ("rate", proc.currentRate());
    browser.emitEventIfBrowserIsVisible ("init", juce::var (o));
}

juce::Array<juce::var> BleoodEditor::spectrum (const std::array<std::atomic<float>, BleoodProcessor::tapSize>& tap, std::vector<float>& smooth)
{
    constexpr int N = BleoodProcessor::tapSize;
    const int w = proc.tapWrite.load (std::memory_order_acquire);
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    for (int i = 0; i < N; ++i) fftData[(size_t) i] = tap[(size_t) ((w + i) % N)].load (std::memory_order_relaxed);
    window.multiplyWithWindowingTable (fftData.data(), (size_t) N);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    const double sr = proc.currentRate() > 0 ? proc.currentRate() : 44100.0;
    juce::Array<juce::var> out;
    for (int b = 0; b < specPoints; ++b)
    {
        const double f  = 20.0 * std::pow (1000.0, b / (double) (specPoints - 1));
        const double fl = 20.0 * std::pow (1000.0, (b - 0.5) / (double) (specPoints - 1));
        const double fh = 20.0 * std::pow (1000.0, (b + 0.5) / (double) (specPoints - 1));
        const double bin = f / sr * N;
        const int i0 = juce::jlimit (1, N / 2 - 2, (int) std::floor (fl / sr * N));
        const int i1 = juce::jlimit (i0, N / 2 - 1, (int) std::ceil (fh / sr * N));
        float m = 0.0f;
        if (i1 - i0 <= 1)
        {
            const int a = juce::jlimit (1, N / 2 - 2, (int) std::floor (bin));
            const float t = (float) juce::jlimit (0.0, 1.0, bin - a);
            m = fftData[(size_t) a] * (1.0f - t) + fftData[(size_t) a + 1] * t;
        }
        else for (int i = i0; i <= i1; ++i) m = juce::jmax (m, fftData[(size_t) i]);
        auto& s = smooth[(size_t) b];
        s = s * 0.8f + (m / (float) N) * 0.2f;
        out.add (std::round (juce::Decibels::gainToDecibels (s, -140.0f) * 10.0f) / 10.0);
    }
    return out;
}

void BleoodEditor::timerCallback()
{
    juce::Array<juce::var> ev;
    int s1, z1, s2, z2;
    const int ready = proc.eventFifo.getNumReady();
    proc.eventFifo.prepareToRead (ready, s1, z1, s2, z2);
    auto add = [&] (int start, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const auto& e = proc.events[(size_t) (start + i)];
            juce::Array<juce::var> a; a.add (e.type); a.add (e.midi); a.add (std::round (e.amount * 100.0f) / 100.0);
            ev.add (a);
        }
    };
    add (s1, z1); add (s2, z2);
    proc.eventFifo.finishedRead (z1 + z2);

    auto* o = new juce::DynamicObject();
    o->setProperty ("p", paramSnapshot());
    o->setProperty ("lvl", std::round (proc.outDb.load() * 10.0f) / 10.0);
    o->setProperty ("rvl", std::round (proc.revDb.load() * 10.0f) / 10.0);
    o->setProperty ("bpm", proc.hostBpm.load());
    o->setProperty ("hostBpm", proc.hostHasBpm.load());
    o->setProperty ("note", proc.currentNote.load());
    o->setProperty ("rate", proc.currentRate());
    o->setProperty ("pre", spectrum (proc.preTap, smoothPre));
    o->setProperty ("post", spectrum (proc.postTap, smoothPost));
    o->setProperty ("ev", ev);
    browser.emitEventIfBrowserIsVisible ("state", juce::var (o));
}
