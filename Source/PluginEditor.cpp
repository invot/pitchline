#include "PluginEditor.h"
#include "BinaryData.h"

#include <cmath>
#include <limits>

namespace
{
const juce::Colour background {0xff101012};
const juce::Colour header {0xff17171a};
const juce::Colour panel {0xff1b1b1e};
const juce::Colour surface {0xff252529};
const juce::Colour grid {0xff303136};
const juce::Colour border {0xff3b3c42};
const juce::Colour subtle {0xff989aa5};
const juce::Colour ink {0xfff0f0f3};
const juce::Colour silver {0xffbfc3cb};
const juce::Colour white {0xfff9f9fc};

juce::Font font(float size, bool bold = false)
{
    return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
}

void caption(juce::Graphics& g, const juce::String& text, juce::Rectangle<int> bounds,
             juce::Justification alignment = juce::Justification::centredLeft)
{
    g.setFont(font(11.0f, true));
    g.setColour(subtle);
    g.drawText(text, bounds, alignment);
}

void roundedPanel(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Colour colour = panel)
{
    g.setColour(colour);
    g.fillRoundedRectangle(bounds, 12.0f);
    g.setColour(border);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 12.0f, 1.0f);
}

juce::String noteName(int midi)
{
    return juce::MidiMessage::getMidiNoteName(midi, true, true, 4);
}

const juce::StringArray shapeNames {"Flat", "Lift", "Glide", "Octave step", "Vibrato"};
}

class PitchlineEditor::Theme final : public juce::LookAndFeel_V4
{
public:
    Theme()
    {
        setColour(juce::Label::textColourId, subtle);
        setColour(juce::Slider::textBoxTextColourId, ink);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour(juce::ComboBox::backgroundColourId, surface);
        setColour(juce::ComboBox::textColourId, ink);
        setColour(juce::ComboBox::outlineColourId, border);
        setColour(juce::ComboBox::arrowColourId, silver);
        setColour(juce::PopupMenu::backgroundColourId, panel);
        setColour(juce::PopupMenu::textColourId, ink);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, border);
        setColour(juce::PopupMenu::highlightedTextColourId, white);
        setColour(juce::ToggleButton::textColourId, silver);
        setColour(juce::ToggleButton::tickColourId, white);
        setColour(juce::ToggleButton::tickDisabledColourId, border);
        setColour(juce::TextButton::textColourOffId, silver);
        setColour(juce::TextButton::textColourOnId, white);
        setColour(juce::TextButton::buttonColourId, surface);
        setColour(juce::ScrollBar::thumbColourId, silver.withAlpha(0.6f));
        setColour(juce::TooltipWindow::backgroundColourId, surface);
        setColour(juce::TooltipWindow::textColourId, ink);
        setColour(juce::TooltipWindow::outlineColourId, border);
    }

    juce::Font getTextButtonFont(juce::TextButton&, int) override { return font(13.5f, true); }
    juce::Font getComboBoxFont(juce::ComboBox&) override { return font(13.0f); }

    void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour& base,
                              bool over, bool down) override
    {
        const bool active = button.getToggleState();
        g.setOpacity(button.isEnabled() ? 1.0f : 0.35f);
        const auto r = button.getLocalBounds().toFloat().reduced(0.5f);
        const auto fill = active ? juce::Colour(0xff3d4047) : base;
        g.setColour(fill.brighter(down ? 0.24f : over ? 0.1f : 0.0f));
        g.fillRoundedRectangle(r, 7.0f);
        g.setColour(active ? silver.withAlpha(0.75f) : border);
        g.drawRoundedRectangle(r, 7.0f, 1.0f);
        g.setOpacity(1.0f);
    }

    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                          float position, float begin, float end, juce::Slider& slider) override
    {
        const auto r = juce::Rectangle<float>(float(x), float(y), float(width), float(height));
        const auto c = r.getCentre();
        const float radius = juce::jmin(r.getWidth(), r.getHeight()) * 0.5f - 6.0f;
        const float angle = std::lerp(begin, end, position);
        const float opacity = slider.isEnabled() ? 1.0f : 0.35f;
        g.setColour(surface.withAlpha(opacity));
        g.fillEllipse(juce::Rectangle<float>(radius * 1.64f, radius * 1.64f).withCentre(c));
        juce::Path track;
        track.addCentredArc(c.x, c.y, radius, radius, 0.0f, begin, end, true);
        const juce::PathStrokeType line(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour(border.withAlpha(opacity));
        g.strokePath(track, line);
        juce::Path value;
        value.addCentredArc(c.x, c.y, radius, radius, 0.0f, begin, angle, true);
        g.setColour(silver.withAlpha(opacity));
        g.strokePath(value, line);
        const auto needle = juce::Point<float>(std::sin(angle), -std::cos(angle)) * radius;
        g.drawLine({c + needle * 0.42f, c + needle * 0.71f}, 2.1f);
    }
};

class PitchlineEditor::ShapePlot final : public juce::Component
{
public:
    explicit ShapePlot(PitchlineProcessor& owner) : processor(owner)
    {
        setTitle("Pitch curve");
        setDescription("Draw a pitch curve. Hold Shift for fine adjustment. Double-click to reset.");
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
    }

    ~ShapePlot() override { closeGesture(); }

