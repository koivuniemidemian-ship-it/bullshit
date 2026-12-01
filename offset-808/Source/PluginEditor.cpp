#include "PluginEditor.h"
#include <cmath>

namespace
{
    const juce::Colour ink     { 0xfff2f2f2 };
    const juce::Colour mute    { 0xff8a8a8a };
    const juce::Colour dim     { 0xff555555 };
    const juce::Colour line    { 0xff222222 };
    const juce::Colour edge    { 0xff2a2a2a };
    const juce::Colour key     { 0xff0d0d0d };
    const juce::Colour keyHot  { 0xff1a1a1a };

    juce::Font font (float h, bool bold = false)
    {
        juce::Font f (juce::FontOptions { h });
        return bold ? f.boldened() : f;
    }

    bool isAudioFile (const juce::String& path)
    {
        return juce::File (path).hasFileExtension ("wav;aif;aiff;mp3;flac;ogg;m4a;caf");
    }
}

// ============================================================== look and feel

OffsetLookAndFeel::OffsetLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, juce::Colours::black);
    setColour (juce::TextButton::buttonColourId, key);
    setColour (juce::TextButton::buttonOnColourId, ink);
    setColour (juce::TextButton::textColourOffId, ink);
    setColour (juce::TextButton::textColourOnId, juce::Colours::black);
    setColour (juce::Label::textColourId, ink);
}

void OffsetLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                          float start, float end, juce::Slider&)
{
    const auto b = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
    const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f;
    const auto c = b.getCentre();
    const float angle = start + pos * (end - start);

    juce::Path track;
    track.addCentredArc (c.x, c.y, r - 2.0f, r - 2.0f, 0.0f, start, end, true);
    g.setColour (line);
    g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (pos > 0.003f)
    {
        juce::Path val;
        val.addCentredArc (c.x, c.y, r - 2.0f, r - 2.0f, 0.0f, start, angle, true);
        g.setColour (ink);
        g.strokePath (val, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float body = r * 0.68f;
    g.setColour (key);
    g.fillEllipse (c.x - body, c.y - body, body * 2.0f, body * 2.0f);
    g.setColour (edge);
    g.drawEllipse (c.x - body, c.y - body, body * 2.0f, body * 2.0f, 1.0f);

    const auto dir = juce::Point<float> (std::sin (angle), -std::cos (angle));
    g.setColour (ink);
    g.drawLine ({ c + dir * (body * 0.35f), c + dir * (body * 0.9f) }, 2.5f);
}

void OffsetLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                                              bool highlighted, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState() || (bool) b.getProperties()["primary"];
    juce::Colour fill = on ? ink : (highlighted || down ? keyHot : key);
    if (on && (highlighted || down)) fill = fill.darker (0.12f);
    g.setColour (fill);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (on ? ink : edge);
    g.drawRoundedRectangle (r, 7.0f, 1.0f);
}

juce::Font OffsetLookAndFeel::getTextButtonFont (juce::TextButton&, int)
{
    return font (14.0f);
}

// ============================================================== display

CurveDisplay::CurveDisplay (OffsetProcessor& p) : proc (p)
{
    curve = proc.getCurve();
    seenCurveVersion = proc.curveVersion.load();
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
}

float CurveDisplay::xOf (double f) const { return (float) ((f - v0) / (v1 - v0) * getWidth()); }
double CurveDisplay::fOf (float x) const { return v0 + (double) x / juce::jmax (1, getWidth()) * (v1 - v0); }
float CurveDisplay::yOf (float v) const  { return getHeight() * 0.5f - v * (getHeight() * 0.5f - 14.0f); }

CurveDisplay::Point CurveDisplay::toCurve (juce::Point<float> p, bool erase) const
{
    constexpr int n = OffsetProcessor::curveSize;
    const float x = juce::jlimit (0.0f, (float) getWidth(), p.x);
    const int i = juce::roundToInt (juce::jlimit (0.0, 1.0, fOf (x)) * (n - 1));
    const float range = proc.apvts.getRawParameterValue ("range")->load();
    const float v = (getHeight() * 0.5f - p.y) / (getHeight() * 0.5f - 14.0f) / range;
    return { i, erase ? 0.0f : juce::jlimit (-1.0f, 1.0f, v) };
}

void CurveDisplay::segment (Point a, Point b)
{
    const int n = std::abs (b.first - a.first);
    for (int k = 0; k <= n; ++k)
    {
        const float t = n > 0 ? (float) k / (float) n : 1.0f;
        const int i = juce::roundToInt (a.first + (b.first - a.first) * t);
        curve[(size_t) juce::jlimit (0, (int) curve.size() - 1, i)] = a.second + (b.second - a.second) * t;
    }
}

void CurveDisplay::push()
{
    proc.setCurve (curve);
    seenCurveVersion = proc.curveVersion.load();
    markDirty();
}

void CurveDisplay::mouseDown (const juce::MouseEvent& e)
{
    erasing = tool == Tool::erase || e.mods.isAltDown() || e.mods.isPopupMenu();
    undoStack.push_back (curve);
    if (undoStack.size() > 60) undoStack.erase (undoStack.begin());

    const auto p = toCurve (e.position, erasing);
    if (tool == Tool::line && ! erasing)
    {
        lineBase = curve;
        lineStart = p;
    }
    else
    {
        curve[(size_t) p.first] = p.second;
        last = p;
    }
    push();
}

void CurveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    hoverX = e.position.x;
    const auto p = toCurve (e.position, erasing);
    if (lineStart)
    {
        curve = lineBase;
        segment (*lineStart, p);
    }
    else if (last)
    {
        segment (*last, p);
        last = p;
    }
    push();
}

