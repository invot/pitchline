#pragma once

#include "PitchEngine.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace pitchline
{
using Samples = std::array<std::vector<float>, 2>;

struct Note
{
    double sourceStart = 0.0;
    double sourceEnd = 0.0;
    double start = 0.0;
    double end = 0.0;
    float measured = 60.0f;
    int target = -1;
    bool muted = false;
};

struct Recording
{
    Samples audio;
    std::vector<float> trace; // MIDI note, or NaN when no fundamental was detected.
    std::vector<Note> notes;
    std::vector<std::array<float, 2>> waveform;
    std::string path;
    std::string name;
    double rate = 48000.0;
    int channels = 1;

    double duration() const noexcept;
    float detectedPitch(double sourceSeconds) const noexcept;
};

struct Placement
{
    double start = 0.0;
    double bpm = 0.0;
    double ppq = 0.0;
};

struct Clip
{
    std::shared_ptr<const Recording> recording;
    std::vector<Note> notes;
    std::shared_ptr<const Samples> retimed;
    std::optional<Placement> placement;

    const Note* noteAt(double seconds) const noexcept;
    double sourceTime(double seconds) const noexcept;
    float sample(int channel, double seconds, bool useTimingEdits = true) const noexcept;
};

struct TimingGrid
{
    double step = 0.0;
    double origin = 0.0;
    double snap(double time) const noexcept;
};

enum class Scale { chromatic, major, minor };
struct Correction
{
    float center = 0.8f;
    float variance = 0.75f;
    float edgeMs = 28.0f;
    float transpose = 0.0f;
    int key = 0;
    Scale scale = Scale::chromatic;
    bool polyphonic = false;
    bool preserveFormants = true;
};

constexpr double traceStep = 0.01;
constexpr double minimumNoteLength = 0.025;
constexpr double waveformRate = 400.0; // Waveform overview bins per second, at least 2048 in total.
void analyze(Recording&);
int targetNote(const Note&, const Correction&) noexcept;
float pitchCorrection(const Clip&, double seconds, const Correction&) noexcept;
bool splitNote(Clip&, double seconds);
bool updateTiming(Clip&, size_t note, double start, double end);
bool quantizeTiming(Clip&, const TimingGrid&);
bool validNotes(const Clip&) noexcept;
void renderTiming(Clip&);

class ClipVoice
{
public:
    void prepare(double rate, int channels);
    void start(double seconds);
    void render(const Clip&, const Correction&, float* const* destination, int count, bool loop = false);
    int latency() const noexcept { return engine.latency(); }
    double audiblePosition() const noexcept { return double(std::max(startFrame, frame - latency())) / rate; }

private:
    PitchEngine engine;
    double rate = 48000.0;
    int64_t frame = 0;
    int64_t startFrame = 0;
    int channels = 1;
    int countdown = 0;
    float shift = 0.0f;
};
}
