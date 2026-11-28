#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>

namespace
{
constexpr int previewBlock = 256;
constexpr int maxClipSamples = 16000000;
constexpr double maxClipSeconds = 180.0;
const juce::Identifier clipTag {"CLIP"};
const juce::Identifier noteTag {"NOTE"};

std::optional<int64_t> timelineFrame(const juce::AudioPlayHead::PositionInfo& position, double rate)
{
    if (const auto samples = position.getTimeInSamples())
        return *samples;
    if (const auto seconds = position.getTimeInSeconds(); seconds && std::isfinite(*seconds) && std::abs(*seconds) < 1.0e9)
        return std::llround(*seconds * rate);
    return std::nullopt;
}

juce::ValueTree clipState(const pitchline::Clip& clip)
{
    juce::ValueTree tree(clipTag);
    tree.setProperty("path", juce::String::fromUTF8(clip.recording->path.c_str()), nullptr);
    tree.setProperty("name", juce::String::fromUTF8(clip.recording->name.c_str()), nullptr);
    if (clip.placement)
    {
        tree.setProperty("trackStart", clip.placement->start, nullptr);
        tree.setProperty("trackTempo", clip.placement->bpm, nullptr);
        tree.setProperty("trackBeat", clip.placement->ppq, nullptr);
    }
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
    if (tree.hasProperty("trackStart"))
    {
        const auto start = double(tree["trackStart"]);
        const auto tempo = double(tree["trackTempo"]);
        const auto beat = double(tree["trackBeat"]);
        if (std::isfinite(start) && std::abs(start) < 1.0e9)
            clip.placement = pitchline::Placement {start, std::isfinite(tempo) && tempo >= 1.0 ? tempo : 0.0,
                                                  std::isfinite(beat) ? beat : 0.0};
    }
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
    if (!file.existsAsFile())
    {
        error = "Couldn't find " + file.getFileName() + ". Import it again to restore the saved note edits.";
        return {};
    }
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
    if (reader->lengthInSamples > maxClipSamples || double(reader->lengthInSamples) / reader->sampleRate > maxClipSeconds)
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

bool writeTransfer(const juce::File& file, const pitchline::Recording& recording)
{
    juce::TemporaryFile temp(file);
    auto stream = temp.getFile().createOutputStream();
    if (!stream)
        return false;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(stream.get(), recording.rate,
                                                     unsigned(recording.channels), 32, {}, 0));
    if (!writer)
        return false;
    stream.release();
    const float* channels[] {recording.audio[0].data(), recording.audio[1].data()};
    if (!writer->writeFromFloatArrays(channels, recording.channels, int(recording.audio[0].size())) || !writer->flush())
        return false;
    writer.reset();
    return temp.overwriteTargetFileWithTemporary();
}
}

PitchlineProcessor::PitchlineProcessor(juce::File directory)
    : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                      .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      state(*this, nullptr, "PITCHLINE", parameters()),
      transferDirectory(directory == juce::File{}
                        ? juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                              .getChildFile("Pitchline").getChildFile("Transfers")
                        : std::move(directory))
{
    if (!canTransfer())
    {
        auto layout = getBusesLayout();
        layout.inputBuses.set(0, juce::AudioChannelSet::disabled());
        setBusesLayout(layout);
    }
}

PitchlineProcessor::~PitchlineProcessor()
{
    stopTimer();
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
    const auto choice = [&](const char* id, const char* name, juce::StringArray options)
    {
        result.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID {id, 1}, name, std::move(options), 0));
    };
    scalar("center", "Note center", 0.0f, 100.0f, 1.0f, 80.0f, "%");
    scalar("variance", "Pitch variance", 0.0f, 200.0f, 1.0f, 75.0f, "%");
    scalar("edges", "Edge rounding", 0.0f, 150.0f, 0.1f, 28.0f, "ms");
    scalar("clipShift", "Clip transpose", -24.0f, 24.0f, 0.01f, 0.0f, "st");
    choice("clipMode", "Processing mode", {"Auto-Tune", "Pitch Shift"});
    choice("key", "Clip key", {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"});
    choice("scale", "Clip scale", {"Chromatic", "Major", "Minor"});
    result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID {"clipFormants", 1}, "Preserve vocal formants", true));
    result.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID {"grid", 1}, "Timing grid",
               juce::StringArray {"Off", "1/8", "1/16"}, 0, juce::AudioParameterChoiceAttributes().withAutomatable(false)));
    result.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID {"gridTempo", 1}, "Timing grid tempo",
               juce::NormalisableRange<float>(20.0f, 400.0f, 0.1f), 120.0f,
               juce::AudioParameterFloatAttributes().withLabel("BPM").withAutomatable(false)));
    result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID {"loopClip", 1}, "Loop clip", false,
               juce::AudioParameterBoolAttributes().withAutomatable(false)));
    return result;
}