    void paint(juce::Graphics& g) override
    {
        roundedPanel(g, getLocalBounds().toFloat());
        caption(g, "PITCH CURVE", {19, 9, 130, 24});
        caption(g, juce::String::fromUTF8("Drag to draw  ·  Shift for fine edits  ·  Double-click to clear"),
                {getWidth() - 435, 9, 414, 24}, juce::Justification::centredRight);
        const auto plot = area();
        const float middle = plot.getCentreY();
        constexpr int ranges[] {3, 12, 24};
        const int semitones = ranges[int(processor.value("range"))];
        g.setFont(font(11.0f));
        for (int j = 0; j <= 4; ++j)
        {
            const float y = plot.getY() + plot.getHeight() * float(j) / 4.0f;
            g.setColour(j == 2 ? border : grid);
            g.drawHorizontalLine(int(y), plot.getX(), plot.getRight());
            const float amount = float(semitones) * (1.0f - float(j) * 0.5f);
            g.setColour(subtle);
            g.drawText((amount > 0.0f ? "+" : "") + juce::String(amount) + " st", 5, int(y) - 8, 49, 16,
                       juce::Justification::centredRight);
        }
        for (int i = 0; i < pitchline::pointCount; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * float(i) / float(pitchline::pointCount - 1);
            g.setColour(i % 4 == 0 ? border : grid.withAlpha(0.6f));
            g.drawVerticalLine(int(x), plot.getY(), plot.getBottom());
        }

        juce::Path line;
        const auto settings = processor.curve();
        std::array<juce::Point<float>, pitchline::pointCount> points;
        for (size_t i = 0; i < points.size(); ++i)
        {
            points[i] = {plot.getX() + plot.getWidth() * float(i) / float(points.size() - 1),
                         middle - settings[i] * plot.getHeight() * 0.5f};
            if (i == 0)
                line.startNewSubPath(points[i]);
            else
                line.lineTo(points[i]);
        }
        auto shade = line;
        shade.lineTo(plot.getRight(), middle);
        shade.lineTo(plot.getX(), middle);
        shade.closeSubPath();
        g.setGradientFill(juce::ColourGradient(silver.withAlpha(0.24f), 0.0f, plot.getY(),
                                              silver.withAlpha(0.08f), 0.0f, plot.getBottom(), false));
        g.fillPath(shade);
        g.setColour(silver);
        g.strokePath(line, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved));
        for (const auto center : points)
        {
            const auto point = juce::Rectangle<float>(7.0f, 7.0f).withCentre(center);
            g.setColour(panel);
            g.fillEllipse(point);
            g.setColour(silver);
            g.drawEllipse(point, 1.4f);
        }
        const float phaseX = plot.getX() + plot.getWidth() * processor.displayPhase.load();
        g.setColour(white.withAlpha(0.68f));
        g.drawLine(phaseX, plot.getY(), phaseX, plot.getBottom(), 1.0f);
        g.setColour(subtle);
        g.drawText("0", int(plot.getX()), getHeight() - 26, 30, 18, juce::Justification::centredLeft);
        g.drawText("1 cycle", int(plot.getRight()) - 60, getHeight() - 26, 60, 18, juce::Justification::centredRight);
        caption(g, "CYCLE POSITION", {getWidth() / 2 - 65, getHeight() - 26, 130, 18}, juce::Justification::centred);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        for (int i = 0; i < pitchline::pointCount; ++i)
            processor.state.getParameter(PitchlineProcessor::pointID(i))->beginChangeGesture();
        active = true;
        last = -1;
        if (event.getNumberOfClicks() == 1)
            mouseDrag(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!active)
            return;
        constexpr int intervals = pitchline::pointCount - 1;
        const auto plot = area();
        const auto x = std::clamp((event.position.x - plot.getX()) / plot.getWidth(), 0.0f, 1.0f);
        const int index = int(std::lround(x * intervals));
        float value = std::clamp((plot.getCentreY() - event.position.y) / (plot.getHeight() * 0.5f), -1.0f, 1.0f);
        const auto set = [&](int point, float next)
        {
            auto* param = processor.state.getParameter(PitchlineProcessor::pointID(point));
            param->setValueNotifyingHost(param->convertTo0to1(next));
        };
        if (event.mods.isShiftDown())
            value = std::lerp(last >= 0 ? lastValue : processor.curve()[size_t(index)], value, 0.18f);
        if (last >= 0 && last != index)
            for (int i = std::min(last, index); i <= std::max(last, index); ++i)
                set(i, std::lerp(lastValue, value, float(i - last) / float(index - last)));
        else
            set(index, value);
        last = index;
        lastValue = value;
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override { closeGesture(); }
    void mouseDoubleClick(const juce::MouseEvent&) override { closeGesture(); processor.setPattern(0); repaint(); }

private:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().withTrimmedLeft(64).withTrimmedRight(25)
        .withTrimmedTop(42).withTrimmedBottom(37); }
    void closeGesture()
    {
        if (active)
            for (int i = 0; i < pitchline::pointCount; ++i)
                processor.state.getParameter(PitchlineProcessor::pointID(i))->endChangeGesture();
        active = false;
    }
    PitchlineProcessor& processor;
    bool active = false;
    int last = -1;
    float lastValue = 0.0f;
};

class PitchlineEditor::ClipPlot final : public juce::Component, private juce::ScrollBar::Listener
{
public:
    explicit ClipPlot(PitchlineProcessor& owner) : processor(owner)
    {
        addAndMakeVisible(scroll);
        scroll.setAutoHide(false);
        scroll.addListener(this);
        setTitle("Clip pitch editor");
        setDescription("Drag notes vertically to retune, horizontally to move, or drag their ends to stretch.");
    }

