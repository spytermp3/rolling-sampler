#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>

static int failures = 0;
#define CHECK(x) do { if (! (x)) { std::printf ("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (false)

constexpr double rate = 48000.0;
constexpr int block = 480;

// Feeds a signal whose value encodes its own position, so captures can be verified.
static float signalAt (juce::int64 i)  { return (float) (i % 100003) / 200006.0f; }

static void feed (RollingSamplerProcessor& p, juce::int64& pos, double seconds, bool serviceToo = false)
{
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;

    for (int n = 0; n < (int) (seconds * rate / block); ++n)
    {
        for (int i = 0; i < block; ++i, ++pos)
        {
            buffer.setSample (0, i, signalAt (pos));
            buffer.setSample (1, i, -signalAt (pos));
        }
        p.processBlock (buffer, midi);
        if (serviceToo)
            p.service();
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    RollingSamplerProcessor p;
    p.setPlayConfigDetails (2, 2, rate, block);
    p.prepareToPlay (rate, block);
    juce::int64 pos = 0;

    CHECK (! p.capture());                       // nothing recorded yet

    feed (p, pos, 5.0);
    CHECK (p.capture());                         // partial capture
    CHECK (p.getClips()[0]->audio.getNumSamples() == (int) (5 * rate));

    feed (p, pos, 70.0);                         // wrap the ring twice
    CHECK (p.capture());
    {
        const auto c = p.getClips()[0];
        const int n = (int) (30 * rate);
        CHECK (c->audio.getNumSamples() == n);
        int wrong = 0;
        for (int i = 0; i < n; ++i)
            wrong += ! juce::exactlyEqual (c->audio.getSample (0, i), signalAt (pos - n + i))
                  || ! juce::exactlyEqual (c->audio.getSample (1, i), -signalAt (pos - n + i));
        CHECK (wrong == 0);
    }

    // MIDI: note 59 captures, note 60 plays the newest clip
    {
        juce::AudioBuffer<float> buffer (2, block);
        buffer.clear();
        juce::MidiBuffer midi;
        const auto before = p.getClips().size();
        midi.addEvent (juce::MidiMessage::noteOn (1, 59, 1.0f), 0);
        p.processBlock (buffer, midi);
        p.service();
        CHECK (p.getClips().size() == before + 1);

        buffer.clear();
        midi.clear();
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 100);
        p.processBlock (buffer, midi);
        const auto c = p.getClips()[0];
        CHECK (juce::exactlyEqual (buffer.getSample (0, 99), 0.0f));
        CHECK (juce::exactlyEqual (buffer.getSample (0, 150), c->audio.getSample (0, 50)));
        CHECK (p.getPlayingClip() == c);
        p.removeClip (c);                        // delete while playing
        CHECK (p.getPlayingClip() == nullptr);
        p.service();
    }

    // Auto mode: consecutive, gap-free 30 s clips; kept clips survive; max 8
    auto kept = p.getClips().back();
    kept->keep = true;
    p.setAutoCapture (true);
    feed (p, pos, 301.0, true);
    {
        const auto clips = p.getClips();
        CHECK ((int) clips.size() == RollingSamplerProcessor::maxClips);
        CHECK (std::find (clips.begin(), clips.end(), kept) != clips.end());
        const auto& newer = clips[0]->audio;
        const auto& older = clips[1]->audio;
        const float last = older.getSample (0, older.getNumSamples() - 1);
        CHECK (std::abs (newer.getSample (0, 0) - last - 1.0f / 200006.0f) < 1.0e-6f);
    }
    p.setAutoCapture (false);

    // Project save and reload
    {
        juce::MemoryBlock state;
        p.getStateInformation (state);
        std::printf ("state size for %d clips: %.1f MB\n", (int) p.getClips().size(), state.getSize() / 1.0e6);
        RollingSamplerProcessor q;
        q.setStateInformation (state.getData(), (int) state.getSize());
        const auto a = p.getClips(), b = q.getClips();
        CHECK (a.size() == b.size());
        for (size_t i = 0; i < a.size() && i < b.size(); ++i)
        {
            CHECK (a[i]->name == b[i]->name && a[i]->keep == b[i]->keep);
            CHECK (a[i]->audio.getNumSamples() == b[i]->audio.getNumSamples());
            CHECK (std::abs (a[i]->audio.getSample (0, 1234) - b[i]->audio.getSample (0, 1234)) < 1.0e-6f);
        }
        q.setStateInformation ("junk", 4);
        CHECK (q.getClips().size() == b.size());
    }

    // Trimmed WAV export
    {
        const auto file = p.exportClip (*p.getClips()[0], 0.25, 0.5);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (file.createInputStream().release(), true));
        CHECK (r != nullptr && r->lengthInSamples == (juce::int64) (7.5 * rate));
        r.reset();
        file.deleteFile();
    }

    // Optional editor screenshot
    if (argc > 1)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
        for (int i = 0; i < 3000; ++i)            // fill the live view with varied audio
        {
            juce::AudioBuffer<float> buffer (2, block);
            juce::MidiBuffer midi;
            const float level = 0.1f + 0.7f * std::abs (std::sin (i * 0.021f) * std::sin (i * 0.0057f));
            for (int s = 0; s < block; ++s)
                for (int ch = 0; ch < 2; ++ch)
                    buffer.setSample (ch, s, level * std::sin (s * 0.13f));
            p.processBlock (buffer, midi);
        }
        p.capture();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds());
        juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
        out.deleteFile();
        juce::FileOutputStream stream (out);
        juce::PNGImageFormat().writeImageToStream (image, stream);
    }

    std::printf (failures == 0 ? "ALL TESTS PASSED\n" : "%d FAILURES\n", failures);
    return failures == 0 ? 0 : 1;
}