float PitchlineProcessor::value(const juce::String& id) const { return state.getRawParameterValue(id)->load(); }

void PitchlineProcessor::setValue(const juce::String& id, float next)
{
    if (auto* parameter = state.getParameter(id))
    {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(next));
        parameter->endChangeGesture();
    }
}

pitchline::Correction PitchlineProcessor::correction() const
{
    return {value("center") * 0.01f, value("variance") * 0.01f, value("edges"), value("clipShift"),
            int(value("key")), pitchline::Scale(int(value("scale"))), value("clipMode") > 0.5f, value("clipFormants") > 0.5f};
}

pitchline::TimingGrid PitchlineProcessor::timingGrid(const pitchline::Clip& clip) const
{
    const auto division = int(value("grid"));
    if (division == 0)
        return {};

    const bool capturedTempo = clip.placement && clip.placement->bpm > 0.0;
    const auto tempo = capturedTempo ? clip.placement->bpm : double(value("gridTempo"));
    const auto beats = division == 1 ? 0.5 : 0.25;
    const auto firstBeat = capturedTempo ? clip.placement->ppq : 0.0;
    return {beats * 60.0 / tempo, -std::remainder(firstBeat, beats) * 60.0 / tempo};
}

void PitchlineProcessor::quantizeNotes()
{
    if (correction().polyphonic || busy.load())
        return;
    if (const auto current = getClip())
    {
        auto clip = *current;
        const auto grid = timingGrid(clip);
        if (pitchline::quantizeTiming(clip, grid))
            editClip(std::move(clip), true);
        else if (std::all_of(clip.notes.begin(), clip.notes.end(), [&](const pitchline::Note& note) {
                     return std::abs(grid.snap(note.start) - note.start) <= 1.0e-7; }))
            setStatus("Every note already starts on the grid.");
        else
            setStatus("The remaining notes have no room to reach the nearest grid line.");
    }
}

bool PitchlineProcessor::isBusesLayoutSupported(const BusesLayout& layout) const
{
    const auto in = layout.getMainInputChannelSet();
    const auto out = layout.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
            && (canTransfer() ? in == out : in.isDisabled());
}

void PitchlineProcessor::prepareToPlay(double rate, int)
{
    sampleRate.store(rate);
    clipVoice.prepare(rate, getTotalNumOutputChannels());
    setLatencySamples(clipVoice.latency());
    for (auto& channel : dryDelay)
        channel.resize(size_t(clipVoice.latency()));
    playing.store(false);
    reset();
}

void PitchlineProcessor::releaseResources()
{
    playing.store(false);
    hostPlayback.store(false);
    const juce::SpinLock::ScopedLockType lock(transferLock);
    if (transfer.load() == TransferState::recording)
        transfer.store(TransferState::ready);
}

void PitchlineProcessor::reset()
{
    for (auto& channel : dryDelay)
        std::fill(channel.begin(), channel.end(), 0.0f);
    delayIndex = 0;
    wasPlaying = false;
    expectedHostFrame.reset();
    trackVoiceStart.reset();
}

void PitchlineProcessor::processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi)
{
    midi.clear();
    process(audio, false);
}

void PitchlineProcessor::processBlockBypassed(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi)
{
    midi.clear();
    process(audio, true);
}

