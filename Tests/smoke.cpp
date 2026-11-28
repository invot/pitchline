#include "PluginEditor.h"
#include "Signal.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

namespace
{
int failures = 0;

void check(bool pass, const char* description)
{
    std::cout << (pass ? "PASS " : "FAIL ") << description << '\n';
    failures += !pass;
}

bool writeFixture(const juce::File& file, const std::vector<float>& audio)
{
    auto stream = file.createOutputStream();
    if (!stream)
        return false;
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(stream.get(), fixture::rate, 1, 24, {}, 0));
    if (!writer)
        return false;
    stream.release();
    const float* source[] {audio.data()};
    return writer->writeFromFloatArrays(source, 1, int(audio.size()));
}

bool waitForClip(PitchlineProcessor& processor)
{
    for (int tries = 0; tries < 1000 && processor.busy.load(); ++tries)
    {
        juce::Timer::callPendingTimersSynchronously();
        juce::Thread::sleep(10);
    }
    return !processor.busy.load() && processor.getClip() != nullptr;
}

bool screenshot(juce::Component& editor, const juce::File& file)
{
    juce::Thread::sleep(45);
    juce::Timer::callPendingTimersSynchronously();
    if (!file.getParentDirectory().createDirectory() || !file.deleteFile())
        return false;
    auto stream = file.createOutputStream();
    return stream && juce::PNGImageFormat().writeImageToStream(editor.createComponentSnapshot(editor.getLocalBounds()), *stream);
}

class TestPlayHead final : public juce::AudioPlayHead
{
public:
    PositionInfo position;
    juce::Optional<PositionInfo> getPosition() const override { return position; }
};

