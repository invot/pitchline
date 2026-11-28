#include "Clip.h"
#include "Signal.h"
#include <iostream>

namespace
{
int failures = 0;

void check(bool passed, const char* label)
{
    std::cout << (passed ? "PASS " : "FAIL ") << label << '\n';
    failures += !passed;
}

std::vector<float> render(pitchline::Settings settings, int blockSize, double phaseStep = 0.0)
{
    pitchline::PitchEngine engine;
    engine.prepare(fixture::rate, 1);
    std::vector<float> audio(size_t(fixture::rate), 0.0f);
    for (size_t i = 0; i < audio.size(); ++i)
        audio[i] = float(0.25 * std::sin(2.0 * std::numbers::pi * 220.0 * double(i) / fixture::rate));
    for (int offset = 0; offset < int(audio.size()); offset += blockSize)
    {
        float* data[] {audio.data() + offset};
        engine.process(data, std::min(blockSize, int(audio.size()) - offset), settings, {{}, phaseStep});
    }
    return audio;
}

double amplitude(const std::vector<float>& samples, double frequency)
{
    double sine = 0.0, cosine = 0.0;
    constexpr int first = 16000, last = 38000;
    for (int i = first; i < last; ++i)
    {
        const double phase = 2.0 * std::numbers::pi * frequency * i / fixture::rate;
        sine += samples[size_t(i)] * std::sin(phase);
        cosine += samples[size_t(i)] * std::cos(phase);
    }
    return 2.0 * std::hypot(sine, cosine) / (last - first);
}

void checkClipAudio()
{
    auto recording = std::make_shared<pitchline::Recording>();
    recording->audio[0] = fixture::chords();
    auto muted = std::make_shared<pitchline::Samples>();
    (*muted)[0].resize(recording->audio[0].size());
    pitchline::Clip clip {recording, {{0.0, 1.0, 0.0, 1.0, 60.0f, 60, true}}, muted, {}};
    pitchline::ClipVoice voice;
    voice.prepare(fixture::rate, 1);
    pitchline::Correction correction;
    correction.polyphonic = true;
    correction.transpose = 12.0f;
    std::vector<float> output(size_t(fixture::rate), 0.0f);
    float* channels[] {output.data()};
    voice.render(clip, correction, channels, int(output.size()));
    for (int note : {48, 55, 64})
    {
        const double source = 440.0 * std::exp2((note - 69) / 12.0);
        double shift = 0.0;
        for (int delta = -4; delta <= 4; ++delta)
            shift = std::max(shift, amplitude(output, source * 2.0 + delta));
        check(shift > 0.025 && shift > 5.0 * amplitude(output, source), "each chord tone shifts an octave");
    }
}

double energy(const std::vector<float>& samples, double from, double to)
{
    double sum = 0.0;
    for (auto i = size_t(from * fixture::rate); i < size_t(to * fixture::rate); ++i)
        sum += double(samples[i]) * samples[i];
    return sum;
}

void checkGapAudio()
{
    // An unvoiced burst, like a consonant, sits in the short gap between two notes.
    auto recording = std::make_shared<pitchline::Recording>();
    recording->audio[0].assign(size_t(fixture::rate * 1.2), 0.0f);
    auto& audio = recording->audio[0];
    for (auto i = size_t(0.1 * fixture::rate); i < size_t(0.8 * fixture::rate); ++i)
        audio[i] = float(0.3 * std::sin(2.0 * std::numbers::pi * 220.0 * double(i) / fixture::rate));
    unsigned noise = 1;
    for (auto i = size_t(0.40 * fixture::rate); i < size_t(0.43 * fixture::rate); ++i)
    {
        noise = noise * 1664525u + 1013904223u;
        audio[i] = float(int(noise >> 9) - (1 << 22)) / float(1 << 22) * 0.3f;
    }
    pitchline::Clip clip {recording, {{0.1, 0.4, 0.1, 0.4, 57.0f}, {0.43, 0.8, 0.43, 0.8, 57.0f}}, {}, {}};
    const double original = energy(audio, 0.40, 0.43);

    // Moving the second note stretches the 30 ms gap past the stretcher's ratio limit.
    clip.notes[1].start = 0.65;
    clip.notes[1].end = 1.02;
    pitchline::renderTiming(clip);
    check(clip.retimed && energy((*clip.retimed)[0], 0.40, 0.65) > 0.5 * original,
          "a heavily stretched gap keeps its unvoiced audio");

    // A gap shorter than the stretcher can prime on keeps its audio when it is widened.
    clip.notes = {{0.1, 0.4, 0.1, 0.4, 57.0f}, {0.403, 0.8, 0.403, 0.8, 57.0f}};
    const double sliver = energy(audio, 0.400, 0.403);
    clip.notes[1].start = 0.42;
    clip.notes[1].end = 0.817;
    pitchline::renderTiming(clip);
    check(clip.retimed && energy((*clip.retimed)[0], 0.40, 0.42) > 0.5 * sliver,
          "a very short gap keeps its audio when widened");
}
}

