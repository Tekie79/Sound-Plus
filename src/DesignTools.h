#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <vector>
namespace sp::tools
{
// M16 offline sound-design tools. Pure functions on buffers: no file I/O, no audio-thread use.
// Every tool returns new audio; sources are never modified. Rates are the buffer's sample rate.
using Buffer = juce::AudioBuffer<float>;

// --- Impact stacker -------------------------------------------------------------------------
// Onset (fractional sample) of a transient: first crossing of 20% of the peak of a 0.25 ms
// smoothed |x| envelope, refined by linear interpolation. -1 when silent.
double onsetSample(const Buffer &, double rate);
// Sample offsets that move each layer so its onset lines up with the first layer's onset.
std::vector<int64_t> alignmentOffsets(const std::vector<double> &onsets);

// --- Doppler pass-by --------------------------------------------------------------------------
struct PassBy
{
    double speed = 30;          // m/s along a straight line
    double closest = 5;         // m, perpendicular distance at closest approach
    double passTime = 2.5;      // s into the output when the source is closest
    double seconds = 5;         // output length
    double speedOfSound = 343;  // m/s
};
// Stereo output: variable delay r/c (cubic interpolation), 1/r gain normalised to 1 at closest,
// distance-dependent air absorption (one-pole low-pass), equal-power pan by bearing. The (mono-summed)
// source loops if shorter than needed.
Buffer dopplerPassBy(const Buffer &source, double rate, const PassBy &);

// --- Ambience loop builder --------------------------------------------------------------------
// Seamless loop: drops the first `crossfadeSeconds` and equal-power crossfades the end into them, so
// the last sample flows into the first. `repeats` > 1 also returns a long-form bed of N loops.
Buffer seamlessLoop(const Buffer &source, double rate, double crossfadeSeconds, int repeats = 1);

// --- Stereo to 5.1 upmix ----------------------------------------------------------------------
// L R C LFE Ls Rs. Centre = centreAmount·(L+R)/2; surrounds = decorrelated (all-pass) side signal;
// fronts are corrected so the ITU fold-down (Lo = L + .707C + .707Ls, Ro = R + .707C + .707Rs)
// reproduces the source exactly. LFE is silent unless lfeAmount > 0 (excluded from fold-down).
Buffer upmixTo51(const Buffer &stereo, double rate, double centreAmount = 0.5, double surroundAmount = 0.6,
                 double lfeAmount = 0);
Buffer foldDown51(const Buffer &surround);

// --- Time and pitch -----------------------------------------------------------------------------
// Phase vocoder (4096/1024, phase-locked to peaks): length × factor, pitch kept. factor 0.25–4.
Buffer timeStretch(const Buffer &, double rate, double factor);
// Pitch by semitones (−24…+24) at the same length: stretch then resample.
Buffer pitchShift(const Buffer &, double rate, double semitones);
// Tape stop (or start): the last `seconds` slow to a halt with a quadratic speed ramp; pitch falls.
Buffer tapeStop(const Buffer &, double rate, double seconds, bool start = false);

// --- Spectral / modulation ----------------------------------------------------------------------
// Reverse-reverb swell: a reversed reverb tail of `decaySeconds` that rises into the dry sound.
// The dry signal starts at sample round(decaySeconds·rate) of the output.
Buffer reverseReverb(const Buffer &, double rate, double decaySeconds, double wet = 0.7, uint32_t seed = 1);
// Cross-synthesis: the carrier's spectrum shaped by the modulator's smoothed spectral envelope.
Buffer crossSynthesis(const Buffer &carrier, const Buffer &modulator, double rate);
// Single-sideband frequency shift (analytic signal): every component moves by `hz`.
Buffer frequencyShift(const Buffer &, double rate, double hz);
// Ring modulation with a sine carrier, mixed with the dry signal.
Buffer ringModulate(const Buffer &, double rate, double carrierHz, double mix = 1.0);
} // namespace sp::tools
