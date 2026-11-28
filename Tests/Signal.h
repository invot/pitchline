#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace fixture
{
constexpr double rate = 48000.0;

inline std::vector<float> phrase()
{
    struct Syllable { double start, end, note; };
    constexpr Syllable notes[] {{0.13, 0.56, 62.32}, {0.70, 1.14, 64.58}, {1.25, 1.72, 65.13},
        {1.83, 2.36, 67.43}, {2.46, 2.97, 65.53}, {3.10, 3.88, 62.48}};
    std::vector<float> audio(size_t(rate * 4.0));
    for (const auto& note : notes)
    {
        double phase = 0.0;
        for (int i = int(note.start * rate); i < int(note.end * rate); ++i)
        {
            const double t = i / rate - note.start;
            const double settle = -0.52 * std::exp(-t * 16.0);
            const double vibrato = 0.32 * std::sin(2.0 * std::numbers::pi * 5.4 * t);
            const double hz = 440.0 * std::exp2((note.note + settle + vibrato - 69.0) / 12.0);
            phase += 2.0 * std::numbers::pi * hz / rate;
            const double envelope = std::clamp(std::min(t / 0.035, (note.end - i / rate) / 0.055), 0.0, 1.0);
            audio[size_t(i)] = float(0.43 * envelope * (0.68 * std::sin(phase) + 0.22 * std::sin(phase * 2.0)
                                                       + 0.10 * std::sin(phase * 3.0)));
        }
    }
    return audio;
}

inline std::vector<float> chords()
{
    constexpr int notes[][3] {{48, 55, 64}, {45, 52, 60}, {41, 48, 57}, {43, 50, 59}};
    std::vector<float> audio(size_t(rate * 4.0));
    for (int bar = 0; bar < 4; ++bar)
        for (int i = 0; i < int(rate); ++i)
        {
            const double time = i / rate;
            const double envelope = std::min(1.0, time * 35.0) * std::clamp((0.98 - time) * 14.0, 0.0, 1.0);
            double combined = 0.0;
            for (const int note : notes[bar])
            {
                const double pitch = 440.0 * std::exp2((note - 69) / 12.0);
                const double phase = 2.0 * std::numbers::pi * pitch * time;
                combined += 0.18 * std::sin(phase) + 0.035 * std::sin(2.0 * phase);
            }
            audio[size_t(bar * int(rate) + i)] = float(combined * envelope);
        }
    return audio;
}

inline double frequency(const float* samples, int from, int to, double sampleRate = rate)
{
    double first = 0.0, last = 0.0;
    int n = 0;
    for (int i = from + 1; i < to; ++i)
        if (samples[i - 1] <= 0.0f && samples[i] > 0.0f)
        {
            last = i - double(samples[i]) / double(samples[i] - samples[i - 1]);
            if (n++ == 0)
                first = last;
        }
    return n > 1 ? double(n - 1) * sampleRate / (last - first) : 0.0;
}
}
