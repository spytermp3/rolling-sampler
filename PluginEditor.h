#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

// Waveform of the selected clip. Drag across it to choose a region.
class ClipView : public juce::Component
{
public:
    void setClip (ClipPtr);
    void setPlayhead (double p)      { if (! juce::exactlyEqual (p, playhead)) { playhead = p; repaint(); } }
    double start() const             { return selStart; }
    double end() const               { return selEnd; }

    void paint (juce::Graphics&) override;
    void resized() override          { rebuild(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override  { selStart = 0.0; selEnd = 1.0; repaint(); }

private:
    void rebuild();
    double proportion (int x) const  { return juce::jlimit (0.0, 1.0, x / (double) juce::jmax (1, getWidth())); }

    ClipPtr clip;
    std::vector<float> columns;
    double selStart = 0.0, selEnd = 1.0, anchor = 0.0, playhead = -1.0;
};

// Drag from here into a DAW track or a folder.
class DragOut : public juce::Component
{
public:
    std::function<juce::File()> createFile;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override    { dragging = false; }
    void mouseDrag (const juce::MouseEvent&) override;

private:
    bool dragging = false;
};

class RollingSamplerEditor : public juce::AudioProcessorEditor,
                             public juce::DragAndDropContainer,
                             private juce::ListBoxModel,
                             private juce::Timer
{
public:
    explicit RollingSamplerEditor (RollingSamplerProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    int getNumRows() override        { return (int) clips.size(); }
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void selectedRowsChanged (int) override;
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override  { playSelection(); }
    void timerCallback() override;
    void refresh();
    void playSelection();
    ClipPtr selected() const;

    RollingSamplerProcessor& processor;
    std::vector<ClipPtr> clips;
    ClipPtr shown;
    std::array<float, RollingSamplerProcessor::numPeaks> live {};

    juce::TextButton captureButton { "CAPTURE LAST 30s" }, playButton { "Play" }, stopButton { "Stop" },
                     keepButton { "Keep" }, deleteButton { "Delete" }, saveButton { "Save WAV" };
    juce::ToggleButton autoButton { "Auto-capture every 30s" };
    juce::ListBox list { "clips", this };
    ClipView view;
    DragOut dragOut;
    juce::Label status;
    juce::Rectangle<int> liveArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RollingSamplerEditor)
};
