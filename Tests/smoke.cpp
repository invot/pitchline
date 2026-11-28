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
        juce::Thread::sleep(10);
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
}

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    PitchlineProcessor processor;
    constexpr int block = 256;
    processor.setPlayConfigDetails(2, 2, fixture::rate, block);
    processor.prepareToPlay(fixture::rate, block);
    processor.setValue("timing", 2.0f);
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.8f), 128);
    processor.processBlock(audio, midi);
    check(std::abs(processor.displayPhase.load() - 128.0 * 2.0 / fixture::rate) < 1.0e-7, "sample-offset MIDI restart");

    TestPlayHead host;
    host.position.setBpm(120.0);
    host.position.setPpqPosition(7.5);
    host.position.setIsPlaying(true);
    host.position.setBarCount(2);
    host.position.setTimeSignature(juce::AudioPlayHead::TimeSignature {3, 4});
    host.position.setPpqPositionOfLastBarStart(7.0);
    processor.setPlayHead(&host);
    processor.setValue("timing", 0.0f);
    processor.setValue("cycle", 4.0f);
    audio.clear();
    processor.processBlock(audio, midi);
    check(std::abs(processor.displayPhase.load() - (0.5 / 3.0 + 256.0 / 72000.0)) < 1.0e-7,
          "host cycle follows the metric bar start");
    processor.setPlayHead(nullptr);

    const auto directory = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getNonexistentChildFile("pitchline-smoke", {}, false);
    directory.createDirectory();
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
        processor.clipView.store(true);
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

        processor.setPattern(4);
        processor.getStateInformation(saved);
        PitchlineProcessor restored;
        restored.setStateInformation(saved.getData(), int(saved.getSize()));
        const bool restoredClip = waitForClip(restored);
        check(restored.value("center") == 93.0f && restored.curve() == processor.curve(), "parameters and curve survive host state recall");
        check(restoredClip && restored.getClip()->notes[2].target == 66 && restored.getClip()->retimed != nullptr,
              "clip link, note target and timing edits survive host state recall");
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
        std::unique_ptr<PitchlineEditor> galleryEditor(new PitchlineEditor(gallery));
        auto& view = *galleryEditor;
        const auto destination = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2]));
        gallery.setValue("range", 0.0f);
        gallery.setValue("depth", 90.0f);
        gallery.setValue("smooth", 8.0f);
        gallery.setValue("mix", 82.0f);
        gallery.setPattern(1);
        gallery.displayPhase.store(0.42f);
        gallery.displayBpm.store(120.0);
        gallery.displayPitch.store(2.42f);
        view.showClip(false);
        check(screenshot(view, destination.getChildFile("pitchline-shape.png")), "save the Shape screenshot");

        view.showClip(true);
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
    original.deleteFile();
    exported.deleteFile();
    directory.deleteFile();
    return failures == 0 ? 0 : 1;
}
