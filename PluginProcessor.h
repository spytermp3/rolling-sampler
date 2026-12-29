#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "RollingBuffer.h"

// A captured piece of audio. The audio data never changes after creation.
struct Clip
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
    juce::String name;
    std::atomic<bool> keep { false };   // kept clips are never pushed out
    juce::MemoryBlock flac;             // cached encoding for project saves

    double seconds() const { return audio.getNumSamples() / sampleRate; }
};

using ClipPtr = std::shared_ptr<Clip>;

class RollingSamplerProcessor : public juce::AudioProcessor,
                                private juce::Timer
{
public:
    static constexpr int clipSeconds = 30;
    static constexpr int maxClips = 8;
    static constexpr int firstPlayNote = 60;   // notes 60..67 play clips 1..8
    static constexpr int captureNote = 59;
    static constexpr int numPeaks = 600;       // live display resolution

    RollingSamplerProcessor();
    ~RollingSamplerProcessor() override;

    void prepareToPlay (double sampleRate, int blockSize) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                      { return true; }
    const juce::String getName() const override          { return "Rolling Sampler"; }
    bool acceptsMidi() const override                    { return true; }
    bool producesMidi() const override                   { return false; }
    double getTailLengthSeconds() const override         { return 0.0; }
    int getNumPrograms() override                        { return 1; }
    int getCurrentProgram() override                     { return 0; }
    void setCurrentProgram (int) override                {}
    const juce::String getProgramName (int) override     { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // All of these may be called from the UI thread.
    bool capture();                                  // grab the last 30 s (or whatever exists)
    void setAutoCapture (bool);
    bool getAutoCapture() const                      { return autoCapture->get(); }
    std::vector<ClipPtr> getClips() const;           // newest first
    void removeClip (const ClipPtr&);
    void play (const ClipPtr&, double startProportion = 0.0, double endProportion = 1.0);
    void stop()                                      { play (nullptr); }
    ClipPtr getPlayingClip() const;
    double getPlayPosition() const                   { return playProportion.load(); }
    juce::File exportClip (const Clip&, double startProportion, double endProportion) const;
    void getLivePeaks (std::array<float, numPeaks>&) const; // oldest first
    void service();                                  // handles auto/MIDI capture

private:
    struct Voice
    {
        ClipPtr clip;
        double position = 0.0, end = 0.0;
    };

    void timerCallback() override                    { service(); }
    void record (const juce::AudioBuffer<float>&);
    void startVoice (ClipPtr, double start, double end);
    void render (juce::AudioBuffer<float>&, int from, int to);
    bool captureRange (int64_t start, int num);
    void addClip (ClipPtr);

    RollingBuffer rolling;
    juce::CriticalSection captureLock;   // rolling buffer resize vs. capture
    double currentRate = 0.0;
    int64_t autoMark = 0;
    int captureCount = 0;

    juce::SpinLock clipLock;             // guards clips, retired and voice
    std::vector<ClipPtr> clips, retired;
    Voice voice;

    std::atomic<double> playProportion { -1.0 };
    std::atomic<int64_t> midiCaptureAt { -1 };

    std::array<std::atomic<float>, numPeaks> peaks {};
    std::atomic<int> peakIndex { 0 };
    float runningPeak = 0.0f;
    int peakCount = 0, samplesPerPeak = 1;

    juce::AudioParameterBool* autoCapture = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RollingSamplerProcessor)
};