    ~ClipPlot() override { scroll.removeListener(this); }
    void resized() override { scroll.setBounds(68, getHeight() - 20, getWidth() - 93, 11); }

    void setDocument(std::shared_ptr<const pitchline::Clip> next)
    {
        if (next == document)
            return;
        if (!document || !next || document->recording != next->recording)
        {
            selected = -1;
            start = 0.0;
            draft.reset();
        }
        document = std::move(next);
        if (document && selected >= int(document->notes.size()))
            selected = -1;
        updateScroll();
        repaint();
    }

    void setZoom(int id)
    {
        const double anchor = processor.playhead.load();
        static constexpr double seconds[] {0.0, 2.0, 5.0, 10.0, 30.0};
        zoomSpan = seconds[std::clamp(id - 1, 0, 4)];
        start = std::clamp(anchor - visibleDuration() * 0.5, 0.0, std::max(0.0, duration() - visibleDuration()));
        updateScroll();
        repaint();
    }

    const pitchline::Note* selectedNote() const
    {
        const auto* clip = current();
        return clip != nullptr && selected >= 0 && selected < int(clip->notes.size()) ? &clip->notes[size_t(selected)] : nullptr;
    }

    void resetTarget() { editSelection([](pitchline::Note& note) { note.target = -1; }); }
    void muteSelection() { editSelection([](pitchline::Note& note) { note.muted = !note.muted; }); }

    void splitAtCursor()
    {
        if (!document || processor.busy.load() || processor.correction().polyphonic)
            return;
        auto next = *document;
        const double at = processor.playhead.load();
        if (pitchline::splitNote(next, at))
        {
            selected = int(next.noteAt(at) - next.notes.data());
            processor.editClip(std::move(next), false);
        }
    }

