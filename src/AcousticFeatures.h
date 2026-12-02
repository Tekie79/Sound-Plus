#pragma once
#include "ChannelLayout.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <limits>
namespace sp
{
// M13: measured, deterministic properties of a recording. All values are computed offline on a
// background worker (never the audio thread) from the decoded source; the source is never modified.
struct AcousticFeatures
{
    static constexpr double silent = -std::numeric_limits<double>::infinity();
    double seconds = 0;
    double integratedLufs = silent; // ITU-R BS.1770-4 / EBU R128 (gated)
    double loudnessRange = 0;       // EBU Tech 3342 (LU)
    double truePeakDbtp = silent;   // 4x oversampled
    double samplePeakDbfs = silent;
    double attackMs = 0;            // 10% -> 90% of the sustained (P95) envelope level, from the start
    double decay20Ms = 0, decay40Ms = 0; // Peak -> -20 / -40 dB (or to the end)
    double centroidHz = 0, flatness = 0; // Long-term spectrum of active frames
    double loopScore = 0;           // Head/tail seam similarity, 0..1
    bool partial = false;           // Only the first 30 minutes were measured
    juce::String pcmDigest;         // "pcm2:" + SHA-256 of the whole file's interleaved PCM at native precision
                                    // + frames/rate/channels (container- and metadata-independent: the same
                                    // audio in WAV/AIFF/BWF matches). Covers the full length even when partial.
    // Coarse classes used for search words and filters.
    juce::String attackClass() const;  // hard | medium | soft
    juce::String tailClass() const;    // none | short | long
    bool loopable() const;
    juce::String tonalClass() const;   // tonal | mixed | noisy
    juce::StringArray searchWords() const;
};
// Streams the whole reader (bounded memory). `roles` gives BS.1770 channel weights (surrounds 1.41,
// LFE excluded); empty = all channels weight 1. Throws on read failure or cancellation.
// Exact-duplicate digests carry this version prefix; earlier (16-bit, capped) digests never match.
inline const juce::String pcmDigestPrefix = "pcm2:";
AcousticFeatures measureAcousticFeatures(juce::AudioFormatReader &, const juce::StringArray &roles,
                                         const std::function<bool()> &cancelled = {});
AcousticFeatures measureAcousticFeatures(const juce::File &, const juce::StringArray &roles,
                                         const std::function<bool()> &cancelled = {});
} // namespace sp
