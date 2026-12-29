#include "PluginEditor.h"

namespace
{
    const juce::Colour background (0xff16181d), panel (0xff22252d), accent (0xffff8a3d), dim (0xff8b909c);

    void drawBars (juce::Graphics& g, juce::Rectangle<int> area, const float* values, int count, juce::Colour colour)
    {
        g.setColour (colour);
        const float mid = (float) area.getCentreY(), half = (float) area.getHeight() * 0.48f;

        for (int x = 0; x < area.getWidth(); ++x)
        {
            const float v = juce::jmin (1.0f, values[x * count / area.getWidth()]);
            g.fillRect ((float) (area.getX() + x), mid - v * half, 1.0f, juce::jmax (1.0f, 2.0f * v * half));
        }
    }
}

void ClipView::setClip (ClipPtr newClip)
{
    if (newClip == clip)
        return;

    clip = std::move (newClip);
    selStart = 0.0;
    selEnd = 1.0;
    rebuild();
}

void ClipView::rebuild()
{
    columns.assign ((size_t) juce::jmax (1, getWidth()), 0.0f);

    if (clip != nullptr)
    {
        const int length = clip->audio.getNumSamples();
        const int width = (int) columns.size();

        for (int x = 0; x < width; ++x)
        {
            const int first = (int) ((juce::int64) x * length / width);
            const int last = (int) ((juce::int64) (x + 1) * length / width);
            columns[(size_t) x] = clip->audio.getMagnitude (first, juce::jmax (1, juce::jmin (last, length) - first));
        }
    }

    repaint();
}

void ClipView::paint (juce::Graphics& g)
{
    g.fillAll (panel);

    if (clip == nullptr)
    {
        g.setColour (dim);
        g.drawText ("Capture something to see it here", getLocalBounds(), juce::Justification::centred);
        return;
    }

    const auto selection = getLocalBounds().withLeft (juce::roundToInt (selStart * getWidth()))
                                           .withRight (juce::roundToInt (selEnd * getWidth()));
    g.setColour (accent.withAlpha (0.18f));
    g.fillRect (selection);
    drawBars (g, getLocalBounds(), columns.data(), (int) columns.size(), accent);

    if (playhead >= 0.0)
    {
        g.setColour (juce::Colours::white);
        g.fillRect ((float) (playhead * getWidth()), 0.0f, 2.0f, (float) getHeight());
    }

    g.setColour (juce::Colours::white);
    g.drawText (juce::String ((selEnd - selStart) * clip->seconds(), 2) + " s selected",
                getLocalBounds().reduced (6), juce::Justification::topRight);
}

void ClipView::mouseDown (const juce::MouseEvent& e)
{
    anchor = proportion (e.x);
}

void ClipView::mouseDrag (const juce::MouseEvent& e)
{
    const double here = proportion (e.x);

    if (std::abs (here - anchor) * getWidth() > 3.0)
    {
        selStart = juce::jmin (anchor, here);
        selEnd = juce::jmax (anchor, here);
        repaint();
    }
}

void DragOut::paint (juce::Graphics& g)
{
    g.setColour (panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    g.setColour (accent);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 4.0f, 1.0f);
    g.drawText ("Drag to DAW", getLocalBounds(), juce::Justification::centred);
}

void DragOut::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 6 || createFile == nullptr)
        return;

    dragging = true;
    const auto file = createFile();

    if (file.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}