    void paint(juce::Graphics& g) override
    {
        roundedPanel(g, getLocalBounds().toFloat());
        const auto* clip = current();
        const auto correction = processor.correction();
        const bool poly = correction.polyphonic;
        caption(g, poly ? "CLIP WAVEFORM" : "PITCH TRACE", {19, 8, 130, 23});
        if (!clip)
        {
            g.setColour(subtle);
            g.setFont(font(16.0f));
            g.drawText("Import an audio clip to begin", getLocalBounds(), juce::Justification::centred);
            return;
        }

        const auto r = pitchArea();
        const auto bounds = pitchBounds(*clip);
        const auto y = [&](float midi) { return pitchY(midi, bounds); };
        const auto x = [&](double seconds) { return timeX(seconds); };
        const auto wave = waveArea(poly);

        g.setColour(background.withAlpha(0.54f));
        g.fillRect(poly ? wave : r);
        if (!poly)
        {
            legend(g, getWidth() - 205, "Detected", subtle);
            legend(g, getWidth() - 108, "Corrected", white);
            g.setFont(font(10.0f));
            for (int midi = bounds.first; midi <= bounds.second; ++midi)
            {
                const bool octave = midi % 12 == 0;
                g.setColour(octave ? border : grid.withAlpha(0.55f));
                g.drawHorizontalLine(int(y(float(midi))), r.getX(), r.getRight());
                if (midi >= 0 && midi <= 127 && (octave || (bounds.second - bounds.first < 26 && midi % 3 == 0)))
                {
                    g.setColour(subtle);
                    g.drawText(noteName(midi), 8, int(y(float(midi))) - 8, 48, 16, juce::Justification::centredRight);
                }
            }
        }

        const double spacing = gridTime(visibleDuration());
        g.setFont(font(10.0f));
        for (double t = std::ceil(start / spacing) * spacing; t <= start + visibleDuration() + 0.0001; t += spacing)
        {
            const float tick = x(t);
            g.setColour(grid);
            g.drawVerticalLine(int(tick), r.getY(), wave.getBottom());
            g.setColour(subtle);
            g.drawText(juce::String(t, t < 10.0 ? 2 : 1) + " s", int(tick), int(wave.getBottom()) + 2, 53, 15,
                       juce::Justification::centredLeft);
        }

        {
            juce::Graphics::ScopedSaveState scope(g);
            g.reduceClipRegion(wave.getSmallestIntegerContainer());
            g.setColour(silver.withAlpha(poly ? 0.68f : 0.34f));
            const auto& bins = clip->recording->waveform;
            for (int px = int(wave.getX()); !bins.empty() && px < int(wave.getRight()); ++px)
            {
                const double time = std::clamp(xTime(float(px)), 0.0, duration());
                const double source = clip->sourceTime(time);
                const auto index = std::min(bins.size() - 1, size_t(source / duration() * double(bins.size())));
                const float amplitude = wave.getHeight() * 0.47f;
                g.drawVerticalLine(px, wave.getCentreY() - bins[index][1] * amplitude,
                                   wave.getCentreY() - bins[index][0] * amplitude);
            }
        }

        if (!poly)
        {
            juce::Graphics::ScopedSaveState scope(g);
            g.reduceClipRegion(r.getSmallestIntegerContainer().expanded(0, 2));
            for (size_t i = 0; i < clip->notes.size(); ++i)
            {
                const auto& note = clip->notes[i];
                if (note.end < start || note.start > start + visibleDuration())
                    continue;
                const bool active = int(i) == selected;
                const float target = float(pitchline::targetNote(note, correction));
                juce::Rectangle<float> box(x(note.start), y(target) - 7.0f, std::max(2.0f, x(note.end) - x(note.start)), 14.0f);
                g.setColour((active ? silver : subtle).withAlpha(note.muted ? 0.08f : active ? 0.35f : 0.19f));
                g.fillRoundedRectangle(box, 4.0f);
                g.setColour((active ? white : silver).withAlpha(note.muted ? 0.3f : active ? 0.86f : 0.44f));
                g.drawRoundedRectangle(box.reduced(0.5f), 4.0f, 1.0f);
                if (box.getWidth() >= 32.0f)
                {
                    g.setFont(font(9.0f, true));
                    g.drawText(noteName(int(target)), box.toNearestInt().withTrimmedLeft(6), juce::Justification::centredLeft);
                }
            }
            drawTraces(g, *clip, correction, bounds);
        }
        const float playheadX = x(processor.playhead.load());
        if (playheadX >= r.getX() && playheadX <= r.getRight())
        {
            g.setColour(white.withAlpha(0.74f));
            g.drawLine(playheadX, r.getY(), playheadX, wave.getBottom(), 1.0f);
            g.fillEllipse(playheadX - 2.5f, r.getY() - 2.5f, 5.0f, 5.0f);
        }
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (!document || processor.busy.load())
            return;
        const double time = std::clamp(xTime(event.position.x), 0.0, duration());
        processor.seek(time);
        const auto correction = processor.correction();
        selected = -1;
        drag = Drag::none;
        if (pitchArea().contains(event.position) && !correction.polyphonic)
        {
            cachedBounds = pitchBounds(*document);
            const auto* note = document->noteAt(time);
            if (note != nullptr && std::abs(event.position.y - pitchY(float(pitchline::targetNote(*note, correction)), cachedBounds)) < 13.0f)
            {
                selected = int(note - document->notes.data());
                const float distanceStart = std::abs(timeX(note->start) - event.position.x);
                const float distanceEnd = std::abs(timeX(note->end) - event.position.x);
                const float edge = std::min(7.0f, (timeX(note->end) - timeX(note->start)) * 0.22f);
                drag = distanceStart < edge ? Drag::left : distanceEnd < edge ? Drag::right : Drag::body;
                startingTarget = pitchline::targetNote(*note, correction);
            }
        }
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (drag == Drag::none || selected < 0 || !document || processor.busy.load())
            return;
        const auto delta = event.getOffsetFromDragStart();
        if (delta.getDistanceFromOrigin() < 4 && !draft)
            return;
        if (drag == Drag::body)
            drag = std::abs(delta.y) > std::abs(delta.x) ? Drag::pitch : Drag::time;
        draft = *document;
        auto& note = draft->notes[size_t(selected)];
        const double offset = double(delta.x) * visibleDuration() / pitchArea().getWidth();
        if (drag == Drag::pitch)
        {
            const auto semitones = double(-delta.y) * (cachedBounds.second - cachedBounds.first) / pitchArea().getHeight();
            const int pitch = std::clamp(startingTarget + int(std::lround(semitones)), 0, 127);
            if (pitch != startingTarget)
                note.target = pitch;
        }
        else
        {
            const double earliest = selected == 0 ? 0.0 : draft->notes[size_t(selected - 1)].end;
            const double latest = selected + 1 == int(draft->notes.size()) ? duration() : draft->notes[size_t(selected + 1)].start;
            const double original = note.sourceEnd - note.sourceStart;
            const double maximum = original * 4.0;
            const double minimum = std::min(note.end - note.start, std::max(pitchline::minimumNoteLength, original * 0.25));
            const double first = drag == Drag::left ? std::clamp(note.start + offset, std::max(earliest, note.end - maximum), note.end - minimum)
                                : drag == Drag::time ? note.start + offset : note.start;
            const double last = drag == Drag::right ? std::clamp(note.end + offset, note.start + minimum, std::min(latest, note.start + maximum))
                               : drag == Drag::time ? note.end + offset : note.end;
            pitchline::updateTiming(*draft, size_t(selected), first, last);
        }
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        if (draft && document && selected >= 0)
        {
            const auto& before = document->notes[size_t(selected)];
            const auto& after = draft->notes[size_t(selected)];
            const bool timing = std::abs(before.start - after.start) > 1.0e-7 || std::abs(before.end - after.end) > 1.0e-7;
            if (timing || before.target != after.target)
                processor.editClip(std::move(*draft), timing);
        }
        draft.reset();
        drag = Drag::none;
    }

    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        start = std::clamp(start - double(wheel.deltaX + wheel.deltaY) * visibleDuration(), 0.0,
                           std::max(0.0, duration() - visibleDuration()));
        updateScroll();
        repaint();
    }

