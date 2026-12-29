#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    // FLAC is used to keep captured clips inside the DAW project at a sensible size.
    juce::MemoryBlock encode (const juce::AudioBuffer<float>& audio, double rate, juce::AudioFormat& format)
    {
        juce::MemoryBlock block;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (block, false);
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                          .withSampleRate (rate)
                                                          .withNumChannels (audio.getNumChannels())
                                                          .withBitsPerSample (24));
        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            return {};

        writer.reset(); // flushes
        return block;
    }
}

RollingSamplerProcessor::RollingSamplerProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (autoCapture = new juce::AudioParameterBool ({ "auto", 1 }, "Auto capture", false));
    startTimerHz (20);
}

RollingSamplerProcessor::~RollingSamplerProcessor()
{
    stopTimer();
}

bool RollingSamplerProcessor::isBusesLayoutSupported (const BusesLayout& layout) const
{
    const auto out = layout.getMainOutputChannelSet();
    return out == layout.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void RollingSamplerProcessor::prepareToPlay (double sampleRate, int)
{
    const juce::ScopedLock sl (captureLock);

    if (juce::approximatelyEqual (sampleRate, currentRate))
        return; // keep the history across transport restarts

    currentRate = sampleRate;
    rolling.resize (juce::roundToInt (sampleRate * clipSeconds), juce::roundToInt (sampleRate * 5.0));
    samplesPerPeak = juce::jmax (1, rolling.capacity() / numPeaks);
    autoMark = 0;
    midiCaptureAt = -1;
    runningPeak = 0.0f;
    peakCount = 0;
    peakIndex = 0;
    for (auto& p : peaks)
        p = 0.0f;
}

void RollingSamplerProcessor::record (const juce::AudioBuffer<float>& buffer)
{
    if (getTotalNumInputChannels() == 0 || buffer.getNumChannels() == 0)
        return;

    const auto* left = buffer.getReadPointer (0);
    const auto* right = buffer.getReadPointer (getTotalNumInputChannels() > 1 ? 1 : 0);
    rolling.write (left, right, buffer.getNumSamples());

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        runningPeak = juce::jmax (runningPeak, std::abs (left[i]), std::abs (right[i]));

        if (++peakCount >= samplesPerPeak)
        {
            const int index = peakIndex.load();
            peaks[(size_t) index] = runningPeak;
            peakIndex = (index + 1) % numPeaks;
            runningPeak = 0.0f;
            peakCount = 0;
        }
    }
}

void RollingSamplerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const auto blockStart = rolling.written();
    record (buffer); // record the input only, before playback is mixed in

    const juce::SpinLock::ScopedTryLockType lock (clipLock);
    int rendered = 0;

    for (const auto metadata : midi)
    {
        const auto message = metadata.getMessage();
        if (! message.isNoteOn())
            continue;

        const int note = message.getNoteNumber();
        const int at = juce::jlimit (0, buffer.getNumSamples(), metadata.samplePosition);

        if (note == captureNote)
            midiCaptureAt = blockStart + at;

        const int slot = note - firstPlayNote;
        if (lock.isLocked() && slot >= 0 && slot < (int) clips.size())
        {
            render (buffer, rendered, at);
            rendered = at;
            startVoice (clips[(size_t) slot], 0.0, 1.0);
        }
    }

    if (lock.isLocked())
        render (buffer, rendered, buffer.getNumSamples());
}

void RollingSamplerProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    record (buffer); // keep listening while bypassed
}

// Caller holds clipLock. Every clip a voice can hold is also owned by `clips`
// or `retired`, so dropping the reference here never frees memory.
void RollingSamplerProcessor::startVoice (ClipPtr clip, double start, double end)
{
    voice.clip = std::move (clip);

    if (voice.clip != nullptr)
    {
        const int length = voice.clip->audio.getNumSamples();
        voice.position = start * length;
        voice.end = end * length;
    }

    playProportion = voice.clip != nullptr ? start : -1.0;
}

