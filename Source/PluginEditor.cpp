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
const juce::Colour gridLine {0xff303136};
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

// A note's corrected pitch including the clip transposition.
float soundingPitch(const pitchline::Note& note, const pitchline::Correction& correction)
{
    return float(pitchline::targetNote(note, correction)) + correction.transpose;
}

// Nearest note name, with the cent offset when the pitch falls between notes.
juce::String pitchName(float midi)
{
    const int nearest = int(std::lround(midi));
    const int cents = int(std::lround((midi - float(nearest)) * 100.0f));
    return noteName(nearest) + (cents == 0 ? juce::String() : (cents > 0 ? " +" : " ") + juce::String(cents) + " ct");
}

constexpr const char* audioExtensions = "wav;aif;aiff;flac;ogg";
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
        if (awaitingRender && (next != document || !processor.busy.load()))
        {
            awaitingRender = false;
            draft.reset();
            repaint();
        }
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

    // Page the view when playback runs past its right edge.
    void followPlayhead(double time, bool playing)
    {
        const double end = start + visibleDuration();
        if (playing && document && !draft && lastPlayhead >= start && lastPlayhead <= end
            && (time < start || time > end))
        {
            start = std::clamp(time, 0.0, std::max(0.0, duration() - visibleDuration()));
            updateScroll();
        }
        lastPlayhead = time;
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
            const auto status = processor.status();
            g.setColour(subtle);
            g.setFont(font(16.0f));
            const auto prompt = processor.canTransfer() ? "Transfer the track audio, import a file, or drop a clip here."
                                                       : "Import an audio file or drop it here.";
            g.drawFittedText(status.isNotEmpty() ? status : juce::String(prompt),
                             getLocalBounds().reduced(40, 0), juce::Justification::centred, 2);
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
                g.setColour(octave ? border : gridLine.withAlpha(0.55f));
                g.drawHorizontalLine(int(y(float(midi))), r.getX(), r.getRight());
                if (midi >= 0 && midi <= 127 && (octave || (bounds.second - bounds.first < 26 && midi % 3 == 0)))
                {
                    g.setColour(subtle);
                    g.drawText(noteName(midi), 8, int(y(float(midi))) - 8, 48, 16, juce::Justification::centredRight);
                }
            }
        }

        const double spacing = gridTime(visibleDuration());
        const auto timing = processor.timingGrid(*clip);
        if (!poly && timing.step > 0.0 && timing.step * r.getWidth() / visibleDuration() >= 7.0)
        {
            g.setColour(silver.withAlpha(0.22f));
            for (double t = timing.origin + std::ceil((start - timing.origin) / timing.step) * timing.step;
                 t <= start + visibleDuration(); t += timing.step)
                g.drawVerticalLine(int(x(t)), r.getY(), wave.getBottom());
        }
        g.setFont(font(10.0f));
        for (double t = std::ceil(start / spacing) * spacing; t <= start + visibleDuration() + 0.0001; t += spacing)
        {
            const float tick = x(t);
            g.setColour(gridLine);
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
            const float amplitude = wave.getHeight() * 0.47f;
            const auto bin = [&](float px)
            {
                const double time = std::clamp(xTime(px), 0.0, duration());
                const double source = poly ? time : clip->sourceTime(time);
                return std::min(bins.size() - 1, size_t(source / duration() * double(bins.size())));
            };
            for (int px = int(wave.getX()); !bins.empty() && px < int(wave.getRight()); ++px)
            {
                // Cover every bin under the pixel so the overview doesn't alias at wide views.
                auto first = bin(float(px)), last = bin(float(px + 1));
                if (first > last)
                    std::swap(first, last);
                float low = bins[first][0], high = bins[first][1];
                for (auto i = first + 1; i < last; ++i)
                {
                    low = std::min(low, bins[i][0]);
                    high = std::max(high, bins[i][1]);
                }
                g.drawVerticalLine(px, wave.getCentreY() - high * amplitude, wave.getCentreY() - low * amplitude);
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
                // Draw the note where it sounds, so it lines up with the corrected trace.
                const float target = soundingPitch(note, correction);
                juce::Rectangle<float> box(x(note.start), y(target) - 7.0f, std::max(2.0f, x(note.end) - x(note.start)), 14.0f);
                g.setColour((active ? silver : subtle).withAlpha(note.muted ? 0.08f : active ? 0.35f : 0.19f));
                g.fillRoundedRectangle(box, 4.0f);
                g.setColour((active ? white : silver).withAlpha(note.muted ? 0.3f : active ? 0.86f : 0.44f));
                g.drawRoundedRectangle(box.reduced(0.5f), 4.0f, 1.0f);
                if (box.getWidth() >= 32.0f)
                {
                    g.setFont(font(9.5f, true));
                    g.setColour((active ? white : ink).withAlpha(note.muted ? 0.35f : 0.9f));
                    g.drawText(note.muted ? noteName(int(std::lround(target))) + " (muted)" : noteName(int(std::lround(target))),
                               box.toNearestInt().withTrimmedLeft(6), juce::Justification::centredLeft);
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
            if (note != nullptr && std::abs(event.position.y - pitchY(soundingPitch(*note, correction), cachedBounds)) < 13.0f)
            {
                selected = int(note - document->notes.data());
                const float distanceStart = std::abs(timeX(note->start) - event.position.x);
                const float distanceEnd = std::abs(timeX(note->end) - event.position.x);
                const float edge = std::min(7.0f, (timeX(note->end) - timeX(note->start)) * 0.22f);
                drag = distanceStart < edge ? Drag::left : distanceEnd < edge ? Drag::right : Drag::body;
                startingTarget = pitchline::targetNote(*note, correction);
                startingNoteTarget = note->target;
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
            // Keep the displayed box under the pointer, and restore the original
            // automatic target if the drag comes back to where it started.
            note.target = pitch != startingTarget ? pitch : startingNoteTarget;
        }
        else
        {
            const double earliest = selected == 0 ? 0.0 : draft->notes[size_t(selected - 1)].end;
            const double latest = selected + 1 == int(draft->notes.size()) ? duration() : draft->notes[size_t(selected + 1)].start;
            const double original = note.sourceEnd - note.sourceStart;
            const double maximum = original * 4.0;
            const double minimum = std::min(note.end - note.start, std::max(pitchline::minimumNoteLength, original * 0.25));
            const auto grid = processor.timingGrid(*document);
            const double snappedStart = grid.snap(note.start + offset);
            const double first = drag == Drag::left ? std::clamp(snappedStart, std::max(earliest, note.end - maximum), note.end - minimum)
                              : drag == Drag::time ? snappedStart : note.start;
            const double last = drag == Drag::right ? std::clamp(grid.snap(note.end + offset), note.start + minimum, std::min(latest, note.start + maximum))
                             : drag == Drag::time ? note.end + (snappedStart - note.start) : note.end;
            pitchline::updateTiming(*draft, size_t(selected), first, last);
        }
        repaint();
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        bool rendering = false;
        if (draft && document && selected >= 0)
        {
            const auto& before = document->notes[size_t(selected)];
            const auto& after = draft->notes[size_t(selected)];
            const bool timing = std::abs(before.start - after.start) > 1.0e-7 || std::abs(before.end - after.end) > 1.0e-7;
            if (timing)
            {
                processor.editClip(*draft, true);
                // Keep showing the edit while the worker renders it, instead of snapping back.
                rendering = processor.busy.load();
            }
            else if (before.target != after.target)
                processor.editClip(std::move(*draft), false);
        }
        if (!rendering)
            draft.reset();
        awaitingRender = rendering;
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
    double start = 0.0, zoomSpan = 0.0, lastPlayhead = 0.0;
    int selected = -1, startingTarget = 0, startingNoteTarget = -1;
    std::pair<int, int> cachedBounds {54, 72};
    Drag drag = Drag::none;
    bool awaitingRender = false;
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
      clipPlot(std::make_unique<ClipPlot>(owner))
{
    setLookAndFeel(theme.get());
    setWantsKeyboardFocus(true);
    addAndMakeVisible(*clipPlot);

    setupChoice(clipMode, "clipMode", "PROCESSING");
    setupChoice(key, "key", "KEY");
    setupChoice(scale, "scale", "SCALE");
    setupChoice(grid, "grid", "TIMING GRID");
    setupChoice(zoom, nullptr, "VIEW", {"Fit clip", "2 seconds", "5 seconds", "10 seconds", "30 seconds"});
    zoom.box.setSelectedId(1);
    zoom.box.onChange = [this] { clipPlot->setZoom(zoom.box.getSelectedId()); };
    setupKnob(clipKnobs[0], "center", "CENTER", "%", 80.0);
    setupKnob(clipKnobs[1], "variance", "VARIANCE", "%", 75.0);
    setupKnob(clipKnobs[2], "edges", "EDGE ROUNDING", "ms", 28.0);
    setupKnob(clipKnobs[3], "clipShift", "TRANSPOSE", "st", 0.0);
    setupKnob(clipKnobs[4], "gridTempo", "GRID TEMPO", "BPM", 120.0);

    clipKnobs[0].slider.setTooltip("How far detected notes move toward their scale target.");
    clipKnobs[1].slider.setTooltip("0% flattens pitch within a note. 100% keeps the original variation.");
    clipKnobs[2].slider.setTooltip("How gently pitch correction bends in and out at the ends of a note.");
    clipKnobs[3].slider.setTooltip("Shift the entire clip up or down.");
    clipKnobs[4].slider.setTooltip("Set the tempo for the timing grid when the source has no DAW tempo.");
    clipMode.box.setTooltip("Auto-Tune edits vocal notes. Pitch Shift transposes the original recording.");
    grid.box.setTooltip("Snap note moves and stretches to eighth- or sixteenth-note grid lines.");
    zoom.box.setTooltip("Choose how much of the clip to show. Scroll horizontally to see more.");
    transfer.setTooltip("Transfer a prerecorded clip as your DAW plays this track.");
    import.setTooltip("Open a WAV, AIFF, FLAC or Ogg file, or drop the file onto the editor.");
    play.setTooltip("Play or pause from the cursor (Space).");
    loop.setTooltip("Repeat this clip using the same edits during audition.");
    exportWave.setTooltip("Save the edited audio as a 24-bit WAV.");
    snapNotes.setTooltip("Move note starts to the nearest grid line where there is room.");
    split.setTooltip("Split the note at the cursor (S).");
    muteNote.setTooltip("Silence or restore the selected note.");
    resetPitch.setTooltip("Return the selected note to its automatic pitch target.");

    for (auto* button : {&transfer, &import, &play, &exportWave, &snapNotes, &split, &muteNote, &resetPitch})
        addAndMakeVisible(*button);
    transfer.setVisible(processor.canTransfer());
    addAndMakeVisible(loop);
    addAndMakeVisible(clipFormants);
    loopLink = std::make_unique<ButtonLink>(processor.state, "loopClip", loop);
    clipFormantsLink = std::make_unique<ButtonLink>(processor.state, "clipFormants", clipFormants);
    transfer.onClick = [this] { processor.toggleTransfer(); timerCallback(); };
    import.onClick = [this] { chooseFile(false); };
    exportWave.onClick = [this] { chooseFile(true); };
    play.onClick = [this] { processor.togglePlayback(); };
    snapNotes.onClick = [this] { processor.quantizeNotes(); };
    split.onClick = [this] { clipPlot->splitAtCursor(); };
    resetPitch.onClick = [this] { clipPlot->resetTarget(); };
    muteNote.onClick = [this] { clipPlot->muteSelection(); };
    addAndMakeVisible(fileName);
    addAndMakeVisible(statusText);
    addAndMakeVisible(noteStatus);
    fileName.setColour(juce::Label::textColourId, ink);
    fileName.setFont(font(13.5f, true));
    statusText.setFont(font(11.0f));
    noteStatus.setFont(font(12.0f, true));

    setResizable(true, true);
    setResizeLimits(1050, 650, 1700, 1150);
    setSize(1172, 724);
    timerCallback();
    startTimerHz(30);
}


PitchlineEditor::~PitchlineEditor()
{
    stopTimer();
    // Closing the window must not leave a clip preview playing in the host.
    processor.playing.store(false);
    setLookAndFeel(nullptr);
}

void PitchlineEditor::setupKnob(Knob& knob, const char* id, const char* title,
                               const char* unit, double defaultValue)
{
    addAndMakeVisible(knob.label);
    knob.label.setText(title, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setFont(font(10.5f, true));
    addAndMakeVisible(knob.slider);
    knob.slider.setName(title);
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 82, 19);
    knob.link = std::make_unique<SliderLink>(processor.state, id, knob.slider);
    knob.slider.setTextValueSuffix(" " + juce::String(unit));
    knob.slider.setDoubleClickReturnValue(true, defaultValue);
}

void PitchlineEditor::setupChoice(Choice& control, const char* id, const char* title,
                                 const juce::StringArray& items)
{
    addAndMakeVisible(control.label);
    control.label.setText(title, juce::dontSendNotification);
    control.label.setFont(font(10.5f, true));
    addAndMakeVisible(control.box);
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

void PitchlineEditor::chooseFile(bool save)
{
    const auto clip = processor.getClip();
    if (save && !clip)
        return;
    auto location = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    if (clip && clip->placement)
    {
        // Transferred audio lives in the app-data Transfers folder under a generated
        // name, so start somewhere the user will find again instead.
        if (save)
            location = location.getChildFile(juce::File::createLegalFileName(
                juce::String::fromUTF8(clip->recording->name.c_str())) + "-pitchline.wav");
    }
    else if (clip)
    {
        // Start beside the current clip, which is usually where related audio lives.
        const auto source = juce::File(juce::String::fromUTF8(clip->recording->path.c_str()));
        if (save)
            location = source.getSiblingFile(source.getFileNameWithoutExtension() + "-pitchline.wav");
        else if (source.getParentDirectory().isDirectory())
            location = source.getParentDirectory();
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

bool PitchlineEditor::isInterestedInFileDrag(const juce::StringArray& files)
{
    return files.size() == 1 && juce::File(files[0]).hasFileExtension(audioExtensions) && !processor.busy.load();
}

void PitchlineEditor::fileDragEnter(const juce::StringArray&, int, int) { dropping = true; repaint(); }
void PitchlineEditor::fileDragExit(const juce::StringArray&) { dropping = false; repaint(); }

void PitchlineEditor::filesDropped(const juce::StringArray& files, int, int)
{
    dropping = false;
    if (isInterestedInFileDrag(files))
        processor.importClip(juce::File(files[0]));
    repaint();
}

void PitchlineEditor::paintOverChildren(juce::Graphics& g)
{
    if (!dropping)
        return;
    const auto area = clipPlot->getBounds().toFloat();
    g.setColour(background.withAlpha(0.72f));
    g.fillRoundedRectangle(area, 12.0f);
    g.setColour(white.withAlpha(0.8f));
    g.drawRoundedRectangle(area.reduced(1.5f), 12.0f, 2.0f);
    g.setFont(font(17.0f, true));
    g.drawText("Drop to import audio", area.toNearestInt(), juce::Justification::centred);
}

bool PitchlineEditor::keyPressed(const juce::KeyPress& keyPress)
{
    // Leave shortcuts such as Ctrl+S and Ctrl+Space to the host.
    const auto mods = keyPress.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown())
        return false;
    if (keyPress.getKeyCode() == juce::KeyPress::spaceKey && play.isEnabled())
    {
        processor.togglePlayback();
        return true;
    }
    if (keyPress.getTextCharacter() == 's' || keyPress.getTextCharacter() == 'S')
    {
        clipPlot->splitAtCursor();
        return true;
    }
    return false;
}

void PitchlineEditor::timerCallback()
{
    const auto clip = processor.getClip();
    clipPlot->setDocument(clip);
    const bool active = processor.playing.load();
    const bool linked = processor.hostPlayback.load();
    const bool locked = processor.busy.load();
    const auto transferState = processor.transferState();
    using Transfer = PitchlineProcessor::TransferState;
    const auto tuning = processor.correction();
    const auto* note = clipPlot->selectedNote();
    const auto cursorTime = processor.playhead.load();
    clipPlot->followPlayhead(cursorTime, active || linked);
    const auto* atCursor = clip ? clip->noteAt(cursorTime) : nullptr;
    const bool vocal = !tuning.polyphonic;
    const bool canEdit = !locked && vocal;
    const bool canSnap = processor.value("grid") > 0.0f;
    const bool canSplit = atCursor && cursorTime - atCursor->start >= pitchline::minimumNoteLength
        && atCursor->end - cursorTime >= pitchline::minimumNoteLength;
    play.setToggleState(active, juce::dontSendNotification);
    play.setButtonText(active ? "Pause" : "Play");
    play.setEnabled(clip != nullptr && !linked && transferState == Transfer::idle);
    transfer.setButtonText(transferState == Transfer::recording ? "Finish transfer"
                           : transferState == Transfer::armed ? "Cancel transfer" : "Transfer track");
    transfer.setEnabled(!locked || transferState == Transfer::recording || transferState == Transfer::armed);
    import.setEnabled(!locked);
    exportWave.setEnabled(clip != nullptr && !locked);
    key.setVisible(vocal);
    key.enable(vocal && tuning.scale != pitchline::Scale::chromatic);
    scale.setVisible(vocal);
    grid.setVisible(vocal);
    grid.enable(canEdit);
    snapNotes.setVisible(vocal);
    snapNotes.setEnabled(canEdit && canSnap && clip && !clip->notes.empty());
    split.setVisible(vocal);
    split.setEnabled(canEdit && canSplit);
    muteNote.setVisible(vocal);
    muteNote.setEnabled(canEdit && note != nullptr);
    muteNote.setButtonText(note && note->muted ? "Unmute note" : "Mute note");
    resetPitch.setVisible(vocal);
    resetPitch.setEnabled(canEdit && note != nullptr && note->target >= 0);
    clipFormants.setVisible(vocal);
    for (size_t i = 0; i < 3; ++i)
        clipKnobs[i].setVisible(vocal);
    const bool capturedTempo = clip && clip->placement && clip->placement->bpm > 0.0;
    clipKnobs[4].setVisible(vocal && !capturedTempo);
    clipKnobs[4].enable(canEdit && canSnap);
    noteStatus.setVisible(vocal && clip != nullptr);

    const auto separator = juce::String::fromUTF8(" · ");
    const auto name = clip ? juce::String::fromUTF8(clip->recording->name.c_str()) : juce::String();
    fileName.setText(clip ? name + separator + juce::String(clip->recording->duration(), 2) + " s" : name,
                     juce::dontSendNotification);
    auto status = processor.status();
    if (transferState == Transfer::recording)
        status = "Transferring track audio. Stop the DAW or click Finish transfer.";
    if (status.isEmpty() && clip)
        status = tuning.polyphonic ? "Transpose the full recording while keeping its original timing."
            : clip->notes.empty() ? "No stable notes detected. Choose Pitch Shift for chords or a full mix."
            : "Drag notes up or down to retune, left or right to move, or drag an edge to stretch.";
    if (vocal && capturedTempo && canSnap && !locked)
        status += separator + juce::String(clip->placement->bpm, 1) + " BPM at transfer";
    statusText.setText(status, juce::dontSendNotification);
    noteStatus.setText(note && vocal ? pitchName(soundingPitch(*note, tuning)) + separator
        + juce::String(note->start, 3) + juce::String::fromUTF8("–") + juce::String(note->end, 3) + " s"
        : juce::String(), juce::dontSendNotification);
    if (vocal != showingVocal)
    {
        showingVocal = vocal;
        resized();
    }
    clipPlot->repaint();
    repaint(0, 0, getWidth(), 76);
}

void PitchlineEditor::paint(juce::Graphics& g)
{
    g.fillAll(background);
    const int width = getWidth(), height = getHeight();
    g.setColour(header);
    g.fillRoundedRectangle(15.0f, 13.0f, float(width - 30), 59.0f, 12.0f);
    static const auto icon = juce::Drawable::createFromImageData(PitchlineBrand::icon_svg, PitchlineBrand::icon_svgSize);
    if (icon)
        icon->drawWithin(g, {30.0f, 25.0f, 35.0f, 35.0f}, juce::RectanglePlacement::centred, 1.0f);
    g.setFont(font(24.0f, true));
    g.setColour(ink);
    g.drawText("pitchline", 77, 21, 150, 41, juce::Justification::centredLeft);
    g.setFont(font(12.0f, true));
    g.setColour(silver);
    g.drawText(juce::String(processor.playhead.load(), 2) + " s", width - 160, 23, 121, 38,
               juce::Justification::centredRight);
    roundedPanel(g, {15.0f, float(height - 143), float(width - 30), 113.0f});
}

void PitchlineEditor::resized()
{
    const int width = getWidth(), height = getHeight();
    clipPlot->setBounds(15, 150, width - 30, height - 306);

    int x = 22;
    const auto addButton = [&](juce::Button& button, int buttonWidth)
    {
        button.setBounds(x, 102, buttonWidth, 32);
        x += buttonWidth + 8;
    };
    if (processor.canTransfer())
        addButton(transfer, 115);
    addButton(import, 106);
    addButton(play, 68);
    addButton(loop, 63);
    addButton(exportWave, 101);
    fileName.setBounds(x + 4, 102, width - 422 - x, 32);
    clipMode.layout({width - 416, 82, 122, 54});
    key.layout({width - 285, 82, 57, 54});
    scale.layout({width - 219, 82, 88, 54});
    zoom.layout({width - 122, 82, 100, 54});

    const int knobY = height - 135;
    const int knobWidth = (width - 544) / int(clipKnobs.size());
    for (size_t i = 0; i < clipKnobs.size(); ++i)
        clipKnobs[i].layout({23 + int(i) * knobWidth, knobY, knobWidth, 93});
    if (!showingVocal)
        clipKnobs[3].layout({23, knobY, knobWidth, 93});
    grid.layout({width - 512, knobY, 85, 52});
    snapNotes.setBounds(width - 418, knobY + 20, 87, 32);
    clipFormants.setBounds(width - 512, knobY + 59, 155, 27);
    noteStatus.setBounds(width - 313, knobY + 7, 286, 23);
    split.setBounds(width - 313, knobY + 43, 110, 32);
    muteNote.setBounds(width - 195, knobY + 43, 86, 32);
    resetPitch.setBounds(width - 101, knobY + 43, 80, 32);
    statusText.setBounds(18, height - 27, width - 35, 20);
}
