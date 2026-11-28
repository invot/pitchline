#pragma once

#include "Clip.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <mutex>

class PitchlineProcessor final : public juce::AudioProcessor, private juce::AsyncUpdater, private juce::Timer
{
public:
    explicit PitchlineProcessor(juce::File transferDirectory = {});
    ~PitchlineProcessor() override;

    void prepareToPlay(double, int) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "pitchline"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.09; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    float value(const juce::String&) const;
    void setValue(const juce::String&, float);
    pitchline::Correction correction() const;
    pitchline::TimingGrid timingGrid(const pitchline::Clip&) const;
    void quantizeNotes();
    void importClip(const juce::File&);
    void exportClip(const juce::File&);
    std::shared_ptr<const pitchline::Clip> getClip();
    void editClip(pitchline::Clip, bool timingChanged);
    juce::String status() const;
    void seek(double);
    void togglePlayback();
    void toggleTransfer();
    bool canTransfer() const noexcept { return wrapperType != wrapperType_Standalone; }

    enum class TransferState { idle, armed, recording, ready };
    TransferState transferState() const noexcept { return transfer.load(); }

    juce::AudioProcessorValueTreeState state;
    std::atomic<double> playhead {0.0};
    std::atomic<bool> playing {false}, hostPlayback {false}, busy {false};

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout parameters();
    void loadClip(juce::File, juce::ValueTree edits);
    void replaceClip(std::shared_ptr<const pitchline::Clip>);
    void setStatus(juce::String);
    void process(juce::AudioBuffer<float>&, bool bypassed);
    void delayInput(juce::AudioBuffer<float>&);
    bool syncClip();
    void renderTrack(juce::AudioBuffer<float>&, int64_t localStart, const pitchline::Correction&);
    void preview(juce::AudioBuffer<float>&, const pitchline::Correction&);
    void captureTrack(const juce::AudioBuffer<float>&, const juce::Optional<juce::AudioPlayHead::PositionInfo>&,
                      std::optional<int64_t> hostFrame);
    void timerCallback() override;
    void handleAsyncUpdate() override;

    pitchline::ClipVoice clipVoice;
    pitchline::Samples dryDelay;
    size_t delayIndex = 0;
    std::atomic<double> sampleRate {48000.0};
    std::atomic<double> pendingSeek {-1.0};
    bool wasPlaying = false, previewLoop = false;
    std::optional<int64_t> expectedHostFrame;
    std::optional<int64_t> trackVoiceStart;

    const juce::File transferDirectory;
    std::atomic<TransferState> transfer {TransferState::idle};
    juce::SpinLock transferLock;
    struct TrackTransfer
    {
        pitchline::Samples audio;
        pitchline::Placement placement;
        double rate = 0.0;
        int channels = 0, frames = 0;
        int64_t firstFrame = 0;
    };
    TrackTransfer captured;

    juce::SpinLock clipLock;
    std::shared_ptr<const pitchline::Clip> publishedClip, audioClip;
    std::vector<std::shared_ptr<const pitchline::Clip>> retired;
    std::mutex editLock;
    mutable std::mutex statusLock;
    juce::String clipStatus;
    juce::ValueTree pendingState;
    std::atomic<unsigned> revision {0};
    juce::ThreadPool jobs {1};
};
