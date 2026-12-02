#pragma once
#include "Catalog.h"
#include "DesignTools.h"
#include <map>
namespace sp
{
// M16 design-tool job boundary (review 15500f5, SP-01 and SP-06). Kept free of UI and session state so
// the identity checks, preflight limits and output writing are directly testable.

// One source clip read by a tool, captured on the message thread when the job starts.
struct ToolInput
{
    juce::String role, clipId, trackId, name;
    Asset asset;                  // The clip's saved source identity (path, size, mtime, inode, rate, layout).
    int64_t first = 0, last = 0;  // Source sample range.
    int64_t placement = 0;        // Design-timeline position.
};
// Reads the range only when the file still matches the saved asset: same size, modification time and
// inode before and after the read; same rate, channel count and length from the reader; range in bounds.
// Throws a user-readable reason otherwise. Sources longer than `maxSeconds` are refused.
tools::Buffer readToolInput(const ToolInput &, double &rate, double maxSeconds = 600);
// Identity recorded in provenance for each verified input.
juce::var toolInputIdentity(const ToolInput &, double rate);

// Output and peak-memory estimate for a tool run, from checked 64-bit arithmetic.
struct ToolEstimate
{
    int64_t frames = 0;   // Output frames (including repeats).
    int channels = 0;
    int64_t bytes = 0;    // Peak in-memory working set (inputs, intermediates, one output cycle).
    int repeats = 1;      // Loop cycles written by streaming; the buffer holds one cycle.
    int64_t fileBytes() const { return frames * channels * 4 + 4096; }
};
constexpr int64_t maxToolFrames = 2147483647; // Signed 32-bit frame range of the audio buffers and writers.
// Throws when output or intermediate frames exceed maxToolFrames or arithmetic would overflow.
ToolEstimate estimateTool(const juce::String &tool, const std::map<juce::String, double> &params, int64_t frames,
                          int channels, double rate, int64_t secondFrames = 0, int secondChannels = 0);
// Designs are at most one hour long (validateDesign). Throws before any work when the result, placed at
// `placement` (design samples), would end past that limit; for loops the message names the most repeats
// that fit.
constexpr double maxDesignSeconds = 3600;
void checkDesignFit(const ToolEstimate &, double sourceRate, double designRate, int64_t placement);
// Shared budget for all running design-tool jobs: a quarter of physical memory, 512 MiB … 4 GiB.
int64_t toolMemoryBudget();
// Process-wide reservation against the budget. `ok()` is false when the job would exceed the budget
// together with jobs already running; the reservation is released on destruction.
class ToolMemoryReservation
{
  public:
    explicit ToolMemoryReservation(int64_t bytes, int64_t budget = toolMemoryBudget());
    ~ToolMemoryReservation();
    ToolMemoryReservation(const ToolMemoryReservation &) = delete;
    ToolMemoryReservation &operator=(const ToolMemoryReservation &) = delete;
    bool ok() const { return held > 0; }
    static int64_t reserved();

  private:
    int64_t held = 0;
};

// Writes `audio` (repeated `repeats` times by streaming) as 32-bit float WAV, never overwriting, plus a
// JSON provenance sidecar listing every verified input. Checks free disk space first; removes partial
// output on failure. 6-channel audio is written with the 5.1 mask.
juce::File writeToolResult(const tools::Buffer &audio, double rate, int repeats, const juce::File &folder,
                           const juce::String &baseName, const juce::String &tool,
                           const std::map<juce::String, double> &params, const juce::Array<juce::var> &inputs);
// Removes a rendered file and its sidecar (used when a render is refused before placement).
void discardToolResult(const juce::File &);
} // namespace sp
