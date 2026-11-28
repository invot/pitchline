#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int previewBlock = 256;
const juce::Identifier clipTag {"CLIP"};
const juce::Identifier noteTag {"NOTE"};

juce::ValueTree clipState(const pitchline::Clip& clip)
{
    juce::ValueTree tree(clipTag);
    tree.setProperty("path", juce::String::fromUTF8(clip.recording->path.c_str()), nullptr);
    for (const auto& note : clip.notes)
    {
        juce::ValueTree node(noteTag);
        node.setProperty("sourceStart", note.sourceStart, nullptr);
        node.setProperty("sourceEnd", note.sourceEnd, nullptr);
        node.setProperty("start", note.start, nullptr);
        node.setProperty("end", note.end, nullptr);
        node.setProperty("measured", double(note.measured), nullptr);
        node.setProperty("target", note.target, nullptr);
        node.setProperty("muted", note.muted, nullptr);
        tree.appendChild(node, nullptr);
    }
    return tree;
}

void restoreNotes(pitchline::Clip& clip, const juce::ValueTree& tree)
{
    if (!tree.isValid())
        return;
    auto original = std::move(clip.notes);
    for (const auto& node : tree)
        if (node.hasType(noteTag))
            clip.notes.push_back({double(node["sourceStart"]), double(node["sourceEnd"]), double(node["start"]),
                                  double(node["end"]), float(double(node["measured"])), int(node["target"]), bool(node["muted"])});
    if (!pitchline::validNotes(clip))
        clip.notes = std::move(original);
}

std::shared_ptr<pitchline::Recording> readRecording(const juce::File& file, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader)
    {
        error = "Couldn't open " + file.getFileName() + ". Choose WAV, AIFF, FLAC or Ogg Vorbis audio.";
        return {};
    }
    if (reader->lengthInSamples <= 0 || reader->sampleRate < 8000.0 || reader->sampleRate > 384000.0
        || reader->numChannels == 0 || reader->numChannels > 2)
    {
        error = "Choose non-empty mono or stereo audio at 8 to 384 kHz.";
        return {};
    }
    if (reader->lengthInSamples > 16000000 || double(reader->lengthInSamples) / reader->sampleRate > 180.0)
    {
        error = "Clips can be up to 3 minutes and 16 million samples per channel.";
        return {};
    }

    auto recording = std::make_shared<pitchline::Recording>();
    recording->channels = int(reader->numChannels);
    recording->rate = reader->sampleRate;
    recording->path = file.getFullPathName().toStdString();
    recording->name = file.getFileName().toStdString();
    const int length = int(reader->lengthInSamples);
    std::array<float*, 2> channels {};
    for (int i = 0; i < recording->channels; ++i)
    {
        auto& audio = recording->audio[size_t(i)];
        audio.resize(size_t(length));
        channels[size_t(i)] = audio.data();
    }
    if (!reader->read(channels.data(), recording->channels, 0, length))
    {
        error = "Couldn't decode the whole clip.";
        return {};
    }
    for (auto& channel : recording->audio)
        for (auto& sample : channel)
            if (!std::isfinite(sample))
                sample = 0.0f;
    pitchline::analyze(*recording);
    return recording;
}

bool writeWave(const juce::File& file, const pitchline::Clip& clip, const pitchline::Correction& correction)
{
    juce::ScopedNoDenormals noDenormals;
    juce::TemporaryFile temp(file);
    auto stream = temp.getFile().createOutputStream();
    if (!stream)
        return false;

    const auto& recording = *clip.recording;
    const int channels = recording.channels;
    const int samples = int(recording.audio[0].size());
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(stream.get(), recording.rate,
        unsigned(channels), 24, {}, 0));
    if (!writer)
        return false;
    stream.release();

    pitchline::ClipVoice voice;
    voice.prepare(recording.rate, channels);
    juce::AudioBuffer<float> audio(channels, 512);
    int written = 0;
    for (int processed = 0; written < samples;)
    {
        const int count = std::min(audio.getNumSamples(), samples + voice.latency() - processed);
        const int skip = std::clamp(voice.latency() - processed, 0, count);
        voice.render(clip, correction, audio.getArrayOfWritePointers(), count);
        if (count > skip && !writer->writeFromAudioSampleBuffer(audio, skip, count - skip))
            return false;
        written += count - skip;
        processed += count;
    }
    if (!writer->flush())
        return false;
    writer.reset();
    return temp.overwriteTargetFileWithTemporary();
}
}