void PitchlineProcessor::process(juce::AudioBuffer<float>& audio, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;
    const auto* host = getPlayHead();
    const auto position = host != nullptr ? host->getPosition() : juce::nullopt;
    const auto rate = sampleRate.load();
    const auto hostFrame = position && position->getIsPlaying() ? timelineFrame(*position, rate) : std::nullopt;
    const bool clipChanged = syncClip();
    const auto transferring = transfer.load() != TransferState::idle;
    const bool linked = !bypassed && !transferring && audioClip && audioClip->placement && hostFrame;
    if (linked && expectedHostFrame != hostFrame)
        reset();
    else if (!linked || clipChanged)
        trackVoiceStart.reset();
    expectedHostFrame = linked ? std::optional(*hostFrame + audio.getNumSamples()) : std::nullopt;

    if (!bypassed && transferring)
        captureTrack(audio, position, hostFrame);
    delayInput(audio);
    hostPlayback.store(linked);

    if (bypassed)
    {
        wasPlaying = false;
        return;
    }
    if (linked)
    {
        wasPlaying = false;
        pendingSeek.exchange(-1.0);
        playing.store(false);
        const auto local = *hostFrame - std::llround(audioClip->placement->start * rate);
        renderTrack(audio, local, correction());
    }
    else if (audioClip && playing.load())
    {
        if (clipChanged)
            wasPlaying = false;
        preview(audio, correction());
    }
    else
        wasPlaying = false;
}

void PitchlineProcessor::delayInput(juce::AudioBuffer<float>& audio)
{
    for (int ch = getTotalNumInputChannels(); ch < audio.getNumChannels(); ++ch)
        audio.clear(ch, 0, audio.getNumSamples());
    if (dryDelay[0].empty())
        return;

    auto* const* channels = audio.getArrayOfWritePointers();
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            std::swap(channels[ch][i], dryDelay[size_t(ch)][delayIndex]);
        if (++delayIndex == dryDelay[0].size())
            delayIndex = 0;
    }
}

bool PitchlineProcessor::syncClip()
{
    const juce::SpinLock::ScopedTryLockType lock(clipLock);
    if (!lock.isLocked() || audioClip == publishedClip)
        return false;

    const bool changed = !audioClip || !publishedClip || audioClip->recording != publishedClip->recording
                         || audioClip->retimed != publishedClip->retimed;
    audioClip = publishedClip;
    return changed;
}

void PitchlineProcessor::renderTrack(juce::AudioBuffer<float>& audio, int64_t localStart, const pitchline::Correction& tuning)
{
    const auto rate = sampleRate.load();
    const auto duration = audioClip->recording->duration();
    const auto length = std::llround(duration * rate);
    const auto latency = clipVoice.latency();
    const int first = int(std::clamp<int64_t>(-localStart, 0, audio.getNumSamples()));
    const int end = int(std::clamp<int64_t>(length + latency - localStart, first, audio.getNumSamples()));
    if (first < end)
    {
        const auto local = localStart + first;
        if (!trackVoiceStart && local < length)
        {
            trackVoiceStart = local;
            clipVoice.start(double(local) / rate);
        }
        if (trackVoiceStart)
        {
            std::array<std::array<float, previewBlock>, 2> scratch {};
            float* data[] {scratch[0].data(), scratch[1].data()};
            for (int cursor = first; cursor < end;)
            {
                const int count = std::min(end - cursor, previewBlock);
                clipVoice.render(*audioClip, tuning, data, count);
                const int skip = int(std::clamp<int64_t>(*trackVoiceStart + latency - localStart - cursor, 0, count));
                if (skip < count)
                    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                        audio.copyFrom(ch, cursor + skip, data[ch] + skip, count - skip);
                cursor += count;
            }
        }
    }
    playhead.store(std::clamp(double(localStart + audio.getNumSamples() - latency) / rate, 0.0, duration));
}