private:
    enum class Drag { none, left, right, body, pitch, time };
    const pitchline::Clip* current() const { return draft ? &*draft : document.get(); }
    double duration() const { return document ? document->recording->duration() : 0.0; }
    double visibleDuration() const { return std::max(0.001, zoomSpan > 0.0 ? std::min(zoomSpan, duration()) : duration()); }
    juce::Rectangle<float> pitchArea() const { return getLocalBounds().toFloat().withTrimmedLeft(68).withTrimmedRight(26)
        .withTrimmedTop(41).withTrimmedBottom(88); }
    juce::Rectangle<float> waveArea(bool poly) const
    {
        auto r = pitchArea();
        return poly ? r.withBottom(float(getHeight() - 44)) : r.withY(r.getBottom() + 13.0f).withHeight(31.0f);
    }
    float timeX(double time) const { return pitchArea().getX() + pitchArea().getWidth() * float((time - start) / visibleDuration()); }
    double xTime(float x) const { return start + (x - pitchArea().getX()) * visibleDuration() / pitchArea().getWidth(); }
    float pitchY(float midi, std::pair<int, int> bounds) const { return pitchArea().getBottom()
        - (midi - float(bounds.first)) * pitchArea().getHeight() / float(bounds.second - bounds.first); }

    std::pair<int, int> pitchBounds(const pitchline::Clip& clip) const
    {
        if (draft)
            return cachedBounds;
        const auto correction = processor.correction();
        float lo = 128.0f, hi = 0.0f;
        for (const auto& note : clip.notes)
            if (note.end > start && note.start < start + visibleDuration())
            {
                const float target = float(pitchline::targetNote(note, correction));
                lo = std::min({lo, note.measured, target, target + correction.transpose});
                hi = std::max({hi, note.measured, target, target + correction.transpose});
            }
        if (lo > hi)
            return {54, 72};
        const int middle = int(std::lround((lo + hi) * 0.5f));
        return {std::min(middle - 6, int(std::floor(lo)) - 2), std::max(middle + 6, int(std::ceil(hi)) + 2)};
    }

    static double gridTime(double duration)
    {
        for (double step : {0.02, 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0})
            if (duration / step <= 12.0)
                return step;
        return 60.0;
    }

    static void legend(juce::Graphics& g, int x, const juce::String& label, juce::Colour colour)
    {
        g.setColour(colour);
        g.drawLine(float(x), 19.0f, float(x + 15), 19.0f, 1.8f);
        g.setFont(font(11.0f));
        g.drawText(label, x + 22, 10, 68, 18, juce::Justification::centredLeft);
    }

    void drawTraces(juce::Graphics& g, const pitchline::Clip& clip, const pitchline::Correction& correction,
                    std::pair<int, int> bounds) const
    {
        const auto r = pitchArea();
        juce::Path detected, corrected;
        bool open = false;
        for (int px = int(r.getX()); px <= int(r.getRight()); ++px)
        {
            const double time = xTime(float(px));
            const float midi = clip.recording->detectedPitch(clip.sourceTime(time));
            const auto* note = clip.noteAt(time);
            if (!std::isfinite(midi) || (note != nullptr && note->muted))
            {
                open = false;
                continue;
            }
            const float dry = pitchY(midi, bounds);
            const float wet = pitchY(midi + pitchline::pitchCorrection(clip, time, correction), bounds);
            if (open)
            {
                detected.lineTo(float(px), dry);
                corrected.lineTo(float(px), wet);
            }
            else
            {
                detected.startNewSubPath(float(px), dry);
                corrected.startNewSubPath(float(px), wet);
                open = true;
            }
        }
        g.setColour(subtle.withAlpha(0.85f));
        g.strokePath(detected, juce::PathStrokeType(1.5f));
        g.setColour(white);
        g.strokePath(corrected, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved));
    }

    void updateScroll()
    {
        scroll.setRangeLimits(0.0, std::max(visibleDuration(), duration()));
        scroll.setCurrentRange(start, visibleDuration(), juce::dontSendNotification);
        scroll.setVisible(document && visibleDuration() + 0.0001 < duration());
    }

    void scrollBarMoved(juce::ScrollBar*, double rangeStart) override { start = rangeStart; repaint(); }

    template<class Edit>
    void editSelection(Edit edit)
    {
        if (selectedNote() == nullptr || processor.busy.load() || processor.correction().polyphonic)
            return;
        auto next = *document;
        edit(next.notes[size_t(selected)]);
        processor.editClip(std::move(next), false);
    }

    PitchlineProcessor& processor;
    std::shared_ptr<const pitchline::Clip> document;
    std::optional<pitchline::Clip> draft;
    juce::ScrollBar scroll {false};
    double start = 0.0, zoomSpan = 0.0;
    int selected = -1, startingTarget = 0;
    std::pair<int, int> cachedBounds {54, 72};
    Drag drag = Drag::none;
};

void PitchlineEditor::Knob::layout(juce::Rectangle<int> area)
{
    label.setBounds(area.removeFromTop(19));
    slider.setBounds(area);
}

void PitchlineEditor::Knob::enable(bool enabled) { label.setEnabled(enabled); slider.setEnabled(enabled); }

void PitchlineEditor::Choice::layout(juce::Rectangle<int> area)
{
    label.setBounds(area.removeFromTop(20));
    box.setBounds(area.removeFromTop(32));
}

void PitchlineEditor::Choice::enable(bool enabled) { label.setEnabled(enabled); box.setEnabled(enabled); }