PitchlineProcessor::PitchlineProcessor()
    : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                      .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      state(*this, nullptr, "PITCHLINE", parameters())
{
    for (int i = 0; i < pitchline::pointCount; ++i)
        points[size_t(i)] = state.getRawParameterValue(pointID(i));
}

PitchlineProcessor::~PitchlineProcessor()
{
    ++revision;
    jobs.removeAllJobs(true, -1);
    cancelPendingUpdate();
}

void PitchlineProcessor::handleAsyncUpdate()
{
    updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
}

juce::AudioProcessorValueTreeState::ParameterLayout PitchlineProcessor::parameters()
{
    juce::AudioProcessorValueTreeState::ParameterLayout result;
    const auto scalar = [&](const char* id, const char* name, float low, float high, float step, float initial, const char* unit)
    {
        result.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID {id, 1}, name,
            juce::NormalisableRange<float>(low, high, step), initial, juce::AudioParameterFloatAttributes().withLabel(unit)));
    };
    const auto choice = [&](const char* id, const char* name, juce::StringArray options, int initial = 0)
    {
        result.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID {id, 1}, name, std::move(options), initial));
    };
    const auto toggle = [&](const char* id, const char* name, bool initial)
    {
        result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID {id, 1}, name, initial));
    };

    scalar("pitch", "Pitch", -24.0f, 24.0f, 1.0f, 0.0f, "st");
    scalar("fine", "Fine tune", -100.0f, 100.0f, 1.0f, 0.0f, "ct");
    scalar("depth", "Curve depth", 0.0f, 100.0f, 0.1f, 100.0f, "%");
    scalar("smooth", "Curve smoothing", 0.0f, 100.0f, 0.1f, 5.0f, "ms");
    scalar("mix", "Shape mix", 0.0f, 100.0f, 0.1f, 100.0f, "%");
    scalar("gain", "Shape output", -24.0f, 12.0f, 0.1f, 0.0f, "dB");
    scalar("freeHz", "Free rate", 0.05f, 20.0f, 0.01f, 2.0f, "Hz");
    scalar("formant", "Shape formants", -12.0f, 12.0f, 0.1f, 0.0f, "st");
    scalar("grain", "Grain size", 8.0f, 70.0f, 0.1f, 30.0f, "ms");
    choice("mode", "Shape algorithm", {"Spectral", "Grain"});
    choice("timing", "Clock source", {"Host sync", "Free", "MIDI restart"});
    choice("cycle", "Cycle length", {"1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars"}, 2);
    choice("range", "Curve range", {juce::String::fromUTF8("±3 st"), juce::String::fromUTF8("±12 st"),
                                      juce::String::fromUTF8("±24 st")}, 1);
    toggle("oneShot", "One shot", false);
    toggle("shapeFormants", "Preserve shape formants", false);
    for (int i = 0; i < pitchline::pointCount; ++i)
        result.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID {pointID(i), 1},
            "Curve point " + juce::String(i + 1), -1.0f, 1.0f, 0.0f));

    scalar("center", "Clip centering", 0.0f, 100.0f, 1.0f, 80.0f, "%");
    scalar("variance", "Clip pitch variance", 0.0f, 200.0f, 1.0f, 75.0f, "%");
    scalar("edges", "Clip edge rounding", 0.0f, 150.0f, 0.1f, 28.0f, "ms");
    scalar("clipShift", "Clip transpose", -24.0f, 24.0f, 0.01f, 0.0f, "st");
    choice("clipMode", "Clip algorithm", {"Vocal tuning", "Polyphonic shift"});
    choice("key", "Clip key", {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"});
    choice("scale", "Clip scale", {"Chromatic", "Major", "Minor"});
    toggle("clipFormants", "Preserve vocal formants", true);
    return result;
}

float PitchlineProcessor::value(const juce::String& id) const { return state.getRawParameterValue(id)->load(); }
juce::String PitchlineProcessor::pointID(int index) { return "point" + juce::String(index); }

void PitchlineProcessor::setValue(const juce::String& id, float next)
{
    if (auto* parameter = state.getParameter(id))
    {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(next));
        parameter->endChangeGesture();
    }
}