void RollingSamplerProcessor::render (juce::AudioBuffer<float>& buffer, int from, int to)
{
    if (voice.clip == nullptr || to <= from)
        return;

    const auto& audio = voice.clip->audio;
    const int length = audio.getNumSamples();
    const double step = voice.clip->sampleRate / getSampleRate();

    for (int i = from; i < to; ++i)
    {
        if (voice.position >= voice.end)
        {
            voice.clip = nullptr;
            playProportion = -1.0;
            return;
        }

        const int index = (int) voice.position;
        const int next = juce::jmin (index + 1, length - 1);
        const float frac = (float) (voice.position - index);

        // 64-sample fade in/out to avoid clicks at trim points
        const float fade = (float) juce::jlimit (0.0, 1.0, (voice.end - voice.position) / 64.0);

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const auto* src = audio.getReadPointer (juce::jmin (ch, audio.getNumChannels() - 1));
            buffer.addSample (ch, i, fade * (src[index] + frac * (src[next] - src[index])));
        }

        voice.position += step;
    }

    playProportion = voice.position / length;
}

bool RollingSamplerProcessor::capture()
{
    const juce::ScopedLock sl (captureLock);
    const auto end = rolling.written();
    const int num = (int) juce::jmin ((int64_t) rolling.capacity(), end);
    return captureRange (end - num, num);
}

// Caller holds captureLock.
bool RollingSamplerProcessor::captureRange (int64_t start, int num)
{
    if (num < currentRate * 0.1) // ignore accidental near-empty captures
        return false;

    auto clip = std::make_shared<Clip>();
    clip->audio.setSize (2, num);
    clip->sampleRate = currentRate;

    if (! rolling.read (start, num, clip->audio.getWritePointer (0), clip->audio.getWritePointer (1)))
        return false;

    clip->name = juce::Time::getCurrentTime().formatted ("%H-%M-%S") + " #" + juce::String (++captureCount);
    addClip (std::move (clip));
    return true;
}

void RollingSamplerProcessor::addClip (ClipPtr clip)
{
    const juce::SpinLock::ScopedLockType lock (clipLock);
    clips.insert (clips.begin(), std::move (clip));

    while ((int) clips.size() > maxClips)
    {
        // Drop the oldest clip that isn't kept. If all older ones are kept,
        // the oldest kept one has to go.
        auto victim = clips.end() - 1;
        for (auto it = clips.end() - 1; it != clips.begin(); --it)
            if (! (*it)->keep) { victim = it; break; }

        retired.push_back (*victim);
        clips.erase (victim);
    }
}

void RollingSamplerProcessor::setAutoCapture (bool shouldCapture)
{
    autoCapture->beginChangeGesture();
    *autoCapture = shouldCapture;
    autoCapture->endChangeGesture();
}

void RollingSamplerProcessor::service()
{
    {
        const juce::ScopedLock sl (captureLock);
        const auto now = rolling.written();
        const int length = rolling.capacity();

        const auto requested = midiCaptureAt.exchange (-1);
        if (requested > 0)
        {
            const int num = (int) juce::jmin ((int64_t) length, requested);
            captureRange (requested - num, num);
        }

        if (! autoCapture->get())
        {
            autoMark = now; // auto mode starts counting from when it's enabled
        }
        else if (length > 0 && now - autoMark >= length)
        {
            if (! captureRange (autoMark, length))
                captureRange (now - length, length); // fell behind (offline render)

            autoMark += length;
            if (now - autoMark >= length)
                autoMark = now;
        }
    }

    // Free removed clips here, never on the audio thread.
    std::vector<ClipPtr> dead;
    const juce::SpinLock::ScopedLockType lock (clipLock);
    for (auto it = retired.begin(); it != retired.end();)
    {
        if (*it != voice.clip) { dead.push_back (*it); it = retired.erase (it); }
        else ++it;
    }
}

std::vector<ClipPtr> RollingSamplerProcessor::getClips() const
{
    const juce::SpinLock::ScopedLockType lock (clipLock);
    return clips;
}

void RollingSamplerProcessor::removeClip (const ClipPtr& clip)
{
    const juce::SpinLock::ScopedLockType lock (clipLock);
    const auto it = std::find (clips.begin(), clips.end(), clip);
    if (it == clips.end())
        return;

    if (voice.clip == clip)
        startVoice (nullptr, 0.0, 0.0);

    retired.push_back (*it);
    clips.erase (it);
}

