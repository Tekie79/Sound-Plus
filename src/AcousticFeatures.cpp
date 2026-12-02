#include "AcousticFeatures.h"
#include <juce_dsp/juce_dsp.h>
#include <CommonCrypto/CommonDigest.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>
namespace sp
{
namespace
{
constexpr double pi = 3.14159265358979323846;
// Biquad in direct form I with double state (BS.1770 needs precision at low levels).
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double process(double x)
    {
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};
// BS.1770-4 K-weighting for any sample rate (the same analytic design libebur128 uses).
std::pair<Biquad, Biquad> kWeighting(double fs)
{
    Biquad shelf, highpass;
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan(pi * f0 / fs), Vh = std::pow(10.0, G / 20.0),
                     Vb = std::pow(Vh, 0.4996667741545416), a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773, K = std::tan(pi * f0 / fs),
                     a0 = 1.0 + K / Q + K * K;
        highpass.b0 = 1.0;
        highpass.b1 = -2.0;
        highpass.b2 = 1.0;
        highpass.a1 = 2.0 * (K * K - 1.0) / a0;
        highpass.a2 = (1.0 - K / Q + K * K) / a0;
    }
    return {shelf, highpass};
}
double channelWeight(const juce::String &role)
{
    if (role == "LFE")
        return 0.0;
    if (role == "Ls" || role == "Rs" || role == "Lss" || role == "Rss" || role == "Lsr" || role == "Rsr" ||
        role == "Lrs" || role == "Rrs")
        return 1.41;
    return 1.0;
}
// 4x polyphase oversampler (Kaiser-windowed sinc, 48 taps per phase) for true-peak estimation.
struct TruePeak
{
    static constexpr int phases = 4, taps = 48;
    std::vector<std::array<double, taps>> kernel;
    // Mirrored ring per channel: the newest `taps` samples are always contiguous at [write, write+taps).
    std::vector<std::array<double, 2 * taps>> history;
    std::vector<int> write;
    double peak = 0;
    explicit TruePeak(int channels) : history((size_t)channels), write((size_t)channels, 0)
    {
        for (auto &h : history)
            h.fill(0.0);
        const int length = phases * taps;
        const double beta = 8.0, centre = (length - 1) / 2.0;
        auto bessel = [](double x)
        {
            double sum = 1, term = 1;
            for (int k = 1; k < 40; ++k)
            {
                term *= (x / (2 * k)) * (x / (2 * k));
                sum += term;
            }
            return sum;
        };
        std::vector<double> h((size_t)length);
        for (int n = 0; n < length; ++n)
        {
            const double t = (n - centre) / phases;
            const double sinc = t == 0 ? 1.0 : std::sin(pi * t) / (pi * t);
            const double r = (n - centre) / centre;
            h[(size_t)n] = sinc * bessel(beta * std::sqrt(std::max(0.0, 1 - r * r))) / bessel(beta);
        }
        kernel.assign(phases, {});
        for (int p = 0; p < phases; ++p)
        {
            double gain = 0;
            for (int k = 0; k < taps; ++k)
                gain += kernel[(size_t)p][(size_t)k] = h[(size_t)(p + k * phases)];
            for (auto &c : kernel[(size_t)p])
                c /= gain; // Unity DC gain per phase.
        }
    }
    void push(int channel, double x)
    {
        auto &line = history[(size_t)channel];
        auto &w = write[(size_t)channel];
        w = (w + taps - 1) % taps; // Newest sample first: line[w + k] is x[n - k].
        line[(size_t)w] = line[(size_t)(w + taps)] = x;
        const double *recent = line.data() + w;
        for (int p = 0; p < phases; ++p)
        {
            const auto &h = kernel[(size_t)p];
            double y = 0;
            for (int k = 0; k < taps; ++k)
                y += h[(size_t)k] * recent[k];
            peak = std::max(peak, std::abs(y));
        }
    }
};
double db(double amplitude) { return amplitude > 0 ? 20.0 * std::log10(amplitude) : AcousticFeatures::silent; }
double percentile(std::vector<double> v, double p)
{
    std::sort(v.begin(), v.end());
    const double index = p * (double)(v.size() - 1);
    const auto lo = (size_t)std::floor(index), hi = (size_t)std::ceil(index);
    return v[lo] + (v[hi] - v[lo]) * (index - (double)lo);
}
} // namespace
juce::String AcousticFeatures::attackClass() const
{
    return attackMs <= 10 ? "hard" : attackMs <= 50 ? "medium" : "soft";
}
juce::String AcousticFeatures::tailClass() const
{
    return decay40Ms <= 150 ? "none" : decay40Ms <= 1000 ? "short" : "long";
}
bool AcousticFeatures::loopable() const { return seconds >= 1.0 && loopScore >= 0.9; }
juce::String AcousticFeatures::tonalClass() const
{
    return flatness < 0.1 ? "tonal" : flatness > 0.35 ? "noisy" : "mixed";
}
juce::StringArray AcousticFeatures::searchWords() const
{
    if (!std::isfinite(integratedLufs))
        return {"silent"};
    juce::StringArray words{attackClass() + " attack", tailClass() == "none" ? "no tail" : tailClass() + " tail",
                            tonalClass()};
    if (loopable())
        words.add("loopable");
    return words;
}
AcousticFeatures measureAcousticFeatures(juce::AudioFormatReader &reader, const juce::StringArray &roles,
                                         const std::function<bool()> &cancelled)
{
    AcousticFeatures f;
    const int channels = (int)reader.numChannels;
    const double rate = reader.sampleRate;
    if (channels < 1 || rate < 8000 || reader.lengthInSamples <= 0)
        throw std::runtime_error("No measurable audio");
    const int64_t limit = std::min<int64_t>(reader.lengthInSamples, (int64_t)(rate * 1800));
    f.partial = limit < reader.lengthInSamples;
    f.seconds = (double)limit / rate;
    std::vector<double> weights((size_t)channels, 1.0);
    for (int c = 0; c < channels && c < roles.size(); ++c)
        weights[(size_t)c] = channelWeight(roles[c]);
    std::vector<std::pair<Biquad, Biquad>> filters((size_t)channels, kWeighting(rate));
    // 100 ms sub-blocks of K-weighted mean square per channel; gating blocks are built from them.
    const int64_t subBlock = (int64_t)std::llround(rate * 0.1);
    std::vector<double> subEnergy; // weighted sum over channels of mean square per sub-block
    std::vector<double> accumulator((size_t)channels, 0.0);
    int64_t inSub = 0;
    TruePeak truePeak(channels);
    double samplePeak = 0;
    // 1 ms RMS envelope (mono, all channels) for attack/decay.
    const int64_t envHop = std::max<int64_t>(1, (int64_t)std::llround(rate * 0.001));
    std::vector<float> envelope;
    double envSum = 0;
    int64_t envCount = 0;
    // Long-term spectrum (first 60 s of active frames) and loop seam windows.
    constexpr int fftOrder = 11, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft(fftOrder);
    std::vector<float> fftFrame((size_t)fftSize * 2), mono, spectrum(fftSize / 2 + 1, 0.f);
    std::vector<float> window((size_t)fftSize);
    for (int n = 0; n < fftSize; ++n)
        window[(size_t)n] = 0.5f - 0.5f * std::cos(2.0f * (float)pi * (float)n / (float)(fftSize - 1));
    const int64_t seam = std::max<int64_t>(fftSize, (int64_t)std::llround(rate * 0.2));
    std::vector<float> head, tailRing((size_t)seam, 0.f);
    int64_t tailWrite = 0;
    std::vector<std::vector<float>> spectralFrames; // short list of candidate frames, gated later
    // Exact-duplicate digest (v2, review SP-03): the WHOLE file, not just the measured 30 minutes, at the
    // reader's native precision (left-justified 32-bit integers, or IEEE float bits for float files), with
    // the frame count, exact rate, channel count/order and sample representation in the header. The same
    // audio in WAV/AIFF/BWF still matches; a one-LSB difference, another length or a swapped channel order
    // does not.
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    {
        const char tag[] = "SoundPlus PCM v2";
        CC_SHA256_Update(&sha, tag, sizeof tag);
        const int64_t header[4]{(int64_t)channels, (int64_t)reader.lengthInSamples,
                                std::bit_cast<int64_t>(rate), reader.usesFloatingPointData ? 1 : 0};
        CC_SHA256_Update(&sha, header, sizeof header);
    }
    constexpr int blockFrames = 65536;
    juce::AudioBuffer<float> block(channels, blockFrames);
    std::vector<std::vector<int>> raw((size_t)channels, std::vector<int>((size_t)blockFrames));
    std::vector<int*> rawPointers;
    for (auto &r : raw)
        rawPointers.push_back(r.data());
    std::vector<int32_t> interleaved;
    auto readRaw = [&](int64_t at, int n)
    {
        if (!reader.read(rawPointers.data(), channels, at, n, false))
            throw std::runtime_error("Audio read failed during measurement");
        interleaved.resize((size_t)n * (size_t)channels);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < channels; ++c)
                interleaved[(size_t)i * (size_t)channels + (size_t)c] = (int32_t)raw[(size_t)c][(size_t)i];
        CC_SHA256_Update(&sha, interleaved.data(), (CC_LONG)(interleaved.size() * sizeof(int32_t)));
    };
    for (int64_t at = 0; at < limit; at += blockFrames)
    {
        if (cancelled && cancelled())
            throw std::runtime_error("Measurement cancelled");
        const int n = (int)std::min<int64_t>(blockFrames, limit - at);
        readRaw(at, n);
        // The same conversion JUCE applies when reading to float.
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < n; ++i)
            {
                const int v = raw[(size_t)c][(size_t)i];
                block.setSample(c, i, reader.usesFloatingPointData ? std::bit_cast<float>(v)
                                                                   : (float)v * (1.0f / 2147483648.0f));
            }
        for (int i = 0; i < n; ++i)
        {
            double monoValue = 0, power = 0;
            for (int c = 0; c < channels; ++c)
            {
                const double x = block.getSample(c, i);
                samplePeak = std::max(samplePeak, std::abs(x));
                truePeak.push(c, x);
                const double k = filters[(size_t)c].second.process(filters[(size_t)c].first.process(x));
                accumulator[(size_t)c] += k * k;
                monoValue += x;
                power += x * x;
            }
            monoValue /= channels;
            mono.push_back((float)monoValue);
            if (head.size() < (size_t)seam)
                head.push_back((float)monoValue);
            tailRing[(size_t)(tailWrite++ % seam)] = (float)monoValue;
            envSum += power / channels;
            if (++envCount == envHop)
            {
                envelope.push_back((float)std::sqrt(envSum / (double)envCount));
                envSum = 0;
                envCount = 0;
            }
            if (++inSub == subBlock)
            {
                double sum = 0;
                for (int c = 0; c < channels; ++c)
                    sum += weights[(size_t)c] * accumulator[(size_t)c] / (double)subBlock;
                subEnergy.push_back(sum);
                std::fill(accumulator.begin(), accumulator.end(), 0.0);
                inSub = 0;
            }
            if (mono.size() == (size_t)fftSize)
            {
                if (spectralFrames.size() < (size_t)(rate * 60 / fftSize))
                    spectralFrames.push_back(mono);
                mono.clear();
            }
        }
    }
    // Beyond the measurement cap the digest still covers every remaining frame.
    for (int64_t at = limit; at < reader.lengthInSamples; at += blockFrames)
    {
        if (cancelled && cancelled())
            throw std::runtime_error("Measurement cancelled");
        readRaw(at, (int)std::min<int64_t>(blockFrames, reader.lengthInSamples - at));
    }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(digest, &sha);
    f.pcmDigest = pcmDigestPrefix + juce::String::toHexString(digest, sizeof digest, 0);
    f.samplePeakDbfs = db(samplePeak);
    f.truePeakDbtp = db(std::max(samplePeak, truePeak.peak));
    // Integrated loudness: 400 ms blocks every 100 ms, absolute gate -70 LUFS, relative gate -10 LU.
    auto loudness = [](double energy) { return -0.691 + 10.0 * std::log10(energy); };
    std::vector<double> blocks;
    for (size_t i = 3; i < subEnergy.size(); ++i)
        blocks.push_back((subEnergy[i] + subEnergy[i - 1] + subEnergy[i - 2] + subEnergy[i - 3]) / 4.0);
    if (blocks.empty() && !subEnergy.empty()) // Shorter than 400 ms: one block over everything measured.
        blocks.push_back(std::accumulate(subEnergy.begin(), subEnergy.end(), 0.0) / (double)subEnergy.size());
    std::vector<double> gated;
    for (auto e : blocks)
        if (e > 0 && loudness(e) > -70.0)
            gated.push_back(e);
    if (!gated.empty())
    {
        const double relative = loudness(std::accumulate(gated.begin(), gated.end(), 0.0) / (double)gated.size()) - 10.0;
        double sum = 0;
        int count = 0;
        for (auto e : gated)
            if (loudness(e) > relative)
            {
                sum += e;
                ++count;
            }
        if (count > 0)
            f.integratedLufs = loudness(sum / count);
    }
    // Loudness range: 3 s short-term blocks every 100 ms, gates -70 LUFS and -20 LU, P95 - P10.
    std::vector<double> shortTerm;
    for (size_t i = 29; i < subEnergy.size(); ++i)
    {
        const double e = std::accumulate(subEnergy.begin() + (long)(i - 29), subEnergy.begin() + (long)i + 1, 0.0) / 30.0;
        if (e > 0 && loudness(e) > -70.0)
            shortTerm.push_back(e);
    }
    if (shortTerm.size() >= 2)
    {
        const double relative =
            loudness(std::accumulate(shortTerm.begin(), shortTerm.end(), 0.0) / (double)shortTerm.size()) - 20.0;
        std::vector<double> levels;
        for (auto e : shortTerm)
            if (loudness(e) > relative)
                levels.push_back(loudness(e));
        if (levels.size() >= 2)
            f.loudnessRange = percentile(levels, 0.95) - percentile(levels, 0.10);
    }
    // Envelope features.
    if (!envelope.empty())
    {
        const auto peakIt = std::max_element(envelope.begin(), envelope.end());
        const double peak = *peakIt, ms = (double)envHop / rate * 1000.0;
        if (peak > 0)
        {
            const auto peakIndex = (size_t)(peakIt - envelope.begin());
            // Attack is the rise to the recording's *sustained* level (95th-percentile envelope), from
            // the start: a single late spike in continuous material must not read as a slow attack.
            std::vector<float> sorted(envelope.begin(), envelope.end());
            std::nth_element(sorted.begin(), sorted.begin() + (long)(sorted.size() * 95 / 100), sorted.end());
            const double level = std::max<double>(sorted[sorted.size() * 95 / 100], 1e-9);
            size_t start = 0;
            while (start < envelope.size() && envelope[start] < 0.1 * level)
                ++start;
            size_t ninety = start;
            while (ninety < envelope.size() && envelope[ninety] < 0.9 * level)
                ++ninety;
            f.attackMs = (double)(ninety - start) * ms;
            auto decayTo = [&](double ratio)
            {
                size_t k = peakIndex;
                while (k < envelope.size() && envelope[k] > ratio * peak)
                    ++k;
                return (double)(k - peakIndex) * ms;
            };
            f.decay20Ms = decayTo(0.1);
            f.decay40Ms = decayTo(0.01);
        }
    }
    // Long-term spectrum of active frames (within 40 dB of the loudest frame).
    {
        std::vector<double> rms;
        for (auto &frame : spectralFrames)
            rms.push_back(std::sqrt(std::inner_product(frame.begin(), frame.end(), frame.begin(), 0.0) / fftSize));
        const double loudest = rms.empty() ? 0 : *std::max_element(rms.begin(), rms.end());
        int used = 0;
        for (size_t k = 0; k < spectralFrames.size(); ++k)
        {
            if (loudest <= 0 || rms[k] < loudest * 0.01)
                continue;
            std::fill(fftFrame.begin(), fftFrame.end(), 0.f);
            for (int n = 0; n < fftSize; ++n)
                fftFrame[(size_t)n] = spectralFrames[k][(size_t)n] * window[(size_t)n];
            fft.performFrequencyOnlyForwardTransform(fftFrame.data(), true);
            for (size_t b = 0; b < spectrum.size(); ++b)
                spectrum[b] += fftFrame[b] * fftFrame[b];
            ++used;
        }
        if (used > 0)
        {
            double weighted = 0, total = 0, logSum = 0;
            int bins = 0;
            for (size_t b = 1; b < spectrum.size(); ++b)
            {
                const double hz = (double)b * rate / fftSize, p = spectrum[b] / used + 1e-20;
                weighted += hz * p;
                total += p;
                if (hz >= 50 && hz <= std::min(16000.0, rate / 2))
                {
                    logSum += std::log(p);
                    ++bins;
                }
            }
            f.centroidHz = total > 0 ? weighted / total : 0;
            double mean = 0;
            for (size_t b = 1; b < spectrum.size(); ++b)
            {
                const double hz = (double)b * rate / fftSize;
                if (hz >= 50 && hz <= std::min(16000.0, rate / 2))
                    mean += spectrum[b] / used + 1e-20;
            }
            f.flatness = bins > 0 ? std::exp(logSum / bins) / (mean / bins) : 0;
        }
    }
    // Loop seam: level match x spectral similarity of the first and last 200 ms.
    if (f.seconds >= 1.0 && head.size() >= (size_t)fftSize)
    {
        std::vector<float> tail((size_t)seam);
        for (int64_t k = 0; k < seam; ++k)
            tail[(size_t)k] = tailRing[(size_t)((tailWrite + k) % seam)];
        auto analyse = [&](const std::vector<float> &signal, double &level)
        {
            std::vector<float> power(fftSize / 2 + 1, 0.f);
            int frames = 0;
            level = 0;
            for (size_t offset = 0; offset + (size_t)fftSize <= signal.size(); offset += (size_t)fftSize / 2, ++frames)
            {
                std::fill(fftFrame.begin(), fftFrame.end(), 0.f);
                for (int n = 0; n < fftSize; ++n)
                {
                    fftFrame[(size_t)n] = signal[offset + (size_t)n] * window[(size_t)n];
                    level += (double)signal[offset + (size_t)n] * signal[offset + (size_t)n];
                }
                fft.performFrequencyOnlyForwardTransform(fftFrame.data(), true);
                for (size_t b = 0; b < power.size(); ++b)
                    power[b] += fftFrame[b];
            }
            level = frames > 0 ? std::sqrt(level / (frames * fftSize)) : 0;
            return power;
        };
        double headLevel = 0, tailLevel = 0;
        auto a = analyse(head, headLevel), b = analyse(tail, tailLevel);
        const double dot = std::inner_product(a.begin(), a.end(), b.begin(), 0.0),
                     norm = std::sqrt(std::inner_product(a.begin(), a.end(), a.begin(), 0.0) *
                                      std::inner_product(b.begin(), b.end(), b.begin(), 0.0));
        if (headLevel > 0.003 && tailLevel > 0.003 && norm > 0)
            f.loopScore = (dot / norm) * std::exp(-std::abs(db(headLevel) - db(tailLevel)) / 3.0);
    }
    return f;
}
AcousticFeatures measureAcousticFeatures(const juce::File &file, const juce::StringArray &roles,
                                         const std::function<bool()> &cancelled)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader)
        throw std::runtime_error("Unreadable audio for measurement");
    return measureAcousticFeatures(*reader, roles, cancelled);
}
} // namespace sp
