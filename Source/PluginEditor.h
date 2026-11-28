#pragma once

#include "PluginProcessor.h"

class PitchlineEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit PitchlineEditor(PitchlineProcessor&);
    ~PitchlineEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void showClip(bool);

private:
    class Theme;
    class ShapePlot;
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
    };

    struct Choice
    {
        juce::ComboBox box;
        juce::Label label;
        std::unique_ptr<ChoiceLink> link;
        void layout(juce::Rectangle<int> area);
        void enable(bool);
    };

    void timerCallback() override;
    void setupKnob(juce::Component&, Knob&, const char* id, const char* title, const char* unit, double defaultValue);
    void setupChoice(juce::Component&, Choice&, const char* id, const char* title, const juce::StringArray& = {});
    void chooseFile(bool save);

    PitchlineProcessor& processor;
    std::unique_ptr<Theme> theme;
    juce::TextButton shapeTab {"Shape"}, clipTab {"Clip"};
    juce::Component shapePane, clipPane;
    std::unique_ptr<ShapePlot> shapePlot;
    std::unique_ptr<ClipPlot> clipPlot;
    std::array<juce::TextButton, 5> shapes;
    std::array<Knob, 9> shapeKnobs;
    std::array<Knob, 4> clipKnobs;
    Choice clock, cycle, span, algorithm, clipMode, key, scale, zoom;
    juce::ToggleButton oneShot {"One shot"}, shapeFormants {"Preserve formants"}, clipFormants {"Preserve formants"};
    std::unique_ptr<ButtonLink> oneShotLink, shapeFormantsLink, clipFormantsLink;
    juce::TextButton restart {"Restart"}, import {"Import audio"}, play {"Play"}, exportWave {"Export WAV"};
    juce::TextButton split {"Split at cursor"}, muteNote {"Mute note"}, resetPitch {"Reset pitch"};
    juce::Label fileName, statusText, noteStatus;
    juce::TooltipWindow tooltips {this, 700};
    std::unique_ptr<juce::FileChooser> chooser;
};