pitchline::Curve PitchlineProcessor::curve() const
{
    pitchline::Curve result {};
    for (size_t i = 0; i < points.size(); ++i)
        result[i] = points[i]->load(std::memory_order_relaxed);
    return result;
}

void PitchlineProcessor::setPattern(int index)
{
    const auto shape = pitchline::pattern(index);
    for (int i = 0; i < pitchline::pointCount; ++i)
        setValue(pointID(i), shape[size_t(i)]);
}

pitchline::Correction PitchlineProcessor::correction() const
{
    return {value("center") * 0.01f, value("variance") * 0.01f, value("edges"), value("clipShift"),
            int(value("key")), pitchline::Scale(int(value("scale"))), value("clipMode") > 0.5f, value("clipFormants") > 0.5f};
}

bool PitchlineProcessor::isBusesLayoutSupported(const BusesLayout& layout) const
{
    const auto out = layout.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
            && out == layout.getMainInputChannelSet();
}

void PitchlineProcessor::prepareToPlay(double rate, int)
{
    sampleRate = rate;
    const int channels = getTotalNumOutputChannels();
    pitchEngine.prepare(rate, channels);
    clipVoice.prepare(rate, channels);
    setLatencySamples(pitchEngine.latency());
    wasPlaying = false;
    playing.store(false);
}

void PitchlineProcessor::releaseResources() { playing.store(false); }
void PitchlineProcessor::reset() { pitchEngine.reset(); clipVoice.start(playhead.load()); wasPlaying = false; }

void PitchlineProcessor::processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) { process(audio, midi, false); }
void PitchlineProcessor::processBlockBypassed(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) { process(audio, midi, true); }

void PitchlineProcessor::process(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;
    const bool shape = !bypassed && !clipView.load(std::memory_order_relaxed);
    constexpr std::array<float, 3> ranges {3.0f, 12.0f, 24.0f};
    pitchline::Settings settings;
    settings.curve = curve();
    settings.range = ranges[size_t(value("range"))];
    settings.mode = pitchline::Mode(int(value("mode")));
    settings.pitch = value("pitch") + value("fine") * 0.01f;
    settings.depth = value("depth") * 0.01f;
    settings.smoothMs = value("smooth");
    settings.mix = shape ? value("mix") * 0.01f : 0.0f;
    settings.gain = shape ? juce::Decibels::decibelsToGain(value("gain")) : 1.0f;
    settings.formant = value("formant");
    settings.grainMs = value("grain");
    settings.preserveFormants = value("shapeFormants") > 0.5f;

    const auto playheadSource = getPlayHead();
    const auto position = playheadSource != nullptr ? playheadSource->getPosition() : juce::nullopt;
    const auto hostBpm = position ? position->getBpm() : juce::nullopt;
    const auto signature = position ? position->getTimeSignature() : juce::nullopt;
    const int timing = int(value("timing"));
    const int cycle = int(value("cycle"));
    const double bar = signature && signature->numerator > 0 && signature->denominator > 0
        ? 4.0 * signature->numerator / signature->denominator : 4.0;
    const double barsPerCycle = double(1 << std::max(0, cycle - 4));
    const double beats = cycle < 4 ? 0.25 * (1 << cycle) : bar * barsPerCycle;
    const double bpm = hostBpm && std::isfinite(*hostBpm) && *hostBpm > 0.0 ? *hostBpm : 0.0;
    displayBpm.store(timing != 1 ? bpm : 0.0, std::memory_order_relaxed);
    pitchline::Clock clock;
    clock.step = (timing != 1 && bpm > 0.0 ? bpm / (60.0 * beats) : value("freeHz")) / sampleRate;
    clock.oneShot = value("oneShot") > 0.5f;
    clock.restart = restart.exchange(false, std::memory_order_relaxed);
    if (timing == 0 && position && position->getIsPlaying())
        if (const auto ppq = position->getPpqPosition(); ppq && std::isfinite(*ppq))
        {
            clock.hostPhase = *ppq / beats;
            const auto barStart = position->getPpqPositionOfLastBarStart();
            if (cycle >= 4 && barStart && std::isfinite(*barStart))
                clock.hostPhase = (double(position->getBarCount().orFallback(int64_t(std::floor(*barStart / bar))))
                                    + (*ppq - *barStart) / bar) / barsPerCycle;
        }

    int cursor = 0;
    const int length = audio.getNumSamples();
    const auto render = [&](int end)
    {
        if (end == cursor)
            return;
        std::array<float*, 2> channels {};
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            channels[size_t(ch)] = audio.getWritePointer(ch, cursor);
        pitchEngine.process(channels.data(), end - cursor, settings, clock);
        cursor = end;
        clock.restart = false;
    };
    if (timing == 2)
        for (const auto message : midi)
            if (message.numBytes == 3 && (message.data[0] & 0xf0) == 0x90 && message.data[2] != 0)
            {
                const int event = std::clamp(message.samplePosition, cursor, length);
                render(event);
                clock.restart = true;
            }
    const bool restartsNextBlock = cursor == length && clock.restart;
    render(length);
    if (restartsNextBlock)
        restart.store(true, std::memory_order_relaxed);
    midi.clear();
    displayPhase.store(float(pitchEngine.phase()), std::memory_order_relaxed);
    displayPitch.store(pitchEngine.pitch(), std::memory_order_relaxed);
    if (!bypassed)
        preview(audio);
}