void checkTrackTransfer(const juce::File& directory)
{
    TestPlayHead host;
    PitchlineProcessor processor(directory);
    constexpr int block = 256;
    constexpr int64_t origin = 48017;
    constexpr int length = 24 * block;
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    processor.setPlayConfigDetails(2, 2, fixture::rate, block);
    processor.prepareToPlay(fixture::rate, block);
    processor.setPlayHead(&host);
    processor.toggleTransfer();
    audio.clear();
    processor.processBlock(audio, midi);
    check(processor.transferState() == PitchlineProcessor::TransferState::armed,
          "track transfer waits for DAW playback");
    host.position.setIsPlaying(true);
    host.position.setBpm(100.0);
    host.position.setPpqPosition(3.2);
    for (int cursor = 0; cursor < length; cursor += block)
    {
        host.position.setTimeInSamples(origin + cursor);
        for (int i = 0; i < block; ++i)
        {
            audio.setSample(0, i, 0.25f);
            audio.setSample(1, i, -0.375f);
        }
        processor.processBlock(audio, midi);
    }
    host.position.setIsPlaying(false);
    audio.clear();
    processor.processBlock(audio, midi);
    check(waitForClip(processor), "stopping the DAW loads the transferred track audio");
    const auto clip = processor.getClip();
    if (!clip || !clip->placement)
    {
        check(false, "transfer retains its timeline placement");
        return;
    }
    check(clip->recording->audio[0].size() == length && clip->recording->audio[1][0] == -0.375f
          && std::abs(clip->placement->start * fixture::rate - origin) < 1.0e-6,
          "transfer retains stereo samples and its timeline placement");
    processor.setValue("grid", 1.0f);
    const auto eighth = processor.timingGrid(*clip);
    processor.setValue("grid", 2.0f);
    const auto sixteenth = processor.timingGrid(*clip);
    check(std::abs(eighth.step - 0.3) < 1.0e-8 && std::abs(sixteenth.step - 0.15) < 1.0e-8
          && std::abs(eighth.snap(0.15) - 0.18) < 1.0e-8, "musical grids use the transfer tempo and beat offset");

    processor.setValue("clipMode", 1.0f);
    const auto latency = processor.getLatencySamples();
    host.position.setIsPlaying(true);
    bool aligned = true;
    for (auto frame = origin - 2 * block + 17; frame < origin + length + latency + block; frame += block)
    {
        host.position.setTimeInSamples(frame);
        for (int i = 0; i < block; ++i)
        {
            audio.setSample(0, i, 0.125f);
            audio.setSample(1, i, 0.125f);
        }
        processor.processBlock(audio, midi);
        for (int i = 0; i < block; ++i)
        {
            const auto sourceFrame = frame + i - latency;
            if (sourceFrame < origin - 2 * block + 17)
                continue;
            const bool inside = sourceFrame >= origin && sourceFrame < origin + length;
            aligned &= std::abs(audio.getSample(0, i) - (inside ? 0.25f : 0.125f)) < 1.0e-6f
                    && std::abs(audio.getSample(1, i) - (inside ? -0.375f : 0.125f)) < 1.0e-6f;
        }
    }
    check(aligned, "track playback replaces only the transferred range with sample-aligned stereo output");

    host.position.setTimeInSamples(origin);
    audio.clear();
    processor.processBlock(audio, midi);
    check(processor.playhead.load() == 0.0, "a DAW loop or seek resets the voice to the clip start");

    juce::MemoryBlock saved;
    processor.getStateInformation(saved);
    PitchlineProcessor restored;
    restored.setStateInformation(saved.getData(), int(saved.getSize()));
    check(waitForClip(restored), "session recall reloads the transferred audio");
    const auto recalled = restored.getClip();
    check(recalled && recalled->placement
          && std::abs(recalled->placement->start - clip->placement->start) < 1.0e-9,
          "the DAW placement survives session recall");
    check(recalled && recalled->recording->audio[1] == clip->recording->audio[1],
          "transferred floating-point samples survive session recall");
}
}

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
    PitchlineProcessor standalone;
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
    check(!standalone.canTransfer() && standalone.getTotalNumInputChannels() == 0,
          "the standalone editor uses audio files without enabling audio input");
    PitchlineProcessor processor;
    constexpr int block = 256;
    processor.setPlayConfigDetails(2, 2, fixture::rate, block);
    processor.prepareToPlay(fixture::rate, block);
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    const auto latency = processor.getLatencySamples();
    for (int cursor = 0; cursor <= latency; cursor += block)
    {
        audio.clear();
        if (cursor == 0)
            audio.setSample(0, 0, 0.5f);
        processor.processBlock(audio, midi);
    }
    check(audio.getSample(0, latency % block) == 0.5f, "an empty editor passes DAW input through at reported latency");


    const auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("pitchline-smoke", {}, false);
    directory.createDirectory();
    checkTrackTransfer(directory.getChildFile("transfers"));
    const auto original = directory.getChildFile("Pitch study.wav");
    const auto exported = directory.getChildFile("Pitch study - tuned.wav");
    check(writeFixture(original, fixture::phrase()), "write an import fixture");
    processor.importClip(original);
    check(waitForClip(processor), "import and analyze a WAV on the worker");
    auto imported = processor.getClip();
    juce::MemoryBlock saved;
    if (imported && imported->notes.size() >= 5)
    {
        check(imported->notes.size() == 6, "imported phrase contains detected notes");
        processor.togglePlayback();
        const double resting = processor.playhead.load();
        float magnitude = 0.0f;
        for (int i = 0; i < 105; ++i)
        {
            audio.clear();
            processor.processBlock(audio, midi);
            magnitude = std::max(magnitude, audio.getMagnitude(0, block));
        }
        check(magnitude > 0.02f && processor.playhead.load() > resting, "clip playback reaches the stereo processor output");
        processor.togglePlayback();
        processor.setValue("loopClip", 1.0f);
        processor.seek(3.95);
        processor.togglePlayback();
        for (int i = 0; i < 50; ++i)
        {
            audio.clear();
            processor.processBlock(audio, midi);
        }
        check(processor.playing.load() && processor.playhead.load() > 0.02 && processor.playhead.load() < 0.3,
              "loop audition continues through the clip boundary");
        processor.togglePlayback();
        auto edited = *imported;
        edited.notes[2].target = 66;
        const auto selected = edited.notes[3];
        pitchline::updateTiming(edited, 3, selected.start + 0.01, selected.end + 0.045);
        processor.editClip(edited, true);
        check(waitForClip(processor) && processor.getClip()->retimed != nullptr, "note timing edits render off the audio thread");

        processor.setValue("center", 93.0f);
        processor.setValue("variance", 35.0f);
        processor.setValue("edges", 42.0f);
        processor.setValue("scale", 1.0f);
        processor.setValue("key", 7.0f);
        processor.exportClip(exported);
        check(waitForClip(processor) && exported.existsAsFile(), "export the edited clip as WAV");
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader(wav.createReaderFor(exported.createInputStream().release(), true));
        check(reader && reader->lengthInSamples == juce::int64(fixture::rate * 4.0) && reader->bitsPerSample == 24,
              "export is a latency-trimmed 24-bit WAV");
        reader.reset();

        processor.getStateInformation(saved);
        PitchlineProcessor restored;
        restored.setStateInformation(saved.getData(), int(saved.getSize()));
        const bool restoredClip = waitForClip(restored);
        check(restored.value("center") == 93.0f && restored.value("loopClip") == 1.0f,
              "vocal settings and loop mode survive host state recall");
        check(restoredClip && restored.getClip()->notes[2].target == 66 && restored.getClip()->retimed != nullptr,
              "clip link, note target and timing edits survive host state recall");

        const auto moved = directory.getChildFile("moved").getChildFile(original.getFileName());
        if (moved.getParentDirectory().createDirectory() && original.moveFileTo(moved))
        {
            PitchlineProcessor missing;
            missing.setStateInformation(saved.getData(), int(saved.getSize()));
            for (int tries = 0; tries < 1000 && missing.busy.load(); ++tries)
                juce::Thread::sleep(10);
            check(missing.getClip() == nullptr && missing.status().startsWith("Couldn't find"),
                  "a missing clip file is reported as missing");
            missing.importClip(moved);
            check(waitForClip(missing) && missing.getClip()->notes[2].target == 66 && missing.getClip()->retimed != nullptr,
                  "re-importing a missing clip restores its saved edits");
            moved.moveFileTo(original);
        }
        else
            check(false, "move the clip to simulate a missing file");
    }
    else
        check(false, "clip has enough detected notes to edit");

    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    check(editor->getWidth() >= 1000 && editor->getHeight() >= 650, "editor opens at a usable size");
    if (argc == 3 && juce::String(argv[1]) == "--screenshots")
    {
        PitchlineProcessor gallery;
        gallery.setStateInformation(saved.getData(), int(saved.getSize()));
        check(waitForClip(gallery), "load the saved vocal study for the screenshots");
        gallery.setValue("grid", 2.0f);
        std::unique_ptr<PitchlineEditor> galleryEditor(new PitchlineEditor(gallery));
        auto& view = *galleryEditor;
        const auto destination = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2]));

        gallery.seek(1.48);
        check(screenshot(view, destination.getChildFile("pitchline-clip.png")), "save the vocal tuning screenshot");

        const auto chordFile = directory.getChildFile("Chord progression.wav");
        check(writeFixture(chordFile, fixture::chords()), "write a polyphonic screenshot fixture");
        gallery.importClip(chordFile);
        check(waitForClip(gallery), "load the polyphonic screenshot fixture");
        gallery.setValue("clipMode", 1.0f);
        gallery.setValue("clipShift", -5.0f);
        gallery.seek(1.48);
        check(screenshot(view, destination.getChildFile("pitchline-polyphonic.png")), "save the polyphonic shift screenshot");
        chordFile.deleteFile();
    }
    directory.deleteRecursively();
    return failures == 0 ? 0 : 1;
}