void PitchlineProcessor::preview(juce::AudioBuffer<float>& audio, const pitchline::Correction& tuning)
{
    const auto seekTo = pendingSeek.exchange(-1.0);
    const auto total = audioClip->recording->duration();
    const bool loop = value("loopClip") > 0.5f;
    if (!wasPlaying || seekTo >= 0.0 || loop != previewLoop)
    {
        auto start = std::clamp(seekTo >= 0.0 ? seekTo : playhead.load(), 0.0, total);
        clipVoice.start(start >= total ? 0.0 : start);
    }
    previewLoop = loop;
    wasPlaying = true;

    const auto end = audio.getNumSamples();
    audio.clear();
    for (int cursor = 0; cursor < end;)
    {
        const int count = std::min(end - cursor, previewBlock);
        std::array<float*, 2> channels {};
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            channels[size_t(ch)] = audio.getWritePointer(ch, cursor);
        clipVoice.render(*audioClip, tuning, channels.data(), count, loop);
        cursor += count;
        const auto audible = clipVoice.audiblePosition();
        playhead.store(loop ? std::fmod(audible, total) : std::min(total, audible));
        if (!loop && audible >= total)
        {
            wasPlaying = false;
            playing.store(false);
            break;
        }
    }
}

void PitchlineProcessor::toggleTransfer()
{
    if (!canTransfer())
        return;
    const std::lock_guard edit(editLock);
    if (transfer.load() != TransferState::idle)
    {
        const juce::SpinLock::ScopedLockType lock(transferLock);
        transfer.store(TransferState::ready);
        return;
    }
    if (busy.load())
        return;

    TrackTransfer next;
    next.rate = sampleRate.load();
    next.channels = getTotalNumInputChannels();
    if (next.rate < 8000.0 || next.rate > 384000.0 || next.channels < 1 || next.channels > 2)
    {
        setStatus("The track has no supported audio input. Import an audio file to begin.");
        return;
    }
    const auto capacity = std::min(maxClipSamples, int(next.rate * maxClipSeconds));
    try
    {
        for (int ch = 0; ch < next.channels; ++ch)
            next.audio[size_t(ch)].resize(size_t(capacity));
    }
    catch (const std::bad_alloc&)
    {
        setStatus("Could not allocate track transfer audio. Import an audio file to begin.");
        return;
    }

    playing.store(false);
    busy.store(true);
    {
        const juce::SpinLock::ScopedLockType lock(transferLock);
        captured = std::move(next);
        transfer.store(TransferState::armed);
    }
    setStatus("Play the track in your DAW from the start of the clip.");
    startTimerHz(30);
}

void PitchlineProcessor::captureTrack(const juce::AudioBuffer<float>& audio,
                                      const juce::Optional<juce::AudioPlayHead::PositionInfo>& position,
                                      std::optional<int64_t> hostFrame)
{
    const juce::SpinLock::ScopedTryLockType lock(transferLock);
    if (!lock.isLocked())
        return;

    const auto current = transfer.load();
    if (current == TransferState::idle || current == TransferState::ready)
        return;
    if (!hostFrame || position->getIsRecording()
        || std::abs(captured.rate - sampleRate.load()) > 1.0e-6 || captured.channels != getTotalNumInputChannels()
        || (current == TransferState::recording && *hostFrame != captured.firstFrame + captured.frames))
    {
        if (current == TransferState::recording || (position && position->getIsPlaying()))
            transfer.store(TransferState::ready);
        return;
    }
    if (audio.getNumSamples() == 0)
        return;
    if (current == TransferState::armed)
    {
        captured.firstFrame = *hostFrame;
        captured.placement.start = double(*hostFrame) / captured.rate;
        const auto tempo = position->getBpm().orFallback(0.0);
        if (std::isfinite(tempo) && tempo >= 1.0)
        {
            captured.placement.bpm = tempo;
            const auto beat = position->getPpqPosition().orFallback(captured.placement.start * tempo / 60.0);
            captured.placement.ppq = std::isfinite(beat) ? beat : 0.0;
        }
        transfer.store(TransferState::recording);
    }
    const auto remaining = int(captured.audio[0].size()) - captured.frames;
    const auto count = std::min(remaining, audio.getNumSamples());
    for (int ch = 0; ch < captured.channels; ++ch)
        std::copy_n(audio.getReadPointer(ch), count, captured.audio[size_t(ch)].data() + captured.frames);
    captured.frames += count;
    if (count == remaining)
        transfer.store(TransferState::ready);
}