int main()
{
    pitchline::PitchEngine engine;
    for (const double rate : {8000.0, 44100.0, 48000.0, 96000.0, 192000.0})
    {
        engine.prepare(rate, 2);
        const int delay = engine.latency();
        std::vector<float> left(size_t(delay + 20)), right(left.size());
        left[0] = 0.75f;
        right[0] = -0.5f;
        float* data[] {left.data(), right.data()};
        engine.process(data, int(left.size()), {});
        check(left[size_t(delay)] == 0.75f && right[size_t(delay)] == -0.5f
              && left[size_t(delay - 1)] == 0.0f, "neutral stereo is sample-exact at the reported latency");
    }
    engine.reset();
    std::array<float, 16> zeros {};
    float* silence[] {zeros.data(), zeros.data()};
    engine.process(silence, int(zeros.size()), {}, {{}, 0.01, true, false});
    check(std::abs(engine.phase() - 0.16) < 1.0e-9, "restart and sample clock");

    pitchline::Settings settings;
    settings.pitch = 12.0f;
    auto up = render(settings, 271);
    const double shifted = fixture::frequency(up.data(), 20000, 45000);
    std::cout << "Spectral octave " << shifted << " Hz\n";
    check(std::abs(shifted - 440.0) < 8.0, "spectral octave transposition");
    settings.mode = pitchline::Mode::grain;
    settings.pitch = -12.0f;
    auto down = render(settings, 127);
    const double grain = fixture::frequency(down.data(), 20000, 45000);
    std::cout << "Grain octave " << grain << " Hz\n";
    check(std::abs(grain - 110.0) < 18.0, "granular octave transposition");
    settings.mode = pitchline::Mode::spectral;
    settings.pitch = 0.0f;
    settings.range = 3.0f;
    settings.curve = pitchline::pattern(4);
    const auto a = render(settings, 17, 0.00004);
    const auto b = render(settings, 512, 0.00004);
    float error = 0.0f;
    for (size_t i = 0; i < a.size(); ++i)
        error = std::max(error, std::abs(a[i] - b[i]));
    check(error < 2.0e-5f, "modulation is independent of host block size");

    auto recording = std::make_shared<pitchline::Recording>();
    recording->audio[0] = fixture::phrase();
    pitchline::analyze(*recording);
    check(recording->notes.size() == 6, "detector finds all six voiced notes in a phrase");
    check(std::abs(recording->detectedPitch(0.30) - 62.32f) < 0.52f, "detected pitch follows the original vocal-like signal");
    check(!std::isfinite(recording->detectedPitch(0.65)), "silent gaps stay unvoiced");
    pitchline::Clip clip {recording, recording->notes, {}, {}};
    if (clip.notes.size() < 2)
        return 1;
    pitchline::Correction correction;
    correction.center = 1.0f;
    correction.variance = 0.0f;
    const double middle = (clip.notes[0].start + clip.notes[0].end) * 0.5;
    const float fixed = pitchline::pitchCorrection(clip, middle, correction) + recording->detectedPitch(middle);
    check(std::abs(fixed - float(pitchline::targetNote(clip.notes[0], correction))) < 0.01f, "full centering and flat variance land on the target pitch");
    check(std::abs(pitchline::pitchCorrection(clip, clip.notes[0].start, correction)) < 1.0e-6f, "edge rounding eases the correction in");
    correction.variance = 2.0f;
    const float detected = recording->detectedPitch(middle);
    const float expanded = pitchline::pitchCorrection(clip, middle, correction) + detected;
    check(std::abs(expanded - fixed - 2.0f * (detected - clip.notes[0].measured)) < 1.0e-4f, "variance above unity expands deviation");
    correction.polyphonic = true;
    correction.transpose = 5.0f;
    check(pitchline::pitchCorrection(clip, middle, correction) == 5.0f, "polyphonic mode uses whole-clip transposition");
    auto quantized = clip;
    quantized.notes = {{0.22, 0.28, 0.22, 0.28, 60.0f}, {0.30, 0.35, 0.30, 0.35, 63.0f},
                       {0.58, 0.65, 0.58, 0.65, 65.0f}};
    check(pitchline::quantizeTiming(quantized, {0.125, 0.0}) && pitchline::validNotes(quantized)
          && std::abs(quantized.notes[0].start - 0.22) < 1.0e-7
          && std::abs(quantized.notes[2].start - 0.625) < 1.0e-7
          && std::abs(quantized.notes[2].end - 0.695) < 1.0e-7,
          "timing quantization preserves note lengths and avoids overlaps");
    check(pitchline::splitNote(clip, middle) && pitchline::validNotes(clip) && clip.notes.size() == 7,
          "a split preserves ordered source and timeline spans");
    const auto second = clip.notes[1];
    check(pitchline::updateTiming(clip, 1, second.start, second.end + 0.06), "the note end can be retimed");
    pitchline::renderTiming(clip);
    check(clip.retimed && (*clip.retimed)[0].size() == recording->audio[0].size(), "retiming renders and preserves the clip length");
    if (clip.retimed)
    {
        const auto& stretched = (*clip.retimed)[0];
        const double originalFrequency = fixture::frequency(recording->audio[0].data(), int(0.36 * fixture::rate), int(0.49 * fixture::rate));
        const double movedFrequency = fixture::frequency(stretched.data(), int(0.36 * fixture::rate), int(0.49 * fixture::rate));
        check(std::abs(originalFrequency - movedFrequency) < 12.0 && movedFrequency > 150.0, "stretching keeps the note's pitch");
    }
    checkClipAudio();
    checkGapAudio();
    return failures == 0 ? 0 : 1;
}
