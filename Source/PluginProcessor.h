#pragma once

#include "Clip.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <mutex>

class PitchlineProcessor final : public juce::AudioProcessor, private juce::AsyncUpdater
{
public:
    PitchlineProcessor();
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
    bool acceptsMidi() const override { return true; }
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
    pitchline::Curve curve() const;
    void setPattern(int);
    static juce::String pointID(int);
    pitchline::Correction correction() const;

    void importClip(const juce::File&);
    void exportClip(const juce::File&);
    std::shared_ptr<const pitchline::Clip> getClip();
    void editClip(pitchline::Clip, bool timingChanged);
    juce::String status() const;
    void seek(double);
    void togglePlayback();

    juce::AudioProcessorValueTreeState state;
    std::atomic<float> displayPhase {0.0f}, displayPitch {0.0f};
    std::atomic<double> displayBpm {0.0}, playhead {0.0};
    std::atomic<bool> restart {false}, clipView {false}, playing {false}, busy {false};

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout parameters();
    void loadClip(juce::File, juce::ValueTree edits);
    void replaceClip(std::shared_ptr<const pitchline::Clip>);
    void setStatus(juce::String);
    void process(juce::AudioBuffer<float>&, juce::MidiBuffer&, bool bypassed);
    void preview(juce::AudioBuffer<float>&);
    void handleAsyncUpdate() override;

    std::array<std::atomic<float>*, pitchline::pointCount> points {};
    pitchline::PitchEngine pitchEngine;
    pitchline::ClipVoice clipVoice;
    double sampleRate = 48000.0;
    std::atomic<double> pendingSeek {-1.0};
    bool wasPlaying = false;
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