void PitchlineProcessor::timerCallback()
{
    const auto current = transfer.load();
    if (current != TransferState::ready)
    {
        if (current == TransferState::idle)
            stopTimer();
        return;
    }

    const std::lock_guard edit(editLock);
    TrackTransfer next;
    {
        const juce::SpinLock::ScopedLockType lock(transferLock);
        if (transfer.load() != TransferState::ready)
            return;
        next = std::move(captured);
        transfer.store(TransferState::idle);
    }
    stopTimer();
    if (next.frames == 0)
    {
        busy.store(false);
        setStatus("No track audio transferred. Try again or import an audio file.");
        return;
    }

    const auto job = ++revision;
    setStatus(juce::String::fromUTF8("Analyzing transferred audio…"));
    jobs.addJob([this, next = std::move(next), job]() mutable
    {
        auto recording = std::make_shared<pitchline::Recording>();
        recording->audio = std::move(next.audio);
        recording->channels = next.channels;
        recording->rate = next.rate;
        recording->name = "Track transfer";
        for (int ch = 0; ch < next.channels; ++ch)
        {
            auto& samples = recording->audio[size_t(ch)];
            samples.resize(size_t(next.frames));
            for (auto& sample : samples)
                if (!std::isfinite(sample))
                    sample = 0.0f;
            samples.shrink_to_fit();
        }

        const auto file = transferDirectory.getChildFile("Track transfer " + juce::Uuid().toString() + ".wav");
        const bool saved = transferDirectory.createDirectory().wasOk() && writeTransfer(file, *recording);
        if (saved)
        {
            recording->path = file.getFullPathName().toStdString();
            pitchline::analyze(*recording);
        }

        const std::lock_guard completion(editLock);
        if (job != revision.load())
        {
            if (saved)
                file.deleteFile();
            return;
        }
        if (saved)
        {
            replaceClip(std::make_shared<pitchline::Clip>(pitchline::Clip {recording, recording->notes, {}, next.placement}));
            pendingState = {};
            seek(0.0);
            setStatus("Track audio transferred. Play the DAW to hear edits in place.");
            triggerAsyncUpdate();
        }
        else
            setStatus("Could not save the track transfer. Import an audio file to begin.");
        busy.store(false);
    });
}


void PitchlineProcessor::seek(double position)
{
    playhead.store(position);
    pendingSeek.store(position);
}

void PitchlineProcessor::togglePlayback()
{
    if (hostPlayback.load() || transfer.load() != TransferState::idle)
        return;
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

void PitchlineProcessor::importClip(const juce::File& file)
{
    // A session whose clip went missing keeps its edits. Re-importing a file
    // with the same name re-links them; restoreNotes rejects edits that don't fit.
    juce::ValueTree edits;
    {
        const std::lock_guard lock(editLock);
        if (transfer.load() != TransferState::idle)
            return;
        const auto saved = pendingState["path"].toString();
        if (pendingState.isValid() && !busy.load() && getClip() == nullptr && juce::File::isAbsolutePath(saved)
            && juce::File(saved).getFileName() == file.getFileName())
            edits = pendingState.createCopy();
    }
    loadClip(file, std::move(edits));
}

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
            if (edits.hasProperty("name"))
                recording->name = edits["name"].toString().toStdString();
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
            // Session recall needs no notification, but a new or re-linked file changes the saved state.
            if (!edits.isValid() || edits["path"].toString() != file.getFullPathName())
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
    const auto current = getClip();
    if (!current || current->recording != clip.recording)
        return;
    if (!timingChanged)
    {
        replaceClip(std::make_shared<pitchline::Clip>(std::move(clip)));
        pendingState = {};
        setStatus({}); // Drop stale export or error messages so the editing hint returns.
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
    tree.removeProperty("clipView", nullptr);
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
    auto clip = tree.getChildWithName(clipTag);
    tree.removeChild(clip, nullptr);
    state.replaceState(tree);
    {
        const std::lock_guard lock(editLock);
        ++revision;
        TrackTransfer discarded;
        {
            const juce::SpinLock::ScopedLockType transferStateLock(transferLock);
            discarded = std::move(captured);
            transfer.store(TransferState::idle);
        }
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