RollingSamplerEditor::RollingSamplerEditor (RollingSamplerProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    for (auto* c : std::initializer_list<juce::Component*> { &captureButton, &autoButton, &list, &view, &playButton,
                                                             &stopButton, &keepButton, &deleteButton, &saveButton,
                                                             &dragOut, &status })
        addAndMakeVisible (c);

    captureButton.setColour (juce::TextButton::buttonColourId, accent);
    captureButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    list.setColour (juce::ListBox::backgroundColourId, panel);
    list.setRowHeight (26);
    status.setColour (juce::Label::textColourId, dim);
    status.setText ("MIDI: C5 to G5 (FL names) play clips 1-8, B4 captures", juce::dontSendNotification);

    captureButton.onClick = [this]
    {
        if (processor.capture()) { refresh(); list.selectRow (0); }
        else status.setText ("Nothing to capture yet. Is audio reaching the plugin?", juce::dontSendNotification);
    };
    autoButton.onClick = [this] { processor.setAutoCapture (autoButton.getToggleState()); };
    playButton.onClick = [this] { playSelection(); };
    stopButton.onClick = [this] { processor.stop(); };
    keepButton.onClick = [this]
    {
        if (auto c = selected()) { c->keep = ! c->keep.load(); list.repaint(); }
    };
    deleteButton.onClick = [this]
    {
        if (auto c = selected()) { processor.removeClip (c); refresh(); }
    };
    saveButton.onClick = [this]
    {
        if (auto c = selected())
        {
            const auto file = processor.exportClip (*c, view.start(), view.end());
            status.setText (file.existsAsFile() ? "Saved " + file.getFullPathName() : "Couldn't save the file",
                            juce::dontSendNotification);
        }
    };
    dragOut.createFile = [this]
    {
        auto c = selected();
        return c != nullptr ? processor.exportClip (*c, view.start(), view.end()) : juce::File();
    };

    setSize (720, 420);
    refresh();
    if (! clips.empty())
        list.selectRow (0);
    startTimerHz (30);
}

void RollingSamplerEditor::resized()
{
    auto area = getLocalBounds().reduced (12);

    auto top = area.removeFromTop (34);
    captureButton.setBounds (top.removeFromLeft (200));
    top.removeFromLeft (12);
    autoButton.setBounds (top.removeFromLeft (220));

    area.removeFromTop (10);
    liveArea = area.removeFromTop (80);
    area.removeFromTop (10);
    status.setBounds (area.removeFromBottom (24));

    list.setBounds (area.removeFromLeft (200));
    area.removeFromLeft (10);

    auto buttons = area.removeFromBottom (32);
    for (auto* b : { &playButton, &stopButton, &keepButton, &deleteButton, &saveButton })
    {
        b->setBounds (buttons.removeFromLeft (70));
        buttons.removeFromLeft (6);
    }
    dragOut.setBounds (buttons);

    area.removeFromBottom (8);
    view.setBounds (area);
}

void RollingSamplerEditor::paint (juce::Graphics& g)
{
    g.fillAll (background);
    g.setColour (panel);
    g.fillRect (liveArea);
    drawBars (g, liveArea, live.data(), (int) live.size(), dim);
    g.setColour (juce::Colours::white);
    g.drawText ("LIVE: last 30 seconds", liveArea.reduced (6), juce::Justification::topLeft);
}

void RollingSamplerEditor::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected)
{
    if (row >= (int) clips.size())
        return;

    if (isSelected)
        g.fillAll (accent.withAlpha (0.3f));

    const auto& clip = *clips[(size_t) row];
    g.setColour (clip.keep ? accent : juce::Colours::white);
    g.drawText (juce::String (row + 1) + ".  " + clip.name + (clip.keep ? "  (kept)" : ""),
                8, 0, width - 16, height, juce::Justification::centredLeft);
}

ClipPtr RollingSamplerEditor::selected() const
{
    const int row = list.getSelectedRow();
    return row >= 0 && row < (int) clips.size() ? clips[(size_t) row] : nullptr;
}

void RollingSamplerEditor::selectedRowsChanged (int)
{
    shown = selected();
    view.setClip (shown);
}

void RollingSamplerEditor::playSelection()
{
    if (auto c = selected())
        processor.play (c, view.start(), view.end());
}

void RollingSamplerEditor::refresh()
{
    auto latest = processor.getClips();

    if (latest != clips)
    {
        clips = std::move (latest);
        list.updateContent();

        // Keep the same clip selected even though its row may have moved.
        const auto it = std::find (clips.begin(), clips.end(), shown);
        if (it != clips.end())
            list.selectRow ((int) (it - clips.begin()));
        else if (! clips.empty())
            list.selectRow (0);
        else
            list.deselectAllRows();

        selectedRowsChanged (0);
        list.repaint();
    }
}

void RollingSamplerEditor::timerCallback()
{
    refresh();
    autoButton.setToggleState (processor.getAutoCapture(), juce::dontSendNotification);
    view.setPlayhead (processor.getPlayingClip() == shown ? processor.getPlayPosition() : -1.0);
    processor.getLivePeaks (live);
    repaint (liveArea);
}