PitchlineEditor::PitchlineEditor(PitchlineProcessor& owner)
    : AudioProcessorEditor(owner), processor(owner), theme(std::make_unique<Theme>()),
      shapePlot(std::make_unique<ShapePlot>(owner)), clipPlot(std::make_unique<ClipPlot>(owner))
{
    setLookAndFeel(theme.get());
    setWantsKeyboardFocus(true);
    addAndMakeVisible(shapeTab);
    addAndMakeVisible(clipTab);
    shapeTab.onClick = [this] { showClip(false); };
    clipTab.onClick = [this] { showClip(true); };
    addAndMakeVisible(shapePane);
    addAndMakeVisible(clipPane);
    shapePane.addAndMakeVisible(*shapePlot);
    clipPane.addAndMakeVisible(*clipPlot);

    for (int i = 0; i < shapeNames.size(); ++i)
    {
        auto& button = shapes[size_t(i)];
        button.setButtonText(shapeNames[i]);
        button.onClick = [this, i] { processor.setPattern(i); shapePlot->repaint(); };
        shapePane.addAndMakeVisible(button);
    }
    setupChoice(shapePane, clock, "timing", "CLOCK");
    setupChoice(shapePane, cycle, "cycle", "CYCLE");
    setupChoice(shapePane, span, "range", "RANGE");
    setupChoice(shapePane, algorithm, "mode", "ALGORITHM");
    setupKnob(shapePane, shapeKnobs[0], "pitch", "PITCH", "st", 0.0);
    setupKnob(shapePane, shapeKnobs[1], "fine", "FINE", "ct", 0.0);
    setupKnob(shapePane, shapeKnobs[2], "depth", "DEPTH", "%", 100.0);
    setupKnob(shapePane, shapeKnobs[3], "smooth", "SMOOTH", "ms", 5.0);
    setupKnob(shapePane, shapeKnobs[4], "mix", "MIX", "%", 100.0);
    setupKnob(shapePane, shapeKnobs[5], "gain", "OUTPUT", "dB", 0.0);
    setupKnob(shapePane, shapeKnobs[6], "freeHz", "FREE RATE", "Hz", 2.0);
    setupKnob(shapePane, shapeKnobs[7], "formant", "FORMANT", "st", 0.0);
    setupKnob(shapePane, shapeKnobs[8], "grain", "GRAIN SIZE", "ms", 30.0);
    shapePane.addAndMakeVisible(oneShot);
    shapePane.addAndMakeVisible(shapeFormants);
    shapePane.addAndMakeVisible(restart);
    oneShotLink = std::make_unique<ButtonLink>(processor.state, "oneShot", oneShot);
    shapeFormantsLink = std::make_unique<ButtonLink>(processor.state, "shapeFormants", shapeFormants);
    restart.onClick = [this] { processor.restart.store(true); };
    oneShot.setTooltip("Play one cycle and hold the final pitch until restarted.");

    setupChoice(clipPane, clipMode, "clipMode", "PROCESSING");
    setupChoice(clipPane, key, "key", "KEY");
    setupChoice(clipPane, scale, "scale", "SCALE");
    setupChoice(clipPane, zoom, nullptr, "VIEW", {"Fit clip", "2 seconds", "5 seconds", "10 seconds", "30 seconds"});
    zoom.box.setSelectedId(1);
    zoom.box.onChange = [this] { clipPlot->setZoom(zoom.box.getSelectedId()); };
    setupKnob(clipPane, clipKnobs[0], "center", "CENTER", "%", 80.0);
    setupKnob(clipPane, clipKnobs[1], "variance", "VARIANCE", "%", 75.0);
    setupKnob(clipPane, clipKnobs[2], "edges", "EDGE ROUNDING", "ms", 28.0);
    setupKnob(clipPane, clipKnobs[3], "clipShift", "TRANSPOSE", "st", 0.0);
    clipKnobs[1].slider.setTooltip("0% flattens pitch within each note, 100% retains the original variation, higher values expand it.");
    clipKnobs[2].slider.setTooltip("Fade the correction in and out at the start and end of each note.");
    clipPane.addAndMakeVisible(clipFormants);
    clipFormantsLink = std::make_unique<ButtonLink>(processor.state, "clipFormants", clipFormants);
    for (auto* button : {&import, &play, &exportWave, &split, &muteNote, &resetPitch})
        clipPane.addAndMakeVisible(*button);
    import.onClick = [this] { chooseFile(false); };
    exportWave.onClick = [this] { chooseFile(true); };
    play.onClick = [this] { processor.togglePlayback(); };
    split.onClick = [this] { clipPlot->splitAtCursor(); };
    resetPitch.onClick = [this] { clipPlot->resetTarget(); };
    muteNote.onClick = [this] { clipPlot->muteSelection(); };
    clipPane.addAndMakeVisible(fileName);
    clipPane.addAndMakeVisible(statusText);
    clipPane.addAndMakeVisible(noteStatus);
    fileName.setColour(juce::Label::textColourId, ink);
    fileName.setFont(font(13.5f, true));
    statusText.setFont(font(11.0f));
    noteStatus.setFont(font(12.0f, true));

    setResizable(true, true);
    setResizeLimits(1050, 650, 1700, 1150);
    setSize(1172, 724);
    showClip(processor.clipView.load());
    timerCallback();
    startTimerHz(30);
}

PitchlineEditor::~PitchlineEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void PitchlineEditor::setupKnob(juce::Component& parent, Knob& knob, const char* id, const char* title,
                               const char* unit, double defaultValue)
{
    parent.addAndMakeVisible(knob.label);
    knob.label.setText(title, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setFont(font(10.5f, true));
    parent.addAndMakeVisible(knob.slider);
    knob.slider.setName(title);
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 82, 19);
    knob.link = std::make_unique<SliderLink>(processor.state, id, knob.slider);
    knob.slider.setTextValueSuffix(" " + juce::String(unit));
    knob.slider.setDoubleClickReturnValue(true, defaultValue);
}