void RollingSamplerProcessor::play (const ClipPtr& clip, double start, double end)
{
    const juce::SpinLock::ScopedLockType lock (clipLock);
    startVoice (clip, start, end);
}

ClipPtr RollingSamplerProcessor::getPlayingClip() const
{
    const juce::SpinLock::ScopedLockType lock (clipLock);
    return voice.clip;
}

void RollingSamplerProcessor::getLivePeaks (std::array<float, numPeaks>& dest) const
{
    const int first = peakIndex.load();
    for (int i = 0; i < numPeaks; ++i)
        dest[(size_t) i] = peaks[(size_t) ((first + i) % numPeaks)].load();
}

juce::File RollingSamplerProcessor::exportClip (const Clip& clip, double start, double end) const
{
    // A permanent folder, because DAWs often reference a dropped file in place.
    const auto folder = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                            .getChildFile ("Rolling Sampler");
    if (folder.createDirectory().failed())
        return {};

    const int length = clip.audio.getNumSamples();
    const int first = juce::jlimit (0, length, juce::roundToInt (start * length));
    const int num = juce::jlimit (0, length - first, juce::roundToInt ((end - start) * length));
    if (num <= 0)
        return {};

    juce::AudioBuffer<float> part (clip.audio.getNumChannels(), num);
    for (int ch = 0; ch < part.getNumChannels(); ++ch)
        part.copyFrom (ch, 0, clip.audio, ch, first, num);

    juce::WavAudioFormat wav;
    const auto data = encode (part, clip.sampleRate, wav);
    const auto file = folder.getNonexistentChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d ")
                                                          + clip.name, ".wav", false);

    return data.getSize() > 0 && file.replaceWithData (data.getData(), data.getSize()) ? file : juce::File();
}

void RollingSamplerProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    juce::ValueTree state ("RollingSampler");
    state.setProperty ("auto", autoCapture->get(), nullptr);

    juce::FlacAudioFormat flac;
    for (const auto& clip : getClips())
    {
        if (clip->flac.isEmpty())
            clip->flac = encode (clip->audio, clip->sampleRate, flac);

        juce::ValueTree child ("Clip");
        child.setProperty ("name", clip->name, nullptr);
        child.setProperty ("keep", clip->keep.load(), nullptr);
        child.setProperty ("audio", clip->flac, nullptr);
        state.appendChild (child, nullptr);
    }

    juce::MemoryOutputStream out (destination, false);
    state.writeToStream (out);
}

void RollingSamplerProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::ValueTree::readFromData (data, (size_t) size);
    if (! state.hasType ("RollingSampler"))
        return;

    *autoCapture = (bool) state["auto"];

    juce::FlacAudioFormat flac;
    std::vector<ClipPtr> loaded;

    for (const auto& child : state)
    {
        const auto* block = child["audio"].getBinaryData();
        if (block == nullptr || (int) loaded.size() >= maxClips)
            continue;

        std::unique_ptr<juce::AudioFormatReader> reader (
            flac.createReaderFor (new juce::MemoryInputStream (*block, false), true));

        if (reader == nullptr || reader->lengthInSamples <= 0
             || reader->lengthInSamples > (juce::int64) (reader->sampleRate * (clipSeconds + 1)))
            continue;

        auto clip = std::make_shared<Clip>();
        clip->audio.setSize (2, (int) reader->lengthInSamples);
        reader->read (&clip->audio, 0, clip->audio.getNumSamples(), 0, true, true);
        clip->sampleRate = reader->sampleRate;
        clip->name = child["name"].toString();
        clip->keep = (bool) child["keep"];
        clip->flac = *block;
        loaded.push_back (std::move (clip));
    }

    const juce::SpinLock::ScopedLockType lock (clipLock);
    startVoice (nullptr, 0.0, 0.0);
    retired.insert (retired.end(), clips.begin(), clips.end());
    clips = std::move (loaded);
}

juce::AudioProcessorEditor* RollingSamplerProcessor::createEditor()
{
    return new RollingSamplerEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RollingSamplerProcessor();
}