void CurveDisplay::mouseUp (const juce::MouseEvent&)
{
    last.reset();
    lineStart.reset();
}

void CurveDisplay::mouseMove (const juce::MouseEvent& e) { hoverX = e.position.x; repaint(); }
void CurveDisplay::mouseExit (const juce::MouseEvent&)    { hoverX = -1.0f; repaint(); }

void CurveDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const bool pan = e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY);
    if (pan)
    {
        const double d = -(w.deltaX != 0.0f ? w.deltaX : w.deltaY) * (v1 - v0);
        setView (v0 + d, v1 + d);
    }
    else
    {
        const double f = fOf (e.position.x);
        const double k = std::exp (-w.deltaY * 2.0);
        setView (f - (f - v0) * k, f + (v1 - f) * k);
    }
}

void CurveDisplay::setView (double a, double b)
{
    const double span = juce::jlimit (0.002, 1.0, b - a);
    a = juce::jlimit (0.0, 1.0 - span, a);
    v0 = a;
    v1 = a + span;
    repaint();
    if (onViewChanged) onViewChanged();
}

void CurveDisplay::viewFull() { setView (0.0, 1.0); }

void CurveDisplay::viewTransient()
{
    const float lenMs = proc.apvts.getRawParameterValue ("length")->load();
    double onset = 0.0;
    if (proc.hasSample())
    {
        const auto& s = proc.getSample();
        for (int i = 0; i < s.getNumSamples(); ++i)
            if (std::abs (s.getSample (0, i)) > 0.02f)
            {
                onset = i / proc.getSampleRateOfFile() * 1000.0 / lenMs;
                break;
            }
    }
    const double span = juce::jmin (1.0, 120.0 / lenMs);
    const double a = juce::jmax (0.0, onset - span * 0.08);
    setView (a, a + span);
}

void CurveDisplay::undo()
{
    if (undoStack.empty()) return;
    curve = undoStack.back();
    undoStack.pop_back();
    push();
}

void CurveDisplay::clear()
{
    undoStack.push_back (curve);
    std::fill (curve.begin(), curve.end(), 0.0f);
    push();
}

void CurveDisplay::refreshFromProcessor()
{
    curve = proc.getCurve();
    seenCurveVersion = proc.curveVersion.load();
    markDirty();
}

