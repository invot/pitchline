#include "Clip.h"
#include "signalsmith-stretch.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace pitchline
{
namespace
{
constexpr float unvoiced = std::numeric_limits<float>::quiet_NaN();

double mapTime(double time, double from, double to, double sourceFrom, double sourceTo) noexcept
{
    return to > from ? std::lerp(sourceFrom, sourceTo, std::clamp((time - from) / (to - from), 0.0, 1.0))
                     : sourceFrom;
}

float midiFromWindow(const std::vector<float>& mono, int midpoint)
{
    // YIN difference function and cumulative mean normalization, at 8 kHz.
    constexpr int analysisRate = 8000;
    constexpr int window = 320;
    constexpr int longestLag = analysisRate / 55;
    constexpr int shortestLag = analysisRate / 1050;
    std::array<float, window + longestLag> input {};
    const int offset = midpoint - int(input.size()) / 2;
    for (int i = 0; i < int(input.size()); ++i)
        if (offset + i >= 0 && offset + i < int(mono.size()))
            input[size_t(i)] = mono[size_t(offset + i)];

    float mean = 0.0f;
    float energy = 0.0f;
    for (float value : input)
    {
        mean += value;
        energy += value * value;
    }
    mean /= float(input.size());
    if (energy / float(input.size()) - mean * mean < 0.000003f)
        return unvoiced;

    std::array<float, longestLag + 1> difference {};
    difference[0] = 1.0f;
    float total = 0.0f;
    for (int lag = 1; lag <= longestLag; ++lag)
    {
        float sum = 0.0f;
        for (int j = 0; j < window; ++j)
        {
            const float delta = input[size_t(j)] - input[size_t(j + lag)];
            sum += delta * delta;
        }
        total += sum;
        difference[size_t(lag)] = total > 1.0e-9f ? sum * float(lag) / total : 1.0f;
    }

    int best = shortestLag;
    for (int lag = shortestLag; lag <= longestLag; ++lag)
    {
        if (difference[size_t(lag)] < difference[size_t(best)])
            best = lag;
        if (difference[size_t(lag)] < 0.16f)
        {
            best = lag;
            while (best < longestLag && difference[size_t(best + 1)] < difference[size_t(best)])
                ++best;
            break;
        }
    }
    if (difference[size_t(best)] > 0.25f)
        return unvoiced;

    float period = float(best);
    if (best > shortestLag && best < longestLag)
    {
        const float left = difference[size_t(best - 1)];
        const float center = difference[size_t(best)];
        const float right = difference[size_t(best + 1)];
        const float curvature = left - 2.0f * center + right;
        if (curvature > 1.0e-6f)
            period += std::clamp(0.5f * (left - right) / curvature, -0.5f, 0.5f);
    }
    return 69.0f + 12.0f * std::log2(float(analysisRate) / (period * 440.0f));
}

float medianPitch(const Recording& recording, double from, double to, float fallback)
{
    const auto begin = size_t(std::max(0.0, std::ceil(from / traceStep)));
    const auto end = std::min(recording.trace.size(), size_t(std::ceil(to / traceStep)));
    std::vector<float> pitches;
    for (auto i = begin; i < end; ++i)
        if (std::isfinite(recording.trace[i]))
            pitches.push_back(recording.trace[i]);
    if (pitches.empty())
        return fallback;
    const auto middle = pitches.begin() + std::ptrdiff_t(pitches.size() / 2);
    std::nth_element(pitches.begin(), middle, pitches.end());
    return *middle;
}

void identifyNotes(Recording& recording)
{
    recording.notes.clear();
    const auto& trace = recording.trace;
    const auto append = [&](size_t begin, size_t end)
    {
        const double start = std::max(0.0, (double(begin) - 0.5) * traceStep);
        const double finish = std::min(recording.duration(), (double(end) - 0.5) * traceStep);
        if (finish - start >= 0.045)
            recording.notes.push_back({start, finish, start, finish, medianPitch(recording, start, finish, 60.0f)});
    };

    size_t begin = 0;
    while (begin < trace.size())
    {
        if (!std::isfinite(trace[begin]))
        {
            ++begin;
            continue;
        }
        float center = trace[begin];
        size_t end = begin + 1;
        while (end < trace.size() && std::isfinite(trace[end]))
        {
            const float delta = trace[end] - center;
            if (end - begin >= 5 && std::abs(delta) >= 0.88f && end + 2 < trace.size())
            {
                const float sign = delta > 0.0f ? 1.0f : -1.0f;
                if ((trace[end + 1] - center) * sign > 0.8f && (trace[end + 2] - center) * sign > 0.8f)
                    break;
            }
            center += 0.035f * delta;
            ++end;
        }
        append(begin, end);
        begin = end;
    }
}
}

double Recording::duration() const noexcept { return double(audio[0].size()) / rate; }

float Recording::detectedPitch(double sourceSeconds) const noexcept
{
    if (trace.empty())
        return unvoiced;
    const auto location = std::clamp(sourceSeconds / traceStep, 0.0, double(trace.size() - 1));
    const auto index = size_t(location);
    const float first = trace[index];
    const float next = trace[std::min(trace.size() - 1, index + 1)];
    if (std::isfinite(first) && std::isfinite(next))
        return std::lerp(first, next, float(location - double(index)));
    return location - double(index) < 0.5 ? first : next;
}

void analyze(Recording& recording)
{
    constexpr double analysisRate = 8000.0;
    const auto& left = recording.audio[0];
    const auto& right = recording.audio[size_t(recording.channels - 1)];
    double leftEnergy = 0.0;
    double rightEnergy = 0.0;
    for (size_t i = 0; i < left.size(); i += 16)
    {
        leftEnergy += double(left[i]) * left[i];
        rightEnergy += double(right[i]) * right[i];
    }
    const auto& input = rightEnergy > leftEnergy ? right : left;
    std::vector<float> mono(size_t(std::ceil(recording.duration() * analysisRate)));
    const double stride = recording.rate / analysisRate;
    size_t cursor = 0;
    float lowPass = 0.0f;
    const float alpha = float(-std::expm1(-2.0 * std::numbers::pi * 1800.0 / recording.rate));
    for (size_t i = 0; i < mono.size(); ++i)
    {
        const auto next = std::min(input.size(), size_t(std::floor(double(i + 1) * stride)));
        while (cursor < next)
            lowPass += alpha * (input[cursor++] - lowPass);
        mono[i] = lowPass;
    }

    recording.trace.resize(size_t(std::ceil(recording.duration() / traceStep)));
    for (size_t i = 0; i < recording.trace.size(); ++i)
        recording.trace[i] = midiFromWindow(mono, int(i * 80));
    identifyNotes(recording);

    // Fine enough to draw a few seconds of a long clip across the editor width.
    const size_t bins = std::min(left.size(), std::max(size_t(2048), size_t(recording.duration() * waveformRate)));
    recording.waveform.resize(bins);
    for (size_t bin = 0; bin < bins; ++bin)
    {
        float low = 0.0f;
        float high = 0.0f;
        for (size_t i = bin * left.size() / bins; i < (bin + 1) * left.size() / bins; ++i)
        {
            low = std::min({low, left[i], right[i]});
            high = std::max({high, left[i], right[i]});
        }
        recording.waveform[bin] = {low, high};
    }
}

const Note* Clip::noteAt(double seconds) const noexcept
{
    const auto it = std::upper_bound(notes.begin(), notes.end(), seconds,
        [](double time, const Note& note) { return time < note.end; });
    return it != notes.end() && seconds >= it->start ? &*it : nullptr;
}

double Clip::sourceTime(double seconds) const noexcept
{
    const auto it = std::upper_bound(notes.begin(), notes.end(), seconds,
        [](double time, const Note& note) { return time < note.end; });
    if (it != notes.end() && seconds >= it->start)
        return mapTime(seconds, it->start, it->end, it->sourceStart, it->sourceEnd);
    const auto* previous = it == notes.begin() ? nullptr : &*std::prev(it);
    return mapTime(seconds, previous ? previous->end : 0.0, it == notes.end() ? recording->duration() : it->start,
                   previous ? previous->sourceEnd : 0.0, it == notes.end() ? recording->duration() : it->sourceStart);
}

float Clip::sample(int channel, double seconds, bool useTimingEdits) const noexcept
{
    const auto& buffer = (useTimingEdits && retimed ? *retimed : recording->audio)
        [size_t(std::min(channel, recording->channels - 1))];
    const double index = seconds * recording->rate;
    if (index < 0.0 || index >= double(buffer.size()))
        return 0.0f;
    const auto i = size_t(index);
    return std::lerp(buffer[i], i + 1 < buffer.size() ? buffer[i + 1] : 0.0f, float(index - double(i)));
}

double TimingGrid::snap(double time) const noexcept
{
    return step > 0.0 ? origin + std::round((time - origin) / step) * step : time;
}

int targetNote(const Note& note, const Correction& settings) noexcept
{
    if (note.target >= 0)
        return note.target;
    constexpr std::array<int, 3> masks {0xfff, 0xab5, 0x5ad};
    const int mask = masks[size_t(settings.scale)];
    const int center = int(std::lround(note.measured));
    float distance = 100.0f;
    int best = center;
    for (int key = center - 3; key <= center + 3; ++key)
    {
        const int pitchClass = (key - settings.key + 120) % 12;
        const float goal = std::abs(float(key) - note.measured);
        if ((mask & (1 << pitchClass)) != 0 && goal < distance)
        {
            best = key;
            distance = goal;
        }
    }
    return best;
}

float pitchCorrection(const Clip& clip, double seconds, const Correction& settings) noexcept
{
    const auto* note = settings.polyphonic ? nullptr : clip.noteAt(seconds);
    if (note == nullptr)
        return settings.transpose;
    const float detected = clip.recording->detectedPitch(clip.sourceTime(seconds));
    const float variance = std::isfinite(detected) ? (settings.variance - 1.0f) * (detected - note->measured) : 0.0f;
    const float centering = (float(targetNote(*note, settings)) - note->measured) * (note->target >= 0 ? 1.0f : settings.center);
    const double edge = std::min((note->end - note->start) * 0.5, double(settings.edgeMs) / 1000.0);
    const double fraction = edge > 0.0 ? std::clamp(std::min(seconds - note->start, note->end - seconds) / edge, 0.0, 1.0) : 1.0;
    const float envelope = float(fraction * fraction * (3.0 - 2.0 * fraction));
    return std::clamp(settings.transpose + envelope * (centering + variance), -24.0f, 24.0f);
}

bool splitNote(Clip& clip, double seconds)
{
    const auto* note = clip.noteAt(seconds);
    if (note == nullptr || seconds - note->start < minimumNoteLength || note->end - seconds < minimumNoteLength)
        return false;
    const double source = clip.sourceTime(seconds);
    if (source - note->sourceStart < minimumNoteLength || note->sourceEnd - source < minimumNoteLength)
        return false;
    const size_t index = size_t(note - clip.notes.data());
    Note tail = *note;
    tail.start = seconds;
    tail.sourceStart = source;
    auto& first = clip.notes[index];
    first.end = seconds;
    first.sourceEnd = source;
    first.measured = medianPitch(*clip.recording, first.sourceStart, first.sourceEnd, first.measured);
    tail.measured = medianPitch(*clip.recording, tail.sourceStart, tail.sourceEnd, tail.measured);
    clip.notes.insert(clip.notes.begin() + std::ptrdiff_t(index + 1), tail);
    return true;
}

bool updateTiming(Clip& clip, size_t index, double start, double end)
{
    if (index >= clip.notes.size() || !std::isfinite(start) || !std::isfinite(end))
        return false;
    auto& note = clip.notes[index];
    const double lower = index > 0 ? clip.notes[index - 1].end : 0.0;
    const double upper = index + 1 < clip.notes.size() ? clip.notes[index + 1].start : clip.recording->duration();
    const double original = note.sourceEnd - note.sourceStart;
    const double maximum = std::min(upper - lower, original * 4.0);
    const double minimum = std::min(maximum, std::max(minimumNoteLength, original * 0.25));
    const double width = std::clamp(end - start, minimum, maximum);
    const double nextStart = std::clamp(start, lower, std::max(lower, upper - width));
    if (std::abs(note.start - nextStart) < 1.0e-7 && std::abs(note.end - (nextStart + width)) < 1.0e-7)
        return false;
    note.start = nextStart;
    note.end = nextStart + width;
    return true;
}

bool quantizeTiming(Clip& clip, const TimingGrid& grid)
{
    if (grid.step <= 0.0)
        return false;

    bool changed = false;
    const auto moveTowardsGrid = [&](size_t index, bool moveEarlier)
    {
        auto& note = clip.notes[index];
        const auto start = grid.snap(note.start);
        const auto delta = start - note.start;
        if (std::abs(delta) <= 1.0e-7 || (delta < 0.0) != moveEarlier)
            return;

        const auto lower = index == 0 ? 0.0 : clip.notes[index - 1].end;
        const auto upper = index + 1 == clip.notes.size() ? clip.recording->duration() : clip.notes[index + 1].start;
        if (start >= lower - 1.0e-7 && note.end + delta <= upper + 1.0e-7)
            changed |= updateTiming(clip, index, start, note.end + delta);
    };

    // Move notes that can make room for their neighbours first.
    for (size_t i = 0; i < clip.notes.size(); ++i)
        moveTowardsGrid(i, true);
    for (size_t i = clip.notes.size(); i > 0; --i)
        moveTowardsGrid(i - 1, false);
    return changed;
}

bool validNotes(const Clip& clip) noexcept
{
    double lastSource = 0.0;
    double lastEnd = 0.0;
    const double limit = clip.recording->duration() + 1.0e-7;
    for (const auto& note : clip.notes)
    {
        if (!(note.sourceStart >= lastSource - 1.0e-7 && note.sourceEnd > note.sourceStart && note.sourceEnd <= limit
              && note.start >= lastEnd - 1.0e-7 && note.end > note.start && note.end <= limit
              && note.measured >= 0.0f && note.measured <= 127.0f && note.target >= -1 && note.target <= 127))
            return false;
        lastSource = note.sourceEnd;
        lastEnd = note.end;
    }
    return true;
}

void renderTiming(Clip& clip)
{
    clip.retimed.reset();
    if (std::none_of(clip.notes.begin(), clip.notes.end(), [](const Note& note) {
        return std::abs(note.start - note.sourceStart) > 0.00001 || std::abs(note.end - note.sourceEnd) > 0.00001;
    }))
        return;

    const auto& source = *clip.recording;
    auto output = std::make_shared<Samples>();
    const int count = int(source.audio[0].size());
    for (int ch = 0; ch < source.channels; ++ch)
        (*output)[size_t(ch)].resize(size_t(count));

    signalsmith::stretch::SignalsmithStretch<float> stretch {29};
    const int window = int(std::lround(source.rate * 0.033));
    stretch.configure(source.channels, window, window / 4);
    const auto index = [&](double seconds) { return std::clamp(int(std::lround(seconds * source.rate)), 0, count); };
    const auto renderRegion = [&](double from, double to, double start, double end)
    {
        const int inputStart = index(from), inputCount = index(to) - inputStart;
        const int outputStart = index(start), outputCount = index(end) - outputStart;
        if (inputCount == 0 || outputCount == 0)
            return;

        std::array<const float*, 2> input {};
        std::array<float*, 2> destination {};
        for (int ch = 0; ch < source.channels; ++ch)
        {
            input[size_t(ch)] = source.audio[size_t(ch)].data() + inputStart;
            destination[size_t(ch)] = (*output)[size_t(ch)].data() + outputStart;
        }
        if (inputCount == outputCount)
        {
            for (int ch = 0; ch < source.channels; ++ch)
                std::copy_n(input[size_t(ch)], inputCount, destination[size_t(ch)]);
            return;
        }

        // When the region can't be stretched, keep its audio rather than leaving silence:
        // the first half stays with the preceding note and the second half leads into
        // the next one, so breaths and consonants survive large moves.
        const auto keepEnds = [&]
        {
            const int kept = std::min(inputCount, outputCount);
            const int head = kept / 2, tail = kept - head;
            const int fade = std::max(1, std::min(int(source.rate * 0.002), head / 4));
            for (int ch = 0; ch < source.channels; ++ch)
            {
                const auto* from = input[size_t(ch)];
                auto* to = destination[size_t(ch)];
                for (int i = 0; i < head; ++i)
                    to[i] = from[i] * std::min(1.0f, float(head - i) / float(fade));
                for (int i = 0; i < tail; ++i)
                    to[outputCount - tail + i] = from[inputCount - tail + i] * std::min(1.0f, float(i + 1) / float(fade));
            }
        };

        // Surround short regions with enough context for the stretcher to prime.
        const double ratio = double(outputCount) / inputCount;
        const int pad = std::max(window, int(std::ceil(window / ratio)));
        const double paddedOutput = outputCount + 2.0 * pad * ratio;
        if (inputCount < window / 6 || paddedOutput > outputCount + 12.0 * window)
        {
            keepEnds();
            return;
        }
        const int outPad = int(std::lround(pad * ratio));
        Samples padded, changed;
        std::array<float*, 2> paddedInput {}, paddedResult {};
        for (int ch = 0; ch < source.channels; ++ch)
        {
            const auto channel = size_t(ch);
            padded[channel].resize(size_t(inputCount + 2 * pad));
            changed[channel].resize(size_t(outputCount + 2 * outPad));
            for (int i = std::max(0, pad - inputStart); i < std::min(inputCount + 2 * pad, count + pad - inputStart); ++i)
                padded[channel][size_t(i)] = source.audio[channel][size_t(inputStart + i - pad)];
            paddedInput[channel] = padded[channel].data();
            paddedResult[channel] = changed[channel].data();
        }
        stretch.reset();
        if (stretch.exact(paddedInput, inputCount + 2 * pad, paddedResult, outputCount + 2 * outPad))
            for (int ch = 0; ch < source.channels; ++ch)
            {
                const int edge = std::min(outputCount / 2, int(source.rate * 0.002));
                for (int i = 0; i < outputCount; ++i)
                {
                    const float fade = edge > 0 ? std::min(1.0f, float(std::min(i, outputCount - 1 - i)) / float(edge)) : 1.0f;
                    destination[size_t(ch)][i] = paddedResult[size_t(ch)][outPad + i] * fade;
                }
            }
        else
            keepEnds();
    };

    double sourceEnd = 0.0, end = 0.0;
    for (const auto& note : clip.notes)
    {
        renderRegion(sourceEnd, note.sourceStart, end, note.start);
        renderRegion(note.sourceStart, note.sourceEnd, note.start, note.end);
        sourceEnd = note.sourceEnd;
        end = note.end;
    }
    renderRegion(sourceEnd, source.duration(), end, source.duration());
    clip.retimed = std::move(output);
}

void ClipVoice::prepare(double sampleRate, int count)
{
    rate = sampleRate;
    channels = count;
    engine.prepare(rate, count);
    start(0.0);
}

void ClipVoice::start(double seconds)
{
    frame = startFrame = std::llround(seconds * rate);
    countdown = 0;
    engine.reset();
}

void ClipVoice::render(const Clip& clip, const Correction& correction, float* const* destination, int count, bool loop)
{
    Settings settings;
    settings.smoothMs = 2.0f;
    settings.preserveFormants = correction.preserveFormants && !correction.polyphonic;
    const auto clipFrames = std::max<int64_t>(1, std::llround(clip.recording->duration() * rate));
    for (int offset = 0; offset < count;)
    {
        const auto sourceFrame = loop ? frame % clipFrames : frame;
        const double sourceTime = double(sourceFrame) / rate;
        const int untilWrap = loop ? int(std::min<int64_t>(count + 1, clipFrames - sourceFrame)) : count;
        if (countdown == 0)
        {
            countdown = 32;
            shift = pitchCorrection(clip, sourceTime, correction);
        }
        settings.pitch = shift;
        const int chunk = std::min({count - offset, countdown, untilWrap});
        std::array<float*, 2> output {};
        for (int ch = 0; ch < channels; ++ch)
            output[size_t(ch)] = destination[ch] + offset;
        for (int i = 0; i < chunk; ++i)
        {
            const double time = double(sourceFrame + i) / rate;
            const auto* note = correction.polyphonic ? nullptr : clip.noteAt(time);
            float gain = 1.0f;
            if (note != nullptr && note->muted)
                gain = 1.0f - float(std::clamp(200.0 * std::min(time - note->start, note->end - time), 0.0, 1.0));
            if (channels == 1 && clip.recording->channels == 2)
                output[0][i] = (clip.sample(0, time, !correction.polyphonic)
                                + clip.sample(1, time, !correction.polyphonic)) * (0.5f * gain);
            else
                for (int ch = 0; ch < channels; ++ch)
                    output[size_t(ch)][i] = clip.sample(ch, time, !correction.polyphonic) * gain;
        }
        engine.process(output.data(), chunk, settings);
        offset += chunk;
        frame += chunk;
        countdown = chunk == untilWrap && loop ? 0 : countdown - chunk;
    }
}
}
