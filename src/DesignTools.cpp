#include "DesignTools.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <map>
#include <memory>
#include <random>
namespace sp::tools
{
namespace
{
constexpr double pi = 3.14159265358979323846;
std::vector<float> mono(const Buffer &b)
{
    std::vector<float> out((size_t)b.getNumSamples(), 0.f);
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            out[(size_t)i] += b.getSample(c, i) / (float)b.getNumChannels();
    return out;
}
int nextPow2(int n)
{
    if (n > (1 << 30))
        throw std::length_error("Transform too large for a design tool");
    int p = 1;
    while (p < n)
        p <<= 1;
    return p;
}
// Complex FFT on std::complex<float>. JUCE scales the complex inverse by 1/N (both the vDSP and the
// fallback engine), so forward→inverse round-trips without extra scaling. Plans are cached per thread.
void fftComplex(std::vector<std::complex<float>> &data, bool inverse)
{
    const int order = (int)std::round(std::log2((double)data.size()));
    thread_local std::map<int, std::unique_ptr<juce::dsp::FFT>> plans;
    auto &plan = plans[order];
    if (!plan)
        plan = std::make_unique<juce::dsp::FFT>(order);
    thread_local std::vector<std::complex<float>> out;
    out.resize(data.size());
    plan->perform(data.data(), out.data(), inverse);
    data.swap(out);
}
float cubic(const std::vector<float> &x, double position, bool loop)
{
    const auto n = (int64_t)x.size();
    auto at = [&](int64_t i) -> float
    {
        if (loop)
            return x[(size_t)(((i % n) + n) % n)];
        return i < 0 || i >= n ? 0.f : x[(size_t)i];
    };
    const auto i = (int64_t)std::floor(position);
    const float t = (float)(position - (double)i);
    const float y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
    // Catmull-Rom (4-point, 3rd order).
    return y1 + 0.5f * t * (y2 - y0 + t * (2.f * y0 - 5.f * y1 + 4.f * y2 - y3 + t * (3.f * (y1 - y2) + y3 - y0)));
}
// Channel-wise apply of a mono→mono processor.
template <class F> Buffer perChannel(const Buffer &in, F &&f)
{
    std::vector<std::vector<float>> outs;
    size_t length = 0;
    for (int c = 0; c < in.getNumChannels(); ++c)
    {
        std::vector<float> x(in.getReadPointer(c), in.getReadPointer(c) + in.getNumSamples());
        outs.push_back(f(x, c));
        length = std::max(length, outs.back().size());
    }
    Buffer out(in.getNumChannels(), (int)length);
    out.clear();
    for (int c = 0; c < in.getNumChannels(); ++c)
        for (size_t i = 0; i < outs[(size_t)c].size(); ++i)
            out.setSample(c, (int)i, outs[(size_t)c][i]);
    return out;
}
std::vector<float> resample(const std::vector<float> &x, double ratio) // output length = x/ratio
{
    const auto n = (size_t)std::max<double>(1, std::floor((double)x.size() / ratio));
    std::vector<float> y(n);
    for (size_t i = 0; i < n; ++i)
        y[i] = cubic(x, (double)i * ratio, false);
    return y;
}
// Phase vocoder with identity phase locking (Laroche & Dolson): synthesis hop = analysis hop × factor.
std::vector<float> stretchChannel(const std::vector<float> &x, double factor)
{
    constexpr int n = 4096;
    // Keep at least 50% overlap, even at 4x. Round absolute synthesis
    // positions so fractional drag ratios never accumulate hop drift.
    const int analysisHop = factor > 2 ? n / 8 : n / 4;
    auto centre = [=](int f) { return (int64_t)std::llround(f * (double)analysisHop * factor); };
    std::vector<float> window(n);
    for (int i = 0; i < n; ++i)
        window[(size_t)i] = 0.5f - 0.5f * std::cos(2.0f * (float)pi * (float)i / (float)n);
    const int frames = std::max(1, (int)std::ceil((double)x.size() / analysisHop)) + 1;
    std::vector<float> out((size_t)(centre(frames - 1) + n), 0.f), norm(out.size(), 0.f);
    std::vector<float> previousPhase(n / 2 + 1, 0.f), outputPhase(n / 2 + 1, 0.f);
    std::vector<std::complex<float>> spectrum(n);
    for (int f = 0; f < frames; ++f)
    {
        const int64_t a = (int64_t)f * analysisHop - n / 2;
        const auto synthesisHop = centre(f) - centre(f - 1);
        for (int i = 0; i < n; ++i)
        {
            const auto k = a + i;
            spectrum[(size_t)i] = {k >= 0 && k < (int64_t)x.size() ? x[(size_t)k] * window[(size_t)i] : 0.f, 0.f};
        }
        fftComplex(spectrum, false);
        std::vector<float> magnitude(n / 2 + 1), phase(n / 2 + 1);
        for (int b = 0; b <= n / 2; ++b)
        {
            magnitude[(size_t)b] = std::abs(spectrum[(size_t)b]);
            phase[(size_t)b] = std::arg(spectrum[(size_t)b]);
        }
        // Instantaneous frequency per bin, then phase-locked to the nearest spectral peak.
        std::vector<float> advanced(n / 2 + 1);
        for (int b = 0; b <= n / 2; ++b)
        {
            const double expected = 2 * pi * b * analysisHop / n;
            double delta = phase[(size_t)b] - previousPhase[(size_t)b] - expected;
            delta -= 2 * pi * std::round(delta / (2 * pi));
            const double trueFreq = (expected + delta) / analysisHop;
            advanced[(size_t)b] =
                (float)std::remainder(outputPhase[(size_t)b] + trueFreq * synthesisHop, 2 * pi);
        }
        std::vector<int> peakOf(n / 2 + 1, 0);
        int lastPeak = 0;
        for (int b = 0; b <= n / 2; ++b)
        {
            const bool peak = b > 0 && b < n / 2 && magnitude[(size_t)b] >= magnitude[(size_t)b - 1] &&
                              magnitude[(size_t)b] >= magnitude[(size_t)b + 1];
            if (peak)
                lastPeak = b;
            peakOf[(size_t)b] = lastPeak;
        }
        // Assign each bin to its nearest peak (look ahead for the next peak too).
        int nextPeak = n / 2;
        for (int b = n / 2; b >= 0; --b)
        {
            if (peakOf[(size_t)b] == b)
                nextPeak = b;
            const int p = (b - peakOf[(size_t)b] <= nextPeak - b) ? peakOf[(size_t)b] : nextPeak;
            const float locked = advanced[(size_t)p] + (phase[(size_t)b] - phase[(size_t)p]);
            outputPhase[(size_t)b] = (b == p) ? advanced[(size_t)b] : locked;
        }
        previousPhase = phase;
        for (int b = 0; b <= n / 2; ++b)
        {
            spectrum[(size_t)b] = std::polar(magnitude[(size_t)b], outputPhase[(size_t)b]);
            if (b > 0 && b < n / 2)
                spectrum[(size_t)(n - b)] = std::conj(spectrum[(size_t)b]);
        }
        fftComplex(spectrum, true);
        const auto s = centre(f);
        for (int i = 0; i < n; ++i)
        {
            out[(size_t)(s + i)] += spectrum[(size_t)i].real() * window[(size_t)i];
            norm[(size_t)(s + i)] += window[(size_t)i] * window[(size_t)i];
        }
    }
    // Frame zero is centred at n/2 in both windows, independent of stretch.
    constexpr size_t offset = n / 2;
    const auto length = std::max<size_t>(1, (size_t)std::llround((double)x.size() * factor));
    std::vector<float> y(length, 0.f);
    for (size_t i = 0; i < length && i + offset < out.size(); ++i)
        y[i] = norm[i + offset] > 1e-6f ? out[i + offset] / norm[i + offset] : 0.f;
    return y;
}
// Exponentially decaying stereo noise impulse response for the reverse-reverb swell.
std::vector<float> noiseTail(double rate, double seconds, uint32_t seed)
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0.f, 1.f);
    const auto n = (size_t)std::max<double>(1, seconds * rate);
    std::vector<float> h(n);
    const double tau = seconds / 6.9; // −60 dB at `seconds`
    double energy = 0;
    for (size_t i = 0; i < n; ++i)
    {
        h[i] = g(rng) * (float)std::exp(-(double)i / rate / tau);
        energy += (double)h[i] * h[i];
    }
    for (auto &v : h)
        v /= (float)std::sqrt(energy);
    return h;
}
std::vector<float> convolve(const std::vector<float> &x, const std::vector<float> &h)
{
    const int size = nextPow2((int)(x.size() + h.size()));
    std::vector<std::complex<float>> a((size_t)size), b((size_t)size);
    for (size_t i = 0; i < x.size(); ++i)
        a[i] = x[i];
    for (size_t i = 0; i < h.size(); ++i)
        b[i] = h[i];
    fftComplex(a, false);
    fftComplex(b, false);
    for (size_t i = 0; i < a.size(); ++i)
        a[i] *= b[i];
    fftComplex(a, true);
    std::vector<float> y(x.size() + h.size() - 1);
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = a[i].real();
    return y;
}
} // namespace

