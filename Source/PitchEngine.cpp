#include "PitchEngine.h"
#include "signalsmith-stretch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace pitchline
{
namespace
{
constexpr int controlStep = 64;
constexpr float pi = std::numbers::pi_v<float>;

double wrap(double position) noexcept
{
    return position - std::floor(position);
}

float coefficient(double sampleRate, float ms) noexcept
{
    return ms <= 0.0f ? 1.0f : float(-std::expm1(-1000.0 / (sampleRate * ms)));
}
}

float curveAt(const Curve& curve, double phase) noexcept
{
    const double position = std::clamp(phase, 0.0, 1.0) * (pointCount - 1);
    const auto index = std::min(int(position), pointCount - 2);
    return std::lerp(curve[size_t(index)], curve[size_t(index + 1)], float(position - index));
}

Curve pattern(int index) noexcept
{
    Curve result {};
    for (int i = 0; i < pointCount; ++i)
    {
        const float phase = float(i) / float(pointCount - 1);
        switch (index)
        {
            case 1: result[size_t(i)] = std::cos(2.0f * pi * phase) * -0.5f + 0.5f; break;
            case 2: result[size_t(i)] = phase <= 0.75f ? -1.0f + 2.0f * phase / 0.75f : 1.0f; break;
            case 3: result[size_t(i)] = phase < 0.5f ? -1.0f : 0.0f; break;
            case 4: result[size_t(i)] = std::sin(4.0f * pi * phase) * 0.4f; break;
            default: break;
        }
    }
    return result;
}

struct PitchEngine::Impl
{
    signalsmith::stretch::SignalsmithStretch<float> stretch {17};
    std::array<std::vector<float>, 2> history;
    std::array<std::array<float, controlStep>, 2> spectral {};
    double rate = 48000.0;
    double phase = 0.0;
    double grainPhase = 0.0;
    int channels = 0;
    int delay = 0;
    int write = 0;
    int ringSize = 0;
    int countdown = 0;
    float smoothPitch = 0.0f;
    float wetSpectral = 0.0f;
    float wetGrain = 0.0f;
    float modeBlend = 0.0f;
    float currentMix = 1.0f;
    float currentGain = 1.0f;
    float grainLength = 0.0f;
    bool initialized = false;

    float read(int channel, float samplesBack) const noexcept
    {
        const auto& buffer = history[size_t(channel)];
        const int whole = int(samplesBack);
        const int index = (write + ringSize - whole) % ringSize;
        const int next = (index + ringSize - 1) % ringSize;
        return std::lerp(buffer[size_t(index)], buffer[size_t(next)], samplesBack - float(whole));
    }
};

PitchEngine::PitchEngine() : impl(std::make_unique<Impl>()) {}
PitchEngine::~PitchEngine() = default;

void PitchEngine::prepare(double sampleRate, int channels)
{
    auto& p = *impl;
    p.rate = std::clamp(sampleRate, 8000.0, 384000.0);
    p.channels = std::clamp(channels, 1, 2);
    const int window = int(std::lround(p.rate * 0.046));
    p.stretch.configure(p.channels, window, window / 4);
    p.delay = p.stretch.inputLatency() + p.stretch.outputLatency();
    p.ringSize = p.delay * 2 + 8;
    for (auto& buffer : p.history)
        buffer.assign(size_t(p.ringSize), 0.0f);
    reset();
}

void PitchEngine::reset()
{
    auto& p = *impl;
    if (p.channels == 0)
        return;
    p.stretch.reset();
    for (auto& buffer : p.history)
        std::fill(buffer.begin(), buffer.end(), 0.0f);
    p.write = p.countdown = 0;
    p.phase = p.grainPhase = 0.0;
    p.wetSpectral = p.wetGrain = 0.0f;
    p.initialized = false;
}

void PitchEngine::process(float* const* audio, int count, const Settings& settings, const Clock& clock)
{
    auto& p = *impl;
    if (p.channels == 0 || count <= 0)
        return;

    if (clock.hostPhase)
        p.phase = wrap(*clock.hostPhase);
    else if (clock.restart)
        p.phase = 0.0;
    else if (!clock.oneShot)
        p.phase = wrap(p.phase);

    const auto targetPitch = [&](double phase) {
        return std::clamp(settings.pitch + settings.range * settings.depth * curveAt(settings.curve, phase),
                          -24.0f, 24.0f);
    };
    const float targetMode = settings.mode == Mode::grain ? 1.0f : 0.0f;
    const float targetGrain = std::clamp(settings.grainMs * float(p.rate * 0.001), 8.0f,
                                         float(2 * (p.delay - 4)));
    if (!p.initialized)
    {
        p.initialized = true;
        p.smoothPitch = targetPitch(p.phase);
        p.currentMix = settings.mix;
        p.currentGain = settings.gain;
        p.grainLength = targetGrain;
        p.modeBlend = targetMode;
    }

    const float pitchSlew = coefficient(p.rate, settings.smoothMs);
    const float fastSlew = coefficient(p.rate, 3.0f);
    const float controlSlew = coefficient(p.rate, 12.0f);
    const bool oneShot = clock.oneShot && !clock.hostPhase;
    float* input[2] {};
    float* output[2] {p.spectral[0].data(), p.spectral[1].data()};
    for (int offset = 0; offset < count;)
    {
        if (p.countdown == 0)
        {
            p.countdown = controlStep;
            p.stretch.setTransposeSemitones(p.smoothPitch);
            p.stretch.setFormantSemitones(settings.formant, settings.preserveFormants);
        }
        const int length = std::min(count - offset, p.countdown);
        for (int ch = 0; ch < p.channels; ++ch)
            input[ch] = audio[ch] + offset;
        p.stretch.process(input, length, output, length);

        for (int i = 0; i < length; ++i)
        {
            p.smoothPitch += pitchSlew * (targetPitch(p.phase) - p.smoothPitch);
            p.currentMix += fastSlew * (settings.mix - p.currentMix);
            p.currentGain += fastSlew * (settings.gain - p.currentGain);
            p.modeBlend += controlSlew * (targetMode - p.modeBlend);
            p.grainLength += controlSlew * (targetGrain - p.grainLength);

            const float grainActivity = std::min(1.0f, 10.0f * std::abs(p.smoothPitch));
            const float spectralActivity = std::max(grainActivity, std::min(1.0f, 10.0f * std::abs(settings.formant)));
            p.wetGrain += fastSlew * (grainActivity - p.wetGrain);
            p.wetSpectral += fastSlew * (spectralActivity - p.wetSpectral);
            const double otherPhase = wrap(p.grainPhase + 0.5);
            const float firstDelay = float(p.delay) + float(p.grainPhase - 0.5) * p.grainLength;
            const float secondDelay = float(p.delay) + float(otherPhase - 0.5) * p.grainLength;
            const float weight = 0.5f - 0.5f * std::cos(2.0f * pi * float(p.grainPhase));

            for (int ch = 0; ch < p.channels; ++ch)
            {
                p.history[size_t(ch)][size_t(p.write)] = input[ch][i];
                const float dry = p.read(ch, float(p.delay));
                const float grain = std::lerp(p.read(ch, secondDelay), p.read(ch, firstDelay), weight);
                const float a = std::lerp(dry, output[ch][i], p.wetSpectral);
                const float b = std::lerp(dry, grain, p.wetGrain);
                input[ch][i] = std::lerp(dry, std::lerp(a, b, p.modeBlend), p.currentMix) * p.currentGain;
            }
            if (++p.write == p.ringSize)
                p.write = 0;
            p.grainPhase = wrap(p.grainPhase + (1.0 - std::exp2(double(p.smoothPitch) / 12.0)) / p.grainLength);
            p.phase = oneShot ? std::min(1.0, p.phase + clock.step) : wrap(p.phase + clock.step);
        }
        p.countdown -= length;
        offset += length;
    }
}

int PitchEngine::latency() const noexcept { return impl->delay; }
double PitchEngine::phase() const noexcept { return impl->phase; }
float PitchEngine::pitch() const noexcept { return impl->smoothPitch; }
}