void CurveDisplay::tick()
{
    if (proc.sampleVersion.load() != seenSampleVersion)
    {
        seenSampleVersion = proc.sampleVersion.load();
        processedDirty = true;
        viewFull();
    }
    if (proc.curveVersion.load() != seenCurveVersion)
        refreshFromProcessor();

    const float pos = proc.curvePos.load();
    if (pos != lastPos)
    {
        lastPos = pos;
        repaint();
    }
}

void CurveDisplay::rebuildProcessed()
{
    processed = proc.renderSample();
    processedDirty = false;
}

void CurveDisplay::drawWave (juce::Graphics& g, const juce::AudioBuffer<float>& buf, juce::Colour c) const
{
    const float lenMs = proc.apvts.getRawParameterValue ("length")->load();
    const double samplesPerCurve = lenMs / 1000.0 * proc.getSampleRateOfFile();
    const int n = buf.getNumSamples();
    g.setColour (c);
    for (int x = 0; x < getWidth(); ++x)
    {
        const int a = (int) (fOf ((float) x) * samplesPerCurve);
        int b = (int) (fOf ((float) x + 1.0f) * samplesPerCurve);
        if (a >= n) break;
        b = juce::jlimit (a + 1, n, b + 1);
        float mn = 1e9f, mx = -1e9f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            const auto r = juce::FloatVectorOperations::findMinAndMax (buf.getReadPointer (ch, juce::jmax (0, a - 1)), b - juce::jmax (0, a - 1));
            mn = juce::jmin (mn, r.getStart());
            mx = juce::jmax (mx, r.getEnd());
        }
        const float y0 = yOf (mx), y1 = yOf (mn);
        g.fillRect ((float) x, y0, 1.0f, juce::jmax (1.0f, y1 - y0));
    }
}

void CurveDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (bounds, 10.0f);

    juce::Path clip;
    clip.addRoundedRectangle (bounds, 10.0f);
    g.saveState();
    g.reduceClipRegion (clip);

    const float W = (float) getWidth(), H = (float) getHeight();
    const float lenMs = proc.apvts.getRawParameterValue ("length")->load();
    const float range = proc.apvts.getRawParameterValue ("range")->load();

    // time grid
    const double t0 = v0 * lenMs, t1 = v1 * lenMs;
    const double maxLines = juce::jlimit (3.0, 10.0, W / 90.0);
    double step = 5000.0;
    for (double s : { 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0 })
        if ((t1 - t0) / s <= maxLines) { step = s; break; }
    g.setFont (font (11.0f));
    for (double t = std::ceil (t0 / step) * step; t <= t1; t += step)
    {
        const float x = std::round (xOf (t / lenMs)) + 0.5f;
        g.setColour (juce::Colour (0xff141414));
        g.drawVerticalLine ((int) x, 0.0f, H);
        if (x < W - 44.0f)
        {
            g.setColour (dim);
            g.drawText ((step < 1.0 ? juce::String (t, 1) : juce::String ((int) std::round (t))) + " ms",
                        (int) x + 4, 4, 70, 14, juce::Justification::left);
        }
    }
    g.setColour (edge);
    g.drawHorizontalLine ((int) (H * 0.5f), 0.0f, W);

    if (proc.hasSample())
    {
        if (processedDirty) rebuildProcessed();
        drawWave (g, proc.getSample(), juce::Colours::white.withAlpha (0.11f));
        if (processed.getNumSamples() > 0)
            drawWave (g, processed, mute);
    }
    else
    {
        g.setColour (dim);
        g.setFont (font (15.0f));
        g.drawText ("Drop an 808 here, or click Load 808", getLocalBounds().withTrimmedTop (getHeight() / 3).removeFromTop (24),
                    juce::Justification::centred);
    }

    // the curve
    constexpr int n = OffsetProcessor::curveSize;
    const int i0 = juce::jmax (0, (int) std::floor (v0 * (n - 1)) - 1);
    const int i1 = juce::jmin (n - 1, (int) std::ceil (v1 * (n - 1)) + 1);
    juce::Path p;
    for (int i = i0; i <= i1; ++i)
    {
        const juce::Point<float> pt (xOf ((double) i / (n - 1)), yOf (curve[(size_t) i] * range));
        if (i == i0) p.startNewSubPath (pt); else p.lineTo (pt);
    }
    g.setColour (juce::Colours::white);
    g.strokePath (p, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour (dim);
    g.setFont (font (11.0f));
    g.drawText ("+" + juce::String (range, 2), 6, 18, 60, 14, juce::Justification::left);
    g.drawText (juce::String::fromUTF8 ("\xe2\x88\x92") + juce::String (range, 2), 6, (int) H - 18, 60, 14, juce::Justification::left);

    const float pos = proc.curvePos.load();
    if (pos >= 0.0f)
    {
        g.setColour (juce::Colours::white);
        g.fillRect (xOf (pos) - 0.5f, 0.0f, 1.0f, H);
    }

    if (hoverX >= 0.0f)
    {
        g.setColour (juce::Colours::white.withAlpha (0.15f));
        g.drawVerticalLine ((int) hoverX, 0.0f, H);
        const int i = juce::roundToInt (juce::jlimit (0.0, 1.0, fOf (hoverX)) * (n - 1));
        g.setColour (mute);
        g.drawText (juce::String (fOf (hoverX) * lenMs, 1) + " ms  " + juce::String (curve[(size_t) i] * range, 3),
                    (int) W - 168, (int) H - 20, 160, 14, juce::Justification::right);
    }

    g.restoreState();
    g.setColour (line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 10.0f, 1.0f);
}