void PitchlineProcessor::preview(juce::AudioBuffer<float>& audio)
{
    auto nextSeek = pendingSeek.exchange(-1.0, std::memory_order_relaxed);
    {
        const juce::SpinLock::ScopedTryLockType lock(clipLock);
        if (lock.isLocked() && audioClip != publishedClip)
        {
            if (nextSeek < 0.0 && (!audioClip || !publishedClip || audioClip->recording != publishedClip->recording))
                nextSeek = 0.0;
            else if (nextSeek < 0.0 && audioClip->retimed != publishedClip->retimed)
                nextSeek = playhead.load();
            audioClip = publishedClip;
        }
    }
    if (nextSeek >= 0.0)
        playhead.store(nextSeek);
    if (!audioClip || !playing.load(std::memory_order_relaxed))
    {
        wasPlaying = false;
        return;
    }

    const auto total = audioClip->recording->duration();
    if (!wasPlaying || nextSeek >= 0.0)
        clipVoice.start(std::clamp(playhead.load(), 0.0, total));
    wasPlaying = true;
    const auto tuning = correction();
    std::array<std::array<float, previewBlock>, 2> scratch {};
    std::array<float*, 2> data {scratch[0].data(), scratch[1].data()};
    for (int cursor = 0; cursor < audio.getNumSamples();)
    {
        const int count = std::min(audio.getNumSamples() - cursor, previewBlock);
        clipVoice.render(*audioClip, tuning, data.data(), count);
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            audio.addFrom(ch, cursor, data[size_t(ch)], count, 0.8f);
        cursor += count;
    }
    playhead.store(std::min(total, clipVoice.audiblePosition()));
    if (clipVoice.audiblePosition() >= total)
    {
        wasPlaying = false;
        playing.store(false);
    }
}

void PitchlineProcessor::seek(double position)
{
    playhead.store(position);
    pendingSeek.store(position);
}

void PitchlineProcessor::togglePlayback()
{
    if (const auto clip = getClip())
    {
        if (playhead.load() >= clip->recording->duration() - 0.001)
            seek(0.0);
        playing.store(!playing.load());
    }
}

void PitchlineProcessor::setStatus(juce::String message)
{
    const std::lock_guard lock(statusLock);
    clipStatus = std::move(message);
}

juce::String PitchlineProcessor::status() const
{
    const std::lock_guard lock(statusLock);
    return clipStatus;
}

std::shared_ptr<const pitchline::Clip> PitchlineProcessor::getClip()
{
    std::vector<std::shared_ptr<const pitchline::Clip>> dispose;
    std::shared_ptr<const pitchline::Clip> current;
    {
        const juce::SpinLock::ScopedLockType lock(clipLock);
        current = publishedClip;
        for (auto it = retired.begin(); it != retired.end();)
            if (it->use_count() == 1)
            {
                dispose.push_back(std::move(*it));
                it = retired.erase(it);
            }
            else
                ++it;
    }
    return current;
}

void PitchlineProcessor::replaceClip(std::shared_ptr<const pitchline::Clip> clip)
{
    const juce::SpinLock::ScopedLockType lock(clipLock);
    if (publishedClip)
        retired.push_back(std::move(publishedClip));
    publishedClip = std::move(clip);
}

void PitchlineProcessor::importClip(const juce::File& file) { loadClip(file, {}); }