void PitchlineEditor::setupChoice(juce::Component& parent, Choice& control, const char* id, const char* title,
                                 const juce::StringArray& items)
{
    parent.addAndMakeVisible(control.label);
    control.label.setText(title, juce::dontSendNotification);
    control.label.setFont(font(10.5f, true));
    parent.addAndMakeVisible(control.box);
    control.box.setName(title);
    if (id != nullptr)
    {
        const auto* parameter = static_cast<const juce::AudioParameterChoice*>(processor.state.getParameter(id));
        control.box.addItemList(parameter->choices, 1);
        control.link = std::make_unique<ChoiceLink>(processor.state, id, control.box);
    }
    else
        control.box.addItemList(items, 1);
}

void PitchlineEditor::showClip(bool show)
{
    const bool before = processor.clipView.exchange(show);
    if (before && !show)
        processor.playing.store(false);
    if (before != show)
        processor.updateHostDisplay(juce::AudioProcessorListener::ChangeDetails{}.withNonParameterStateChanged(true));
    shapePane.setVisible(!show);
    clipPane.setVisible(show);
    shapeTab.setToggleState(!show, juce::dontSendNotification);
    clipTab.setToggleState(show, juce::dontSendNotification);
    repaint();
}

void PitchlineEditor::chooseFile(bool save)
{
    const auto clip = processor.getClip();
    if (save && !clip)
        return;
    auto location = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    if (save)
    {
        const auto source = juce::File(juce::String::fromUTF8(clip->recording->path.c_str()));
        location = source.getSiblingFile(source.getFileNameWithoutExtension() + "-pitchline.wav");
    }
    chooser = std::make_unique<juce::FileChooser>(save ? "Export tuned audio" : "Import an audio clip", location,
                                                  save ? "*.wav" : "*.wav;*.aif;*.aiff;*.flac;*.ogg");
    const auto chooserFlags = juce::FileBrowserComponent::canSelectFiles | (save ? juce::FileBrowserComponent::saveMode
        | juce::FileBrowserComponent::warnAboutOverwriting : juce::FileBrowserComponent::openMode);
    juce::Component::SafePointer<PitchlineEditor> safe(this);
    chooser->launchAsync(chooserFlags, [safe, save](const juce::FileChooser& dialog)
    {
        if (safe == nullptr || dialog.getResult() == juce::File{})
            return;
        if (save)
            safe->processor.exportClip(dialog.getResult().withFileExtension("wav"));
        else
            safe->processor.importClip(dialog.getResult());
    });
}

bool PitchlineEditor::keyPressed(const juce::KeyPress& keyPress)
{
    if (!processor.clipView.load())
        return false;
    if (keyPress.getKeyCode() == juce::KeyPress::spaceKey)
    {
        processor.togglePlayback();
        return true;
    }
    if (keyPress.getTextCharacter() == 's')
    {
        clipPlot->splitAtCursor();
        return true;
    }
    return false;
}

void PitchlineEditor::timerCallback()
{
    const bool show = processor.clipView.load();
    if (clipPane.isVisible() != show)
        showClip(show);
    if (show)
    {
        const auto clip = processor.getClip();
        clipPlot->setDocument(clip);
        const auto active = processor.playing.load();
        const auto locked = processor.busy.load();
        const auto tuning = processor.correction();
        const auto* note = clipPlot->selectedNote();
        const double cursorTime = processor.playhead.load();
        const auto* atCursor = clip ? clip->noteAt(cursorTime) : nullptr;
        const bool canEdit = !locked && !tuning.polyphonic;
        const bool canSplit = atCursor && cursorTime - atCursor->start >= pitchline::minimumNoteLength
            && atCursor->end - cursorTime >= pitchline::minimumNoteLength;
        play.setToggleState(active, juce::dontSendNotification);
        play.setButtonText(active ? "Pause" : "Play");
        play.setEnabled(clip != nullptr);
        import.setEnabled(!locked);
        exportWave.setEnabled(clip != nullptr && !locked);
        split.setEnabled(canEdit && canSplit);
        muteNote.setEnabled(canEdit && note != nullptr);
        muteNote.setButtonText(note && note->muted ? "Unmute note" : "Mute note");
        resetPitch.setEnabled(canEdit && note != nullptr && note->target >= 0);
        key.enable(!tuning.polyphonic && tuning.scale != pitchline::Scale::chromatic);
        scale.enable(!tuning.polyphonic);
        clipFormants.setEnabled(!tuning.polyphonic);
        for (size_t i = 0; i < 3; ++i)
            clipKnobs[i].enable(!tuning.polyphonic);
        const auto name = clip ? juce::String::fromUTF8(clip->recording->name.c_str()) : juce::String("No clip loaded");
        const auto separator = juce::String::fromUTF8("  ·  ");
        fileName.setText(clip ? name + separator + juce::String(clip->recording->duration(), 2) + " s" : name,
                         juce::dontSendNotification);
        const auto status = processor.status();
        const auto hint = tuning.polyphonic ? "Transpose the full clip at its current timing and duration."
            : clip && clip->notes.empty() ? "No stable note detected. Use Polyphonic shift for chords or a full mix."
            : "Drag notes up or down to retune, left or right to move, or drag an edge to stretch.";
        statusText.setText(status.isEmpty() ? juce::String(hint) : status, juce::dontSendNotification);
        noteStatus.setText(note && !tuning.polyphonic ? noteName(pitchline::targetNote(*note, tuning)) + separator
            + juce::String(note->start, 3) + juce::String::fromUTF8("–") + juce::String(note->end, 3) + " s"
            : juce::String("NOTE EDITING"), juce::dontSendNotification);
        clipPlot->repaint();
    }
    else
    {
        const bool grain = processor.value("mode") > 0.5f;
        const int timing = int(processor.value("timing"));
        const bool hostClock = timing != 1 && processor.displayBpm.load() > 0.0;
        shapeKnobs[6].enable(!hostClock);
        shapeKnobs[7].enable(!grain);
        shapeKnobs[8].enable(grain);
        shapeFormants.setEnabled(!grain);
        oneShot.setEnabled(!hostClock || timing != 0);
        restart.setEnabled(!hostClock || timing != 0);
        cycle.enable(timing != 1);
        const auto current = processor.curve();
        for (size_t i = 0; i < shapes.size(); ++i)
        {
            const auto preset = pitchline::pattern(int(i));
            const bool matches = std::equal(current.begin(), current.end(), preset.begin(), [](float a, float b) {
                return std::abs(a - b) < 1.0e-6f;
            });
            shapes[i].setToggleState(matches, juce::dontSendNotification);
        }
        shapePlot->repaint();
    }
    repaint(0, 0, getWidth(), 76);
}

