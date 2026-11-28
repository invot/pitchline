#pragma once

#include "PluginProcessor.h"

class PitchlineEditor final : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit PitchlineEditor(PitchlineProcessor&);
    ~PitchlineEditor() override;

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void fileDragEnter(const juce::StringArray&, int, int) override;
    void fileDragExit(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&, int, int) override;

private:
    class Theme;
    class ClipPlot;
    using SliderLink = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ChoiceLink = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonLink = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<SliderLink> link;
        void layout(juce::Rectangle<int> area);
        void enable(bool);
        void setVisible(bool visible) { label.setVisible(visible); slider.setVisible(visible); }
    };

    struct Choice
    {
        juce::ComboBox box;
        juce::Label label;
        std::unique_ptr<ChoiceLink> link;
        void layout(juce::Rectangle<int> area);
        void enable(bool);
        void setVisible(bool visible) { label.setVisible(visible); box.setVisible(visible); }
    };

    void timerCallback() override;
    void setupKnob(Knob&, const char* id, const char* title, const char* unit, double defaultValue);
    void setupChoice(Choice&, const char* id, const char* title, const juce::StringArray& = {});
    void chooseFile(bool save);

    PitchlineProcessor& processor;
    std::unique_ptr<Theme> theme;
    std::unique_ptr<ClipPlot> clipPlot;
    std::array<Knob, 5> clipKnobs;
    Choice clipMode, key, scale, zoom, grid;
    juce::ToggleButton loop {"Loop"}, clipFormants {"Preserve formants"};
    std::unique_ptr<ButtonLink> loopLink, clipFormantsLink;
    juce::TextButton transfer {"Transfer track"}, import {"Import audio"}, play {"Play"}, exportWave {"Export WAV"};
    juce::TextButton snapNotes {"Snap notes"};
    juce::TextButton split {"Split at cursor"}, muteNote {"Mute note"}, resetPitch {"Reset pitch"};
    juce::Label fileName, statusText, noteStatus;
    juce::TooltipWindow tooltips {this, 700};
    std::unique_ptr<juce::FileChooser> chooser;
    bool dropping = false;
    bool showingVocal = true;
};