void PitchlineProcessor::loadClip(juce::File file, juce::ValueTree edits)
{
    const std::lock_guard lock(editLock);
    const auto job = ++revision;
    playing.store(false);
    busy.store(true);
    pendingState = edits;
    setStatus("Analyzing " + file.getFileName() + juce::String::fromUTF8("…"));
    jobs.addJob([this, file = std::move(file), edits = std::move(edits), job]
    {
        juce::String error;
        auto recording = readRecording(file, error);
        std::shared_ptr<pitchline::Clip> clip;
        if (recording)
        {
            clip = std::make_shared<pitchline::Clip>();
            clip->recording = recording;
            clip->notes = recording->notes;
            restoreNotes(*clip, edits);
            pitchline::renderTiming(*clip);
        }
        const std::lock_guard completion(editLock);
        if (job != revision.load())
            return;
        if (clip)
        {
            replaceClip(clip);
            seek(0.0);
            if (!edits.isValid())
                triggerAsyncUpdate();
            setStatus({});
        }
        else
            setStatus(error);
        if (clip || !edits.isValid())
            pendingState = {};
        busy.store(false);
    });
}

void PitchlineProcessor::editClip(pitchline::Clip clip, bool timingChanged)
{
    if (!pitchline::validNotes(clip))
        return;
    const std::lock_guard lock(editLock);
    if (busy.load())
        return;
    if (!timingChanged)
    {
        replaceClip(std::make_shared<pitchline::Clip>(std::move(clip)));
        pendingState = {};
        triggerAsyncUpdate();
        return;
    }

    const auto job = ++revision;
    busy.store(true);
    pendingState = clipState(clip);
    triggerAsyncUpdate();
    setStatus(juce::String::fromUTF8("Applying timing edits…"));
    jobs.addJob([this, clip = std::move(clip), job]() mutable
    {
        pitchline::renderTiming(clip);
        const std::lock_guard completion(editLock);
        if (job == revision.load())
        {
            replaceClip(std::make_shared<pitchline::Clip>(std::move(clip)));
            pendingState = {};
            setStatus({});
            busy.store(false);
        }
    });
}

void PitchlineProcessor::exportClip(const juce::File& file)
{
    const std::lock_guard lock(editLock);
    const auto clip = getClip();
    if (!clip || busy.load())
        return;
    if (juce::File(juce::String::fromUTF8(clip->recording->path.c_str())) == file)
    {
        setStatus("Choose a new name to keep the original clip intact.");
        return;
    }
    const auto tuning = correction();
    const auto job = ++revision;
    busy.store(true);
    setStatus("Exporting " + file.getFileName() + juce::String::fromUTF8("…"));
    jobs.addJob([this, clip, file, tuning, job]
    {
        const bool ok = writeWave(file, *clip, tuning);
        const std::lock_guard completion(editLock);
        if (job == revision.load())
        {
            setStatus(ok ? "Exported " + file.getFileName() : "Couldn't export " + file.getFileName());
            busy.store(false);
        }
    });
}

void PitchlineProcessor::getStateInformation(juce::MemoryBlock& destination)
{
    auto tree = state.copyState();
    tree.setProperty("clipView", clipView.load(), nullptr);
    const std::lock_guard lock(editLock);
    if (pendingState.isValid())
        tree.appendChild(pendingState.createCopy(), nullptr);
    else if (const auto clip = getClip())
        tree.appendChild(clipState(*clip), nullptr);
    if (const auto xml = tree.createXml())
        copyXmlToBinary(*xml, destination);
}

void PitchlineProcessor::setStateInformation(const void* data, int size)
{
    const auto xml = getXmlFromBinary(data, size);
    if (!xml || !xml->hasTagName(state.state.getType()))
        return;
    auto tree = juce::ValueTree::fromXml(*xml);
    clipView.store(bool(tree.getProperty("clipView", false)));
    auto clip = tree.getChildWithName(clipTag);
    tree.removeChild(clip, nullptr);
    state.replaceState(tree);
    {
        const std::lock_guard lock(editLock);
        ++revision;
        replaceClip({});
        pendingState = {};
        busy.store(false);
        playing.store(false);
        setStatus({});
        seek(0.0);
    }
    const auto path = clip.getProperty("path").toString();
    if (juce::File::isAbsolutePath(path))
        loadClip(juce::File(path), std::move(clip));
}

juce::AudioProcessorEditor* PitchlineProcessor::createEditor() { return new PitchlineEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PitchlineProcessor(); }
