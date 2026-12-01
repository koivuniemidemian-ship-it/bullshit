#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include <functional>
#include <optional>

// Black, minimal look shared by every control.
class OffsetLookAndFeel : public juce::LookAndFeel_V4
{
public:
    OffsetLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&,
                               bool highlighted, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
};

// The waveform + curve display you draw on.
class CurveDisplay : public juce::Component
{
public:
    enum class Tool { draw, line, erase };

    explicit CurveDisplay (OffsetProcessor&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    void setTool (Tool t) { tool = t; }
    void undo();
    void clear();
    void viewFull();
    void viewTransient();
    bool isFullView() const { return v0 <= 0.0 && v1 >= 1.0; }

    void refreshFromProcessor();   // curve or sample changed outside the display
    void markDirty() { processedDirty = true; repaint(); }
    void tick();                   // called by the editor's timer

    std::function<void()> onViewChanged;

private:
    using Point = std::pair<int, float>;
    Point toCurve (juce::Point<float>, bool erasing) const;
    void segment (Point a, Point b);
    void push();
    void setView (double a, double b);
    float xOf (double f) const;
    double fOf (float x) const;
    float yOf (float v) const;
    void rebuildProcessed();
    void drawWave (juce::Graphics&, const juce::AudioBuffer<float>&, juce::Colour) const;

    OffsetProcessor& proc;
    std::vector<float> curve;
    std::vector<std::vector<float>> undoStack;
    Tool tool = Tool::draw;
    bool erasing = false;
    std::optional<Point> last, lineStart;
    std::vector<float> lineBase;
    double v0 = 0.0, v1 = 1.0;
    float hoverX = -1.0f;

    juce::AudioBuffer<float> processed;
    bool processedDirty = true;
    int seenSampleVersion = -1, seenCurveVersion = -1;
    float lastPos = -2.0f;
};

// The "drag out" handle: drag it into your DAW to drop the processed 808.
class DragOutHandle : public juce::Component
{
public:
    explicit DragOutHandle (OffsetProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { started = false; }
    std::function<void (const juce::String&)> onStatus;

private:
    OffsetProcessor& proc;
    bool started = false;
};

class OffsetEditor : public juce::AudioProcessorEditor,
                     public juce::FileDragAndDropTarget,
                     private juce::Timer
{
public:
    explicit OffsetEditor (OffsetProcessor&);
    ~OffsetEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void timerCallback() override;
    void loadFile (const juce::File&);
    void setStatus (const juce::String&);
    void updateToolButtons();
    void updateFileLabel();

    struct Knob
    {
        juce::Slider slider;
        juce::Label name, value;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    OffsetProcessor& proc;
    OffsetLookAndFeel lnf;
    CurveDisplay display;
    DragOutHandle dragOut;

    juce::TextButton loadButton { "Load 808" }, drawButton { "Draw" }, lineButton { "Line" }, eraseButton { "Erase" },
                     undoButton { "Undo" }, clearButton { "Clear" }, transientButton { "Transient" }, fullButton { "Full" },
                     previewButton { "Preview" }, exportButton { "Export WAV" };
    juce::Label fileLabel, peakLabel, statusLabel, hintLabel;
    std::array<Knob, 6> knobs;
    std::unique_ptr<juce::FileChooser> chooser;
    bool dropHover = false;
    int seenSampleVersion = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OffsetEditor)
};