double onsetSample(const Buffer &b, double rate)
{
    const auto x = mono(b);
    const int width = std::max(1, (int)std::lround(rate * 0.00025));
    std::vector<float> env(x.size(), 0.f);
    double sum = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        sum += std::abs(x[i]);
        if (i >= (size_t)width)
            sum -= std::abs(x[i - (size_t)width]);
        env[i] = (float)(sum / width);
    }
    const float peak = env.empty() ? 0.f : *std::max_element(env.begin(), env.end());
    if (peak <= 0)
        return -1;
    const float threshold = 0.2f * peak;
    for (size_t i = 1; i < env.size(); ++i)
        if (env[i] >= threshold)
            return (double)(i - 1) + (threshold - env[i - 1]) / std::max(1e-12f, env[i] - env[i - 1]);
    return 0;
}
std::vector<int64_t> alignmentOffsets(const std::vector<double> &onsets)
{
    std::vector<int64_t> offsets;
    for (auto o : onsets)
        offsets.push_back(onsets.empty() || o < 0 || onsets.front() < 0 ? 0 : (int64_t)std::llround(onsets.front() - o));
    return offsets;
}
Buffer dopplerPassBy(const Buffer &source, double rate, const PassBy &p)
{
    const auto x = mono(source);
    const auto n = (int)std::lround(p.seconds * rate);
    Buffer out(2, n);
    out.clear();
    if (x.empty())
        return out;
    double lowpass = 0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / rate;
        // Retarded time: the sound heard at t left the source at te, where t = te + r(te)/c. Solve by
        // fixed-point iteration (contracts because v < c); geometry uses the source position at te.
        auto distanceAt = [&](double time)
        {
            const double a = p.speed * (time - p.passTime);
            return std::sqrt(a * a + p.closest * p.closest);
        };
        double te = t - distanceAt(t) / p.speedOfSound;
        for (int k = 0; k < 6; ++k)
            te = t - distanceAt(te) / p.speedOfSound;
        const double along = p.speed * (te - p.passTime);
        const double r = distanceAt(te);
        const double emitted = te * rate + (double)x.size(); // offset keeps the (looped) read position positive
        const float s = cubic(x, emitted, true);
        const double gain = p.closest / r;
        const double cutoff = std::clamp(20000.0 * std::sqrt(p.closest / r), 2000.0, rate * 0.45);
        const double alpha = 1.0 - std::exp(-2 * pi * cutoff / rate);
        lowpass += alpha * (s - lowpass);
        const double bearing = std::atan2(along, p.closest);          // −π/2 (left, approaching) … +π/2
        const double pan = (bearing / pi + 0.5) * pi / 2;             // 0 … π/2
        out.setSample(0, i, (float)(lowpass * gain * std::cos(pan)));
        out.setSample(1, i, (float)(lowpass * gain * std::sin(pan)));
    }
    return out;
}
Buffer seamlessLoop(const Buffer &source, double rate, double crossfadeSeconds, int repeats)
{
    const int n = source.getNumSamples();
    if (n < 4)
        throw std::length_error("Loop source is too short");
    const int fade = std::clamp((int)std::lround(crossfadeSeconds * rate), 1, n / 3);
    const int length = n - fade;
    Buffer loop(source.getNumChannels(), length);
    for (int c = 0; c < source.getNumChannels(); ++c)
        for (int i = 0; i < length; ++i)
        {
            float v = source.getSample(c, i + fade);
            if (i >= length - fade) // Tail crossfades into the head that was dropped.
            {
                const int j = i - (length - fade);
                const double theta = (j + 0.5) / fade * pi / 2;
                v = (float)(source.getSample(c, i + fade) * std::cos(theta) + source.getSample(c, j) * std::sin(theta));
            }
            loop.setSample(c, i, v);
        }
    if (repeats <= 1)
        return loop;
    // Callers that render long beds stream the single cycle instead (DesignToolJob). In memory, the
    // repeated length is checked in 64-bit before allocating.
    const int64_t total = (int64_t)length * repeats;
    if (total > std::numeric_limits<int>::max())
        throw std::length_error("Loop bed exceeds the 32-bit frame range");
    Buffer bed(source.getNumChannels(), (int)total);
    for (int r = 0; r < repeats; ++r)
        for (int c = 0; c < source.getNumChannels(); ++c)
            bed.copyFrom(c, (int)((int64_t)r * length), loop, c, 0, length);
    return bed;
}
Buffer upmixTo51(const Buffer &stereo, double rate, double centreAmount, double surroundAmount, double lfeAmount)
{
    const int n = stereo.getNumSamples();
    const auto *L = stereo.getReadPointer(0), *R = stereo.getReadPointer(std::min(1, stereo.getNumChannels() - 1));
    Buffer out(6, n);
    out.clear();
    // Two different Schroeder all-passes decorrelate the side signal for Ls and Rs.
    auto allpass = [](std::vector<float> x, int delay, float g)
    {
        std::vector<float> y(x.size());
        for (size_t i = 0; i < x.size(); ++i)
        {
            const float xd = i >= (size_t)delay ? x[i - (size_t)delay] : 0.f;
            const float yd = i >= (size_t)delay ? y[i - (size_t)delay] : 0.f;
            y[i] = -g * x[i] + xd + g * yd;
        }
        return y;
    };
    std::vector<float> side((size_t)n);
    for (int i = 0; i < n; ++i)
        side[(size_t)i] = 0.5f * (L[i] - R[i]);
    const auto ls = allpass(allpass(side, (int)(rate * 0.0071), 0.6f), (int)(rate * 0.0013), 0.5f);
    const auto rs = allpass(allpass(side, (int)(rate * 0.0089), 0.6f), (int)(rate * 0.0021), 0.5f);
    double lfeState = 0;
    const double lfeAlpha = 1.0 - std::exp(-2 * pi * 120.0 / rate);
    constexpr float k = 0.70710678f;
    for (int i = 0; i < n; ++i)
    {
        const float c = (float)(centreAmount * 0.5 * (L[i] + R[i]));
        const float sl = (float)(surroundAmount * ls[(size_t)i]), sr = (float)(-surroundAmount * rs[(size_t)i]);
        out.setSample(0, i, L[i] - k * c - k * sl); // L (corrected for exact fold-down)
        out.setSample(1, i, R[i] - k * c - k * sr); // R
        out.setSample(2, i, c);                     // C
        lfeState += lfeAlpha * (0.5 * (L[i] + R[i]) - lfeState);
        out.setSample(3, i, (float)(lfeAmount * lfeState)); // LFE (not part of fold-down)
        out.setSample(4, i, sl);                    // Ls
        out.setSample(5, i, sr);                    // Rs
    }
    return out;
}
Buffer foldDown51(const Buffer &s)
{
    const int n = s.getNumSamples();
    Buffer out(2, n);
    constexpr float k = 0.70710678f;
    for (int i = 0; i < n; ++i)
    {
        out.setSample(0, i, s.getSample(0, i) + k * s.getSample(2, i) + k * s.getSample(4, i));
        out.setSample(1, i, s.getSample(1, i) + k * s.getSample(2, i) + k * s.getSample(5, i));
    }
    return out;
}
Buffer timeStretch(const Buffer &b, double, double factor)
{
    factor = std::clamp(factor, 0.25, 4.0);
    return perChannel(b, [&](const std::vector<float> &x, int) { return stretchChannel(x, factor); });
}
Buffer pitchShift(const Buffer &b, double, double semitones)
{
    const double ratio = std::pow(2.0, std::clamp(semitones, -24.0, 24.0) / 12.0);
    return perChannel(b,
                      [&](const std::vector<float> &x, int)
                      {
                          auto stretched = stretchChannel(x, ratio);
                          auto y = resample(stretched, ratio);
                          y.resize(x.size(), 0.f);
                          return y;
                      });
}
Buffer tapeStop(const Buffer &b, double rate, double seconds, bool start)
{
    const int n = b.getNumSamples();
    const int ramp = std::clamp((int)std::lround(seconds * rate), 1, n);
    return perChannel(b,
                      [&](const std::vector<float> &x, int)
                      {
                          std::vector<float> y(x.size(), 0.f);
                          if (!start)
                          {
                              // Unchanged until the ramp, then speed falls as (1 - u)^2: position integrates speed.
                              const int begin = n - ramp;
                              std::copy(x.begin(), x.begin() + begin, y.begin());
                              double position = begin;
                              for (int i = begin; i < n; ++i)
                              {
                                  const double u = (double)(i - begin) / ramp;
                                  y[(size_t)i] = cubic(x, position, false);
                                  position += (1 - u) * (1 - u);
                              }
                          }
                          else
                          {
                              // Tape start: speed rises from 0 to 1 over the ramp, then plays normally.
                              double position = 0;
                              for (int i = 0; i < n; ++i)
                              {
                                  const double u = std::min(1.0, (double)i / ramp);
                                  y[(size_t)i] = position < n ? cubic(x, position, false) : 0.f;
                                  position += u * u;
                              }
                          }
                          return y;
                      });
}
Buffer reverseReverb(const Buffer &b, double rate, double decaySeconds, double wet, uint32_t seed)
{
    const int pre = (int)std::lround(decaySeconds * rate);
    return perChannel(b,
                      [&](const std::vector<float> &x, int channel)
                      {
                          // reverse → reverb → reverse: the tail now rises into the start of the dry sound.
                          std::vector<float> reversed(x.rbegin(), x.rend());
                          auto tail = convolve(reversed, noiseTail(rate, decaySeconds, seed + (uint32_t)channel));
                          std::reverse(tail.begin(), tail.end());
                          // tail[k] corresponds to output time k - (len(h) - 1) relative to the dry start.
                          std::vector<float> y(x.size() + (size_t)pre, 0.f);
                          const auto shift = (int64_t)pre - (int64_t)(tail.size() - x.size());
                          for (size_t k = 0; k < tail.size(); ++k)
                          {
                              const auto at = (int64_t)k + shift;
                              if (at >= 0 && at < (int64_t)y.size())
                                  y[(size_t)at] += (float)wet * tail[k];
                          }
                          for (size_t i = 0; i < x.size(); ++i)
                              y[i + (size_t)pre] += (float)(1 - wet * 0.5) * x[i];
                          return y;
                      });
}
Buffer crossSynthesis(const Buffer &carrier, const Buffer &modulator, double)
{
    constexpr int order = 11, n = 1 << order, hop = n / 4;
    const auto m = mono(modulator);
    const int length = std::min(carrier.getNumSamples(), (int)m.size());
    std::vector<float> window(n);
    for (int i = 0; i < n; ++i)
        window[(size_t)i] = 0.5f - 0.5f * std::cos(2.0f * (float)pi * (float)i / (float)n);
    auto envelope = [&](const std::vector<std::complex<float>> &spec)
    {
        // Smoothed magnitude envelope over ±8 bins (~±190 Hz at 48 kHz): timbre without fine structure.
        std::vector<float> mag(n / 2 + 1), env(n / 2 + 1);
        for (int b = 0; b <= n / 2; ++b)
            mag[(size_t)b] = std::abs(spec[(size_t)b]);
        for (int b = 0; b <= n / 2; ++b)
        {
            float s = 0;
            int count = 0;
            for (int k = std::max(0, b - 8); k <= std::min(n / 2, b + 8); ++k, ++count)
                s += mag[(size_t)k];
            env[(size_t)b] = s / (float)count;
        }
        return env;
    };
    Buffer out(carrier.getNumChannels(), length);
    out.clear();
    std::vector<float> norm((size_t)length + n, 0.f);
    for (int c = 0; c < carrier.getNumChannels(); ++c)
    {
        std::vector<float> acc((size_t)length + n, 0.f);
        for (int64_t start = -n / 2; start < length; start += hop)
        {
            std::vector<std::complex<float>> cs(n), ms(n);
            for (int i = 0; i < n; ++i)
            {
                const auto k = start + i;
                const bool in = k >= 0 && k < length;
                cs[(size_t)i] = in ? carrier.getSample(c, (int)k) * window[(size_t)i] : 0.f;
                ms[(size_t)i] = in ? m[(size_t)k] * window[(size_t)i] : 0.f;
            }
            fftComplex(cs, false);
            fftComplex(ms, false);
            const auto ce = envelope(cs), me = envelope(ms);
            for (int b = 0; b <= n / 2; ++b)
            {
                const float g = me[(size_t)b] / (ce[(size_t)b] + 1e-6f);
                cs[(size_t)b] *= g;
                if (b > 0 && b < n / 2)
                    cs[(size_t)(n - b)] = std::conj(cs[(size_t)b]);
            }
            fftComplex(cs, true);
            for (int i = 0; i < n; ++i)
            {
                const auto k = start + i;
                if (k >= 0 && k < length)
                {
                    acc[(size_t)k] += cs[(size_t)i].real() * window[(size_t)i];
                    if (c == 0)
                        norm[(size_t)k] += window[(size_t)i] * window[(size_t)i];
                }
            }
        }
        for (int i = 0; i < length; ++i)
            out.setSample(c, i, norm[(size_t)i] > 1e-6f ? acc[(size_t)i] / norm[(size_t)i] : 0.f);
    }
    return out;
}
Buffer frequencyShift(const Buffer &b, double rate, double hz)
{
    return perChannel(b,
                      [&](const std::vector<float> &x, int)
                      {
                          // Analytic signal via FFT (zero negative frequencies, double positive), then shift.
                          const int size = nextPow2((int)x.size());
                          std::vector<std::complex<float>> a((size_t)size);
                          for (size_t i = 0; i < x.size(); ++i)
                              a[i] = x[i];
                          fftComplex(a, false);
                          for (int k = 1; k < size / 2; ++k)
                              a[(size_t)k] *= 2.f;
                          for (int k = size / 2 + 1; k < size; ++k)
                              a[(size_t)k] = 0.f;
                          fftComplex(a, true);
                          std::vector<float> y(x.size());
                          for (size_t i = 0; i < x.size(); ++i)
                          {
                              const auto analytic = a[i];
                              const double phase = 2 * pi * hz * (double)i / rate;
                              y[i] = (float)(analytic.real() * std::cos(phase) - analytic.imag() * std::sin(phase));
                          }
                          return y;
                      });
}
Buffer ringModulate(const Buffer &b, double rate, double carrierHz, double mix)
{
    Buffer out(b.getNumChannels(), b.getNumSamples());
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float x = b.getSample(c, i);
            const float ring = x * (float)std::sin(2 * pi * carrierHz * i / rate);
            out.setSample(c, i, (float)(mix * ring + (1 - mix) * x));
        }
    return out;
}
} // namespace sp::tools
