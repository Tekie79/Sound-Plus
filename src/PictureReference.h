#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include <functional>
#include <memory>
#include <vector>
namespace sp
{
// M12: picture reference via AVFoundation. Nothing here runs on the audio thread; inspection and
// analysis are blocking calls meant for background workers, the view is message-thread only.
struct PictureInfo
{
    bool valid = false;
    juce::String error;
    int64_t fpsNum = 0, fpsDen = 1; // From the video track's frame duration (e.g. 24000/1001).
    int width = 0, height = 0;
    double seconds = 0;
    int64_t frames = 0;
    bool hasTimecode = false, dropFrame = false;
    int64_t firstFrame = 0; // Timecode track's first frame number (0 when absent).
};
PictureInfo inspectPicture(const juce::File &);

// Per-frame features and detector output for spotting.
struct PictureEvent
{
    juce::String kind; // "cut" | "hit"
    int64_t frame = 0; // Picture frame index from the first video frame.
    float score = 0;
};
struct PictureAnalysis
{
    int64_t frames = 0;
    // One value per frame (index 0 = 0): histogram change vs previous frame, change between two frames
    // after and two before (persists for a cut, not for a flash), and mean absolute luma difference.
    std::vector<float> cutScore, persistScore, hitScore;
    std::vector<PictureEvent> events;
};
// Decodes the video track (hardware decoder, downsampled grid) and detects cuts (histogram change
// with an adaptive threshold and minimum shot length) and hits (motion-energy / flash spikes away
// from cuts, minimum spacing). Throws on unreadable media or cancellation.
PictureAnalysis analysePicture(const juce::File &, const std::function<bool()> &cancelled,
                               const std::function<void(double)> &progress = {});
// Pure detector over precomputed features (exposed for tests and tuning).
std::vector<PictureEvent> detectPictureEvents(const std::vector<float> &cutScore, const std::vector<float> &persistScore,
                                              const std::vector<float> &hitScore);

// AVPlayerLayer-backed view. Seek is frame-exact when requested; playback rate is adjustable for
// drift correction by the caller.
class PictureView final : public juce::Component
{
  public:
    PictureView();
    ~PictureView() override;
    bool open(const juce::File &);
    void close();
    bool ready() const;
    void seek(double seconds, bool exact);
    void setRate(float rate); // 0 = paused.
    double currentSeconds() const;
    void resized() override;
    void paint(juce::Graphics &) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    juce::NSViewComponent host;
};
} // namespace sp