void PitchlineEditor::paint(juce::Graphics& g)
{
    g.fillAll(background);
    const int width = getWidth(), height = getHeight();
    const bool show = processor.clipView.load();
    g.setColour(header);
    g.fillRoundedRectangle(15.0f, 13.0f, float(width - 30), 59.0f, 12.0f);
    static const auto icon = juce::Drawable::createFromImageData(PitchlineBrand::icon_svg, PitchlineBrand::icon_svgSize);
    if (icon)
        icon->drawWithin(g, {30.0f, 25.0f, 35.0f, 35.0f}, juce::RectanglePlacement::centred, 1.0f);
    g.setFont(font(24.0f, true));
    g.setColour(ink);
    g.drawText("pitchline", 77, 21, 150, 41, juce::Justification::centredLeft);
    const auto tempo = processor.displayBpm.load();
    const auto readout = show ? juce::String(processor.playhead.load(), 2) + " s"
        : (tempo > 0.0 ? juce::String(tempo, 1) + " BPM   /   " : juce::String())
            + juce::String(processor.displayPitch.load(), 2) + " st";
    g.setFont(font(12.0f, true));
    g.setColour(silver);
    g.drawText(readout, width - 255, 23, 218, 38, juce::Justification::centredRight);

    if (!show)
    {
        caption(g, "STARTING POINTS", {22, 86, 160, 20});
        roundedPanel(g, {15.0f, float(height - 138), float(width - 30), 108.0f});
        caption(g, juce::String::fromUTF8("Curve values add to PITCH and FINE. The result is limited to ±24 semitones."),
                {22, height - 27, 800, 19});
    }
    else
    {
        caption(g, "AUDIO CLIP", {22, 86, 130, 20});
        roundedPanel(g, {15.0f, float(height - 138), float(width - 30), 108.0f});
    }
}

void PitchlineEditor::resized()
{
    const int width = getWidth(), height = getHeight();
    shapeTab.setBounds(width / 2 - 104, 26, 100, 33);
    clipTab.setBounds(width / 2 + 4, 26, 100, 33);
    for (auto* pane : {&shapePane, &clipPane})
        pane->setBounds(0, 80, width, height - 80);
    const int paneHeight = height - 80;
    shapePlot->setBounds(15, 76, width - 30, paneHeight - 225);
    clipPlot->setBounds(shapePlot->getBounds());

    const int patternWidth = (width - 456) / int(shapes.size());
    for (size_t i = 0; i < shapes.size(); ++i)
        shapes[i].setBounds(22 + int(i) * patternWidth, 29, std::min(patternWidth - 7, 124), 32);
    clock.layout({width - 415, 9, 137, 53});
    cycle.layout({width - 269, 9, 107, 53});
    span.layout({width - 153, 9, 131, 53});

    const int knobY = paneHeight - 131;
    const int knobWidth = (width - 282) / int(shapeKnobs.size());
    for (size_t i = 0; i < shapeKnobs.size(); ++i)
        shapeKnobs[i].layout({22 + int(i) * knobWidth, knobY, knobWidth, 89});
    algorithm.layout({width - 244, knobY, 102, 53});
    shapeFormants.setBounds(width - 244, knobY + 59, 156, 27);
    oneShot.setBounds(width - 132, knobY + 2, 109, 23);
    restart.setBounds(width - 132, knobY + 28, 107, 24);

    import.setBounds(22, 29, 114, 32);
    play.setBounds(144, 29, 76, 32);
    exportWave.setBounds(228, 29, 105, 32);
    fileName.setBounds(346, 29, width - 814, 32);
    clipMode.layout({width - 461, 9, 149, 53});
    key.layout({width - 303, 9, 59, 53});
    scale.layout({width - 235, 9, 101, 53});
    zoom.layout({width - 125, 9, 103, 53});

    const int clipWidth = (width - 520) / int(clipKnobs.size());
    for (size_t i = 0; i < clipKnobs.size(); ++i)
        clipKnobs[i].layout({23 + int(i) * clipWidth, knobY, clipWidth, 89});
    clipFormants.setBounds(width - 494, knobY + 50, 150, 30);
    noteStatus.setBounds(width - 352, knobY + 7, 315, 23);
    split.setBounds(width - 352, knobY + 44, 112, 32);
    muteNote.setBounds(width - 232, knobY + 44, 100, 32);
    resetPitch.setBounds(width - 124, knobY + 44, 101, 32);
    statusText.setBounds(18, paneHeight - 28, width - 35, 20);
}