// ============================================================== drag out

void DragOutHandle::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (isMouseOver() ? keyHot : key);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (r, 7.0f, 1.0f);
    g.setColour (ink);
    g.setFont (font (14.0f));
    g.drawText ("Drag WAV out", getLocalBounds(), juce::Justification::centred);
}

void DragOutHandle::mouseDrag (const juce::MouseEvent& e)
{
    if (started || e.getDistanceFromDragStart() < 5)
        return;
    started = true;

    if (! proc.hasSample())
    {
        if (onStatus) onStatus ("Load an 808 first.");
        return;
    }
    const auto file = proc.exportWav (proc.defaultExportFile());
    if (! file.existsAsFile())
    {
        if (onStatus) onStatus ("Could not write the WAV.");
        return;
    }
    if (onStatus) onStatus ("Drop it on a track. Also saved to " + file.getFullPathName());
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}

// ============================================================== editor

OffsetEditor::OffsetEditor (OffsetProcessor& p)
    : AudioProcessorEditor (&p), proc (p), display (p), dragOut (p)
{
    setLookAndFeel (&lnf);

    addAndMakeVisible (display);
    addAndMakeVisible (dragOut);
    dragOut.onStatus = [this] (const juce::String& s) { setStatus (s); };
    display.onViewChanged = [this] { updateToolButtons(); };

    for (auto* b : { &loadButton, &drawButton, &lineButton, &eraseButton, &undoButton, &clearButton,
                     &transientButton, &fullButton, &previewButton, &exportButton })
        addAndMakeVisible (*b);

    for (auto* b : { &previewButton, &exportButton })
    {
        b->getProperties().set ("primary", true);
        b->setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    }

    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Load an 808", juce::File(), "*.wav;*.aif;*.aiff;*.mp3;*.flac;*.ogg;*.m4a;*.caf");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile()) loadFile (f);
                              });
    };
    auto pick = [this] (CurveDisplay::Tool t, juce::TextButton& chosen)
    {
        display.setTool (t);
        for (auto* b : { &drawButton, &lineButton, &eraseButton })
            b->setToggleState (b == &chosen, juce::dontSendNotification);
    };
    drawButton.onClick  = [this, pick] { pick (CurveDisplay::Tool::draw,  drawButton); };
    lineButton.onClick  = [this, pick] { pick (CurveDisplay::Tool::line,  lineButton); };
    eraseButton.onClick = [this, pick] { pick (CurveDisplay::Tool::erase, eraseButton); };
    drawButton.setToggleState (true, juce::dontSendNotification);
    undoButton.onClick  = [this] { display.undo(); };
    clearButton.onClick = [this] { display.clear(); };
    transientButton.onClick = [this] { display.viewTransient(); };
    fullButton.onClick      = [this] { display.viewFull(); };

    previewButton.onClick = [this]
    {
        if (! proc.hasSample()) { setStatus ("Load an 808 first."); return; }
        if (proc.previewing.load()) proc.stopPreview(); else proc.startPreview();
    };
    exportButton.onClick = [this]
    {
        if (! proc.hasSample()) { setStatus ("Load an 808 first."); return; }
        const auto f = proc.exportWav (proc.defaultExportFile());
        if (f.existsAsFile())
        {
            setStatus ("Saved " + f.getFullPathName());
            f.revealToUser();
        }
        else setStatus ("Could not write the WAV.");
    };

    const char* ids[]   = { "range", "glide", "drive", "output", "length", "threshold" };
    const char* names[] = { "Range", "Glide", "Drive", "Output", "Length", "Trigger" };
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k.slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, ids[i], k.slider);
        if (auto* param = proc.apvts.getParameter (ids[i]))
            k.slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));

        k.name.setText (names[i], juce::dontSendNotification);
        k.name.setColour (juce::Label::textColourId, mute);
        k.name.setFont (font (12.0f));
        k.name.setJustificationType (juce::Justification::centred);
        k.value.setFont (font (12.0f, true));
        k.value.setJustificationType (juce::Justification::centred);

        const std::string id = ids[i];
        auto refresh = [this, i, id]
        {
            const double v = knobs[i].slider.getValue();
            juce::String s;
            if (id == "range")       s = juce::String::fromUTF8 ("\xc2\xb1") + juce::String (v, 2);
            else if (id == "glide")  s = juce::String (v, 1) + " ms";
            else if (id == "length") s = juce::String ((int) std::round (v)) + " ms";
            else                     s = (v > 0.0 && id == "output" ? "+" : "") + juce::String (v, 1) + " dB";
            knobs[i].value.setText (s, juce::dontSendNotification);
            display.markDirty();
        };
        k.slider.onValueChange = refresh;
        refresh();

        addAndMakeVisible (k.slider);
        addAndMakeVisible (k.name);
        addAndMakeVisible (k.value);
    }

    for (auto* l : { &fileLabel, &peakLabel, &statusLabel, &hintLabel })
    {
        addAndMakeVisible (*l);
        l->setColour (juce::Label::textColourId, mute);
        l->setFont (font (13.0f));
    }
    hintLabel.setColour (juce::Label::textColourId, dim);
    hintLabel.setFont (font (12.0f));
    hintLabel.setText (juce::String::fromUTF8 ("Drag to draw  \xc2\xb7  Alt or right-drag erases  \xc2\xb7  scroll to zoom  \xc2\xb7  "
                                               "on a track, the curve restarts on every hit louder than Trigger"),
                       juce::dontSendNotification);

    updateToolButtons();
    updateFileLabel();

    setResizable (true, true);
    setResizeLimits (720, 500, 1800, 1200);
    setSize (920, 620);
    startTimerHz (30);
}

