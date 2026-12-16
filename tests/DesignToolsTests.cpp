// M16 numerical regressions for the offline design tools (analytical references, not listening).
#include "DesignTools.h"
#include <juce_dsp/juce_dsp.h>
#include <complex>
#include <iostream>
#include <numeric>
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
constexpr double rate = 48000;
using sp::tools::Buffer;
Buffer sine(double hz, double seconds, int channels = 1, float amp = 0.5f)
{
    Buffer b(channels, (int)(seconds * rate));
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample(c, i, amp * (float)std::sin(2 * M_PI * hz * i / rate));
    return b;
}
// Dominant frequency of channel `c` in [start, start+length): Hann-windowed FFT peak, parabolic refinement.
double dominant(const Buffer &b, int c, int start, int length)
{
    const int order = 16, n = 1 << order;
    std::vector<std::complex<float>> in(n), out(n);
    for (int i = 0; i < std::min(length, n); ++i)
    {
        const float w = 0.5f - 0.5f * (float)std::cos(2 * M_PI * i / std::min(length, n));
        in[(size_t)i] = b.getSample(c, start + i) * w;
    }
    juce::dsp::FFT(order).perform(in.data(), out.data(), false);
    int best = 1;
    for (int k = 1; k < n / 2 - 1; ++k)
        if (std::abs(out[(size_t)k]) > std::abs(out[(size_t)best]))
            best = k;
    const double a = std::abs(out[(size_t)best - 1]), m = std::abs(out[(size_t)best]), z = std::abs(out[(size_t)best + 1]);
    const double shift = 0.5 * (a - z) / (a - 2 * m + z);
    return (best + shift) * rate / n;
}
double rms(const Buffer &b, int c, int start, int length)
{
    double s = 0;
    for (int i = start; i < start + length; ++i)
        s += (double)b.getSample(c, i) * b.getSample(c, i);
    return std::sqrt(s / length);
}
bool near(double a, double b, double relative) { return std::abs(a - b) <= std::abs(b) * relative; }
} // namespace
void runDesignToolsTests()
{
    using namespace sp::tools;
    // Impact stacker: identical transients shifted by known amounts align to within 0.1 ms (4.8 samples).
    {
        std::mt19937 rng(5);
        std::normal_distribution<float> g(0, 0.5f);
        std::vector<float> hit(4800);
        for (size_t i = 0; i < hit.size(); ++i)
            hit[i] = g(rng) * (float)std::exp(-(double)i / 480.0);
        std::vector<double> onsets;
        for (int delay : {1000, 1373, 777})
        {
            Buffer b(1, 12000);
            b.clear();
            for (size_t i = 0; i < hit.size(); ++i)
                b.setSample(0, delay + (int)i, hit[i]);
            onsets.push_back(onsetSample(b, rate));
        }
        auto offsets = alignmentOffsets(onsets);
        check(std::abs(offsets[1] - (1000 - 1373)) <= 4 && std::abs(offsets[2] - (1000 - 777)) <= 4 && offsets[0] == 0,
              "Impact onsets align within 0.1 ms");
    }
    // Doppler: approach f·c/(c−v), recede f·c/(c+v) (far from the pass, cos ≈ ±1); loudest at the pass.
    {
        PassBy p;
        p.speed = 30;
        p.closest = 3;
        p.passTime = 5;
        p.seconds = 10;
        auto out = dopplerPassBy(sine(1000, 2), rate, p);
        const double approach = dominant(out, 0, (int)(0.2 * rate), 32768), recede = dominant(out, 1, (int)(9.0 * rate), 32768);
        std::cout << "doppler approach " << approach << " recede " << recede << "\n";
        // Far from the pass the bearing is ~0°/180° (3 m offset at >100 m), so cos ≈ ±1.
        check(near(approach, 1000 * 343.0 / (343 - 30), 0.002), "Approaching pitch = f·c/(c−v)");
        check(near(recede, 1000 * 343.0 / (343 + 30), 0.002), "Receding pitch = f·c/(c+v)");
        double loudest = 0;
        int at = 0;
        for (int i = 0; i < out.getNumSamples(); i += 480)
            if (double r = rms(out, 0, i, 480) + rms(out, 1, i, 480); r > loudest)
            {
                loudest = r;
                at = i;
            }
        check(std::abs(at / rate - (5 + 3 / 343.0)) < 0.05, "Loudest at closest approach (plus travel time)");
        check(rms(out, 0, (int)(0.5 * rate), 4800) > rms(out, 1, (int)(0.5 * rate), 4800) &&
                  rms(out, 1, (int)(9.5 * rate), 4800) > rms(out, 0, (int)(9.5 * rate), 4800),
              "Pans left to right");
    }
    // Loop builder: the wrap (last → first sample) is as smooth as the material; length = n − crossfade.
    {
        std::mt19937 rng(9);
        std::normal_distribution<float> g(0, 0.2f);
        Buffer noise(2, (int)(4 * rate));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < noise.getNumSamples(); ++i)
                noise.setSample(c, i, g(rng));
        auto loop = seamlessLoop(noise, rate, 0.5);
        check(loop.getNumSamples() == (int)(3.5 * rate), "Loop length");
        double typical = 0;
        for (int i = 1; i < loop.getNumSamples(); ++i)
            typical += std::abs(loop.getSample(0, i) - loop.getSample(0, i - 1));
        typical /= loop.getNumSamples() - 1;
        const double wrap = std::abs(loop.getSample(0, 0) - loop.getSample(0, loop.getNumSamples() - 1));
        check(wrap < 4 * typical, "Seam step is within normal sample-to-sample variation");
        const int fade = (int)(0.5 * rate);
        const double steady = rms(loop, 0, 0, fade), crossfade = rms(loop, 0, loop.getNumSamples() - fade, fade);
        check(std::abs(20 * std::log10(crossfade / steady)) < 1.0, "Equal-power crossfade holds level (±1 dB)");
        check(seamlessLoop(noise, rate, 0.5, 3).getNumSamples() == 3 * loop.getNumSamples(), "Long-form bed of N loops");
    }
    // Upmix: exact ITU fold-down back to the source; LFE silent by default; centre carries the mid.
    {
        std::mt19937 rng(2);
        std::normal_distribution<float> g(0, 0.3f);
        Buffer stereo(2, (int)rate);
        for (int i = 0; i < stereo.getNumSamples(); ++i)
        {
            const float common = g(rng);
            stereo.setSample(0, i, common + 0.3f * g(rng));
            stereo.setSample(1, i, common + 0.3f * g(rng));
        }
        auto up = upmixTo51(stereo, rate);
        auto down = foldDown51(up);
        double error = 0, signal = 0;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < stereo.getNumSamples(); ++i)
            {
                error += std::pow(down.getSample(c, i) - stereo.getSample(c, i), 2);
                signal += std::pow(stereo.getSample(c, i), 2);
            }
        const double null = 10 * std::log10(error / signal);
        std::cout << "upmix fold-down null " << null << " dB\n";
        check(up.getNumChannels() == 6 && null < -90, "Fold-down reproduces the source (< −90 dB)");
        check(up.getMagnitude(3, 0, up.getNumSamples()) == 0.f && up.getRMSLevel(2, 0, up.getNumSamples()) > 0.1f &&
                  up.getRMSLevel(4, 0, up.getNumSamples()) > 0.01f,
              "Silent LFE, active centre and surrounds");
    }
    // Time stretch keeps pitch; pitch shift keeps length.
    {
        auto tone = sine(440, 2);
        auto longer = timeStretch(tone, rate, 2.0);
        const double f = dominant(longer, 0, (int)rate, 65536);
        std::cout << "stretch x2: " << longer.getNumSamples() / rate << " s at " << f << " Hz\n";
        check(std::abs(longer.getNumSamples() - 2 * tone.getNumSamples()) <= 1 && near(f, 440, 0.005), "Stretch ×2 keeps 440 Hz");
        for (double factor : {.25, 1.3173, 4.})
        {
            auto stretched = timeStretch(tone, rate, factor);
            auto frames = stretched.getNumSamples();
            check(frames == std::llround(tone.getNumSamples() * factor) &&
                      near(dominant(stretched, 0, frames / 2 - 8192, 16384), 440, .01),
                  "Edge and fractional ratios preserve length and pitch");
            check(stretched.getRMSLevel(0, frames - 1024, 1024) > .01f &&
                      stretched.getMagnitude(0, frames) < 2.f,
                  "Stretch keeps the final window audible without extreme overlap peaks");
        }
        auto up = pitchShift(tone, rate, 12);
        const double g = dominant(up, 0, (int)(0.5 * rate), 32768);
        std::cout << "pitch +12: " << g << " Hz\n";
        check(up.getNumSamples() == tone.getNumSamples() && near(g, 880, 0.006), "Pitch +12 st = 880 Hz, same length");
        auto down = pitchShift(tone, rate, -7);
        check(near(dominant(down, 0, (int)(0.5 * rate), 32768), 440 * std::pow(2, -7 / 12.0), 0.006), "Pitch −7 st");
    }
    // Tape stop: untouched before the ramp, pitch falls during it, ends near silence.
    {
        auto tone = sine(1000, 3);
        auto stop = tapeStop(tone, rate, 1.0);
        bool same = true;
        for (int i = 0; i < (int)(2 * rate); ++i)
            same &= stop.getSample(0, i) == tone.getSample(0, i);
        const double early = dominant(stop, 0, (int)(2.05 * rate), 4096), late = dominant(stop, 0, (int)(2.5 * rate), 4096);
        std::cout << "tape stop " << early << " -> " << late << " Hz\n";
        check(same && late < early * 0.75 && early > 800, "Tape stop slows the pitch down");
    }
    // Frequency shift and ring modulation.
    {
        auto shifted = frequencyShift(sine(440, 1), rate, 100);
        check(near(dominant(shifted, 0, 8000, 32768), 540, 0.002), "Frequency shift 440 → 540 Hz");
        auto ring = ringModulate(sine(1000, 1), rate, 300);
        // Sidebands at 700 and 1300 Hz, carrier suppressed: dominant is one of the sidebands.
        const double d = dominant(ring, 0, 4000, 32768);
        check(near(d, 700, 0.003) || near(d, 1300, 0.003), "Ring modulation sidebands");
    }
    // Reverse reverb: the swell rises into the dry onset, which starts exactly at decay·rate.
    {
        Buffer hit(1, (int)rate);
        hit.clear();
        for (int i = 0; i < 2400; ++i)
            hit.setSample(0, i, (float)std::exp(-i / 240.0) * (i % 2 ? 0.8f : -0.8f));
        auto swell = reverseReverb(hit, rate, 1.5, 0.7);
        const int dry = (int)(1.5 * rate);
        check(swell.getNumSamples() == hit.getNumSamples() + dry, "Output = decay + dry");
        const double first = rms(swell, 0, (int)(0.2 * rate), 4800), second = rms(swell, 0, dry - 9600, 4800);
        std::cout << "reverse reverb swell " << first << " -> " << second << "\n";
        check(second > first * 4, "Swell rises toward the dry onset");
        check(std::abs(swell.getSample(0, dry)) > 0.3f, "Dry onset lands at decay·rate");
    }
    // Cross-synthesis: output loudness follows the modulator's envelope on a steady carrier.
    {
        std::mt19937 rng(4);
        std::normal_distribution<float> g(0, 0.3f);
        Buffer carrier(1, (int)(2 * rate)), modulator(1, (int)(2 * rate));
        for (int i = 0; i < carrier.getNumSamples(); ++i)
        {
            carrier.setSample(0, i, g(rng));
            const double envelope = 0.5 + 0.5 * std::sin(2 * M_PI * 2 * i / rate); // 2 Hz swell
            modulator.setSample(0, i, (float)(envelope * std::sin(2 * M_PI * 220 * i / rate)));
        }
        auto out = crossSynthesis(carrier, modulator, rate);
        std::vector<double> a, b;
        for (int i = 4800; i + 2400 < out.getNumSamples() - 4800; i += 2400)
        {
            a.push_back(rms(out, 0, i, 2400));
            b.push_back(rms(modulator, 0, i, 2400));
        }
        auto mean = [](auto &v) { return std::accumulate(v.begin(), v.end(), 0.0) / v.size(); };
        const double ma = mean(a), mb = mean(b);
        double num = 0, da = 0, db = 0;
        for (size_t i = 0; i < a.size(); ++i)
        {
            num += (a[i] - ma) * (b[i] - mb);
            da += (a[i] - ma) * (a[i] - ma);
            db += (b[i] - mb) * (b[i] - mb);
        }
        const double r = num / std::sqrt(da * db);
        std::cout << "cross-synthesis envelope correlation " << r << "\n";
        check(r > 0.8, "Output envelope follows the modulator");
    }
    std::cout << "Design tools (M16): " << checks << " checks passed\n";
}
