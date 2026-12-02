// M13 regressions: measured properties against published references (EBU Tech 3341/3342 loudness,
// true peak), envelope timing, spectral class, loop seam and PCM digest identity.
#include "AcousticFeatures.h"
#include <iostream>
#include <random>
namespace
{
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
// In-memory reader so references are exact (no file quantisation).
struct BufferReader final : juce::AudioFormatReader
{
    juce::AudioBuffer<float> data;
    BufferReader(juce::AudioBuffer<float> buffer, double rate)
        : AudioFormatReader(nullptr, "memory"), data(std::move(buffer))
    {
        sampleRate = rate;
        numChannels = (unsigned)data.getNumChannels();
        lengthInSamples = data.getNumSamples();
        bitsPerSample = 32;
        usesFloatingPointData = true;
    }
    bool readSamples(int *const *dest, int channels, int offset, juce::int64 start, int count) override
    {
        for (int c = 0; c < channels; ++c)
            if (dest[c])
                for (int i = 0; i < count; ++i)
                {
                    const auto at = start + i;
                    const float v = at < lengthInSamples && c < (int)numChannels ? data.getSample(c, (int)at) : 0.f;
                    std::memcpy(dest[c] + offset + i, &v, sizeof v);
                }
        return true;
    }
};
// Procedural integer PCM (left-justified 32-bit, like JUCE's integer readers) without storing it, so
// 30-minute-plus inputs cost no memory. `tailDelta` changes the last frame only.
struct GeneratorReader final : juce::AudioFormatReader
{
    int tailDelta = 0;
    GeneratorReader(double rate, int channels, juce::int64 frames, int delta)
        : AudioFormatReader(nullptr, "generator"), tailDelta(delta)
    {
        sampleRate = rate;
        numChannels = (unsigned)channels;
        lengthInSamples = frames;
        bitsPerSample = 16;
        usesFloatingPointData = false;
    }
    bool readSamples(int *const *dest, int channels, int offset, juce::int64 start, int count) override
    {
        for (int c = 0; c < channels; ++c)
            if (dest[c])
                for (int i = 0; i < count; ++i)
                {
                    const auto at = start + i;
                    int v = (int)((at * 7919 + c * 104729) % 20000) - 10000;
                    if (at == lengthInSamples - 1)
                        v += tailDelta;
                    dest[c][offset + i] = v * 65536;
                }
        return true;
    }
};
using Segment = std::pair<double, double>; // seconds, dBFS (AES17: sine peak 1.0 = 0 dBFS)
juce::AudioBuffer<float> sine(double rate, int channels, double hz, std::initializer_list<Segment> segments,
                              const std::vector<int> &active = {})
{
    double total = 0;
    for (auto &s : segments)
        total += s.first;
    juce::AudioBuffer<float> b(channels, (int)std::llround(total * rate));
    b.clear();
    int64_t at = 0;
    for (auto &s : segments)
    {
        const auto n = (int64_t)std::llround(s.first * rate);
        const double a = std::pow(10.0, s.second / 20.0);
        for (int64_t i = 0; i < n; ++i)
            for (int c = 0; c < channels; ++c)
                if (active.empty() || std::find(active.begin(), active.end(), c) != active.end())
                    b.setSample(c, (int)(at + i), (float)(a * std::sin(2 * M_PI * hz * (double)(at + i) / rate)));
        at += n;
    }
    return b;
}
sp::AcousticFeatures measure(juce::AudioBuffer<float> b, double rate, const juce::StringArray &roles = {})
{
    BufferReader reader(std::move(b), rate);
    return sp::measureAcousticFeatures(reader, roles);
}
bool near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }
} // namespace
void runAcousticFeatureTests(const juce::File &base)
{
    using namespace sp;
    juce::ScopedJuceInitialiser_GUI gui;
    // EBU Tech 3341 (loudness) — ±0.1 LU.
    for (double rate : {48000.0, 44100.0})
    {
        auto f = measure(sine(rate, 2, 1000, {{20, -23}}), rate);
        std::cout << "3341-1 @" << rate << ": " << f.integratedLufs << " LUFS\n";
        check(near(f.integratedLufs, -23.0, 0.1), "3341 case 1: 1 kHz −23 dBFS stereo = −23.0 LUFS");
    }
    check(near(measure(sine(48000, 2, 1000, {{20, -33}}), 48000).integratedLufs, -33.0, 0.1),
          "3341 case 2: −33 dBFS = −33.0 LUFS");
    check(near(measure(sine(48000, 2, 1000, {{10, -36}, {60, -23}, {10, -36}}), 48000).integratedLufs, -23.0, 0.1),
          "3341 case 3: relative gate ignores the −36 dBFS ends");
    check(near(measure(sine(48000, 2, 1000, {{20, -26}, {20.1, -20}, {20, -26}}), 48000).integratedLufs, -23.0, 0.1),
          "3341 case 5: −26/−20/−26 dBFS = −23.0 LUFS");
    // EBU Tech 3342 (loudness range) case 1: 20 s @ −20, 20 s @ −30 dBFS → LRA 10 ± 1 LU.
    {
        auto f = measure(sine(48000, 2, 1000, {{20, -20}, {20, -30}}), 48000);
        std::cout << "3342-1 LRA " << f.loudnessRange << " LU\n";
        check(near(f.loudnessRange, 10.0, 1.0), "3342 case 1: LRA = 10 LU");
    }
    // True peak: fs/4 sine at 45° phase. Samples hit ±0.707 (−3.01 dBFS); the waveform peaks at 0 dBTP.
    {
        const double rate = 48000;
        juce::AudioBuffer<float> b(1, 48000);
        for (int i = 0; i < 48000; ++i)
            b.setSample(0, i, (float)std::sin(2 * M_PI * 12000 * i / rate + M_PI / 4));
        auto f = measure(b, rate);
        std::cout << "true peak " << f.truePeakDbtp << " dBTP, sample peak " << f.samplePeakDbfs << " dBFS\n";
        check(near(f.samplePeakDbfs, -3.01, 0.05) && near(f.truePeakDbtp, 0.0, 0.2), "True peak exceeds sample peak");
    }
    // BS.1770 channel weights: surrounds ×1.41 (+1.5 dB), LFE excluded.
    {
        auto ls = measure(sine(48000, 6, 1000, {{20, -23}}, {4}), 48000, {"L", "R", "C", "LFE", "Ls", "Rs"});
        auto mono = measure(sine(48000, 6, 1000, {{20, -23}}, {0}), 48000, {"L", "R", "C", "LFE", "Ls", "Rs"});
        auto lfe = measure(sine(48000, 6, 60, {{20, -10}}, {3}), 48000, {"L", "R", "C", "LFE", "Ls", "Rs"});
        check(near(ls.integratedLufs - mono.integratedLufs, 10 * std::log10(1.41), 0.05), "Surround weight 1.41");
        check(!std::isfinite(lfe.integratedLufs), "LFE is excluded from loudness");
    }
    // Envelope: a 2 ms linear attack then exponential decay with a 100 ms time constant.
    {
        const double rate = 48000;
        juce::AudioBuffer<float> b(1, (int)rate * 3);
        std::mt19937 rng(7);
        std::normal_distribution<float> noise(0.f, 0.3f);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / rate;
            const double env = t < 0.002 ? t / 0.002 : std::exp(-(t - 0.002) / 0.1);
            b.setSample(0, i, (float)(env * noise(rng)));
        }
        auto f = measure(b, rate);
        // −40 dB of a 100 ms exponential = 0.1·ln(100) = 460 ms; −20 dB = 230 ms.
        std::cout << "attack " << f.attackMs << " ms decay20 " << f.decay20Ms << " decay40 " << f.decay40Ms << "\n";
        check(f.attackClass() == "hard" && near(f.decay20Ms, 230, 25) && near(f.decay40Ms, 460, 40) &&
                  f.tailClass() == "short",
              "Hard attack and exponential decay times");
        check(!f.loopable(), "A one-shot that decays to silence is not loopable");
    }
    // Spectral class and loop seam.
    {
        const double rate = 48000;
        auto tone = measure(sine(rate, 1, 440, {{4, -12}}), rate);
        juce::AudioBuffer<float> hiss(1, (int)rate * 4);
        std::mt19937 rng(3);
        std::normal_distribution<float> n(0.f, 0.2f);
        for (int i = 0; i < hiss.getNumSamples(); ++i)
            hiss.setSample(0, i, n(rng));
        auto noisy = measure(hiss, rate);
        std::cout << "flatness tone " << tone.flatness << " noise " << noisy.flatness << ", loop noise "
                  << noisy.loopScore << "\n";
        check(tone.tonalClass() == "tonal" && noisy.tonalClass() == "noisy", "Tonal vs noisy");
        check(noisy.loopable() && tone.loopable(), "Steady material is loopable");
        check(near(tone.centroidHz, 440, 30), "Centroid of a 440 Hz tone");
    }
    // PCM digest: the same audio in WAV and AIFF (different containers/headers) matches; changed audio differs.
    {
        auto root = base.getChildFile(juce::Uuid().toString());
        root.createDirectory();
        auto write = [&](const juce::String &name, juce::AudioFormat &format, float tweak)
        {
            auto file = root.getChildFile(name);
            std::unique_ptr<juce::AudioFormatWriter> w(
                format.createWriterFor(file.createOutputStream().release(), 48000, 2, 16, {}, 0));
            auto b = sine(48000, 2, 500, {{1, -6}});
            b.setSample(0, 100, b.getSample(0, 100) + tweak);
            w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
            return file;
        };
        juce::WavAudioFormat wav;
        juce::AiffAudioFormat aiff;
        auto a = measureAcousticFeatures(write("a.wav", wav, 0), {}),
             b = measureAcousticFeatures(write("a.aiff", aiff, 0), {}),
             c = measureAcousticFeatures(write("c.wav", wav, 0.01f), {});
        check(a.pcmDigest.length() == 69 && a.pcmDigest.startsWith(sp::pcmDigestPrefix) && a.pcmDigest == b.pcmDigest,
              "Same audio in WAV and AIFF: same digest");
        check(a.pcmDigest != c.pcmDigest, "Changed audio: different digest");
        // Review SP-03: precision, length, tail and channel order all count.
        auto write24 = [&](const juce::String &name, juce::AudioFormat &format, int frames, bool lsb, bool swap)
        {
            auto file = root.getChildFile(name);
            std::unique_ptr<juce::AudioFormatWriter> w(
                format.createWriterFor(file.createOutputStream().release(), 48000, 2, 24, {}, 0));
            auto x = sine(48000, 2, 500, {{1, -6}});
            x.setSample(1, 10, 0.25f); // Make the channels distinct.
            juce::AudioBuffer<float> b(2, frames);
            for (int ch = 0; ch < 2; ++ch)
                b.copyFrom(swap ? 1 - ch : ch, 0, x, ch, 0, frames);
            if (lsb) // One 24-bit LSB in the final sample: below 16-bit resolution.
                b.setSample(0, frames - 1, b.getSample(0, frames - 1) + 1.0f / 8388608.0f);
            w->writeFromAudioSampleBuffer(b, 0, frames);
            return file;
        };
        auto d24 = measureAcousticFeatures(write24("d.wav", wav, 48000, false, false), {}),
             d24aiff = measureAcousticFeatures(write24("d.aiff", aiff, 48000, false, false), {}),
             lsb = measureAcousticFeatures(write24("lsb.wav", wav, 48000, true, false), {}),
             shorter = measureAcousticFeatures(write24("short.wav", wav, 47999, false, false), {}),
             swapped = measureAcousticFeatures(write24("swap.wav", wav, 48000, false, true), {});
        check(d24.pcmDigest == d24aiff.pcmDigest, "24-bit WAV and AIFF renderings still match");
        check(d24.pcmDigest != lsb.pcmDigest, "One 24-bit LSB difference does not match (SP-03)");
        check(d24.pcmDigest != shorter.pcmDigest, "Different length does not match");
        check(d24.pcmDigest != swapped.pcmDigest, "Swapped channel order does not match");
        // Identical first 30 minutes, different final frame (beyond the measurement cap).
        const juce::int64 frames = 8000LL * 1801;
        GeneratorReader same(8000, 1, frames, 0), same2(8000, 1, frames, 0), tail(8000, 1, frames, 1);
        auto p = measureAcousticFeatures(same, {}), q = measureAcousticFeatures(same2, {}),
             t = measureAcousticFeatures(tail, {});
        check(p.partial && t.partial && p.pcmDigest == q.pcmDigest, "Identical long recordings match");
        check(p.pcmDigest != t.pcmDigest, "Altered tail after 30 minutes does not match (SP-03)");
    }
    std::cout << "Acoustic features (M13): " << checks << " checks passed\n";
}