OffsetEditor::~OffsetEditor()
{
    stopTimer();
    for (auto& k : knobs) k.attachment.reset();
    setLookAndFeel (nullptr);
}

void OffsetEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);
    g.setFont (font (20.0f, true));
    g.setColour (ink);
    g.drawText ("OFFSET", 16, 16, 80, 36, juce::Justification::centredLeft);
    g.setColour (mute);
    g.drawText ("/808", 94, 16, 60, 36, juce::Justification::centredLeft);
}

void OffsetEditor::paintOverChildren (juce::Graphics& g)
{
    if (! dropHover) return;
    const auto r = display.getBounds().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.85f));
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (juce::Colours::white);
    g.drawRoundedRectangle (r.reduced (1.0f), 10.0f, 1.5f);
    g.setFont (font (22.0f, true));
    g.drawText ("Drop your 808", r, juce::Justification::centred);
}

void OffsetEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto top = area.removeFromTop (36);
    top.removeFromLeft (148);
    loadButton.setBounds (top.removeFromLeft (92));
    top.removeFromLeft (10);

    auto right = top.removeFromRight (juce::jmin (top.getWidth(), 500));
    fullButton.setBounds (right.removeFromRight (56));
    transientButton.setBounds (right.removeFromRight (86));
    right.removeFromRight (12);
    clearButton.setBounds (right.removeFromRight (62));
    right.removeFromRight (6);
    undoButton.setBounds (right.removeFromRight (62));
    right.removeFromRight (12);
    eraseButton.setBounds (right.removeFromRight (64));
    lineButton.setBounds (right.removeFromRight (56));
    drawButton.setBounds (right.removeFromRight (60));
    fileLabel.setBounds (top);

    area.removeFromTop (12);
    hintLabel.setBounds (area.removeFromBottom (18));
    statusLabel.setBounds (area.removeFromBottom (22));
    auto bottom = area.removeFromBottom (40);
    area.removeFromBottom (12);

    previewButton.setBounds (bottom.removeFromLeft (104));
    bottom.removeFromLeft (12);
    peakLabel.setBounds (bottom.removeFromLeft (150));
    dragOut.setBounds (bottom.removeFromRight (124));
    bottom.removeFromRight (10);
    exportButton.setBounds (bottom.removeFromRight (112));

    auto knobRow = area.removeFromBottom (112);
    area.removeFromBottom (12);
    const int kw = 96, total = kw * (int) knobs.size();
    knobRow = knobRow.withSizeKeepingCentre (juce::jmin (total, knobRow.getWidth()), knobRow.getHeight());
    const int each = knobRow.getWidth() / (int) knobs.size();
    for (auto& k : knobs)
    {
        auto c = knobRow.removeFromLeft (each);
        k.name.setBounds (c.removeFromBottom (16));
        k.value.setBounds (c.removeFromBottom (18));
        k.slider.setBounds (c.withSizeKeepingCentre (juce::jmin (70, c.getWidth()), juce::jmin (70, c.getHeight())));
    }

    display.setBounds (area);
}

