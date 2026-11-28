#pragma once

#include "PitchEngine.h"
#include <algorithm>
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

struct Clip
{
    std::shared_ptr<const Recording> recording;
    std::vector<Note> notes;
    std::shared_ptr<const Samples> retimed;

    const Note* noteAt(double seconds) const noexcept;
    double sourceTime(double seconds) const noexcept;
    float sample(int channel, double seconds) const noexcept;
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
void analyze(Recording&);
int targetNote(const Note&, const Correction&) noexcept;
float pitchCorrection(const Clip&, double seconds, const Correction&) noexcept;
bool splitNote(Clip&, double seconds);
bool updateTiming(Clip&, size_t note, double start, double end);
bool validNotes(const Clip&) noexcept;
void renderTiming(Clip&);

class ClipVoice
{
public:
    void prepare(double rate, int channels);
    void start(double seconds);
    void render(const Clip&, const Correction&, float* const* destination, int count);
    int latency() const noexcept { return engine.latency(); }
    double readPosition() const noexcept { return position; }
    double audiblePosition() const noexcept { return std::max(startTime, position - latency() / rate); }

private:
    PitchEngine engine;
    double rate = 48000.0;
    double position = 0.0;
    double startTime = 0.0;
    int channels = 1;
    int countdown = 0;
    float shift = 0.0f;
};
}
