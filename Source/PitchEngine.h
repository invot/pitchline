#pragma once

#include <array>
#include <memory>
#include <optional>

namespace pitchline
{
constexpr int pointCount = 17;
using Curve = std::array<float, pointCount>;
enum class Mode { spectral, grain };

struct Settings
{
    Curve curve {};
    Mode mode = Mode::spectral;
    float range = 12.0f;
    float pitch = 0.0f;
    float depth = 1.0f;
    float mix = 1.0f;
    float smoothMs = 5.0f;
    float gain = 1.0f;
    float formant = 0.0f;
    float grainMs = 30.0f;
    bool preserveFormants = false;
};

struct Clock
{
    std::optional<double> hostPhase;
    double step = 0.0;
    bool restart = false;
    bool oneShot = false;
};

float curveAt(const Curve&, double phase) noexcept;
Curve pattern(int index) noexcept;

class PitchEngine
{
public:
    PitchEngine();
    ~PitchEngine();

    void prepare(double sampleRate, int channels);
    void reset();
    void process(float* const* channels, int count, const Settings&, const Clock& = {});
    int latency() const noexcept;
    double phase() const noexcept;
    float pitch() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