bool OffsetEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (isAudioFile (f)) return true;
    return false;
}

void OffsetEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    repaint();
    for (auto& f : files)
        if (isAudioFile (f)) { loadFile (juce::File (f)); return; }
}

void OffsetEditor::loadFile (const juce::File& f)
{
    if (proc.loadSample (f, true))
        setStatus ("Loaded " + f.getFileName() + ". Draw the offset, then Export WAV or drag it out.");
    else
        setStatus ("Could not read " + f.getFileName() + ". Try a WAV, AIFF or MP3.");
    updateFileLabel();
    display.markDirty();
}

void OffsetEditor::setStatus (const juce::String& s)
{
    statusLabel.setText (s, juce::dontSendNotification);
}

void OffsetEditor::updateToolButtons()
{
    fullButton.setToggleState (display.isFullView(), juce::dontSendNotification);
    transientButton.setToggleState (! display.isFullView(), juce::dontSendNotification);
}

void OffsetEditor::updateFileLabel()
{
    if (proc.hasSample())
        fileLabel.setText (proc.getSampleFile().getFileName() + juce::String::fromUTF8 ("  \xc2\xb7  ")
                           + juce::String (proc.getSample().getNumSamples() / proc.getSampleRateOfFile(), 2) + " s",
                           juce::dontSendNotification);
    else
        fileLabel.setText ("no 808 loaded", juce::dontSendNotification);
}

void OffsetEditor::timerCallback()
{
    display.tick();

    if (proc.sampleVersion.load() != seenSampleVersion)
    {
        seenSampleVersion = proc.sampleVersion.load();
        updateFileLabel();
    }

    previewButton.setButtonText (proc.previewing.load() ? "Stop" : "Preview");

    const float pk = proc.peakOut.load();
    const float db = juce::Decibels::gainToDecibels (pk, -100.0f);
    peakLabel.setText (pk > 0.00001f ? "Peak " + juce::String (db, 1) + " dB" : "Peak  -", juce::dontSendNotification);
    peakLabel.setColour (juce::Label::textColourId, db > 0.0f ? juce::Colour (0xffff4d4d) : mute);
    proc.peakOut.store (pk * 0.92f);
}
