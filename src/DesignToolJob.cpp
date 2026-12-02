#include "DesignToolJob.h"
#include "FileSync.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <cmath>
#include <fcntl.h>
#include <unistd.h>
namespace sp
{
namespace
{
std::runtime_error refuse(const juce::String &why) { return std::runtime_error(why.toStdString()); }
int64_t add(int64_t a, int64_t b)
{
    int64_t r;
    if (__builtin_add_overflow(a, b, &r))
        throw refuse("The requested output is too large");
    return r;
}
int64_t mul(int64_t a, int64_t b)
{
    int64_t r;
    if (__builtin_mul_overflow(a, b, &r))
        throw refuse("The requested output is too large");
    return r;
}
int64_t framesOf(double seconds, double rate)
{
    const double f = std::ceil(seconds * rate);
    if (!std::isfinite(f) || f < 0 || f > (double)maxToolFrames)
        throw refuse("The requested output is longer than a design tool can render");
    return (int64_t)f;
}
void withinFrames(int64_t frames, const char *what)
{
    if (frames < 0 || frames > maxToolFrames)
        throw refuse(juce::String("The ") + what + " would exceed " + juce::String(maxToolFrames) +
                     " frames; shorten the clip or reduce the length/repeats");
}
int64_t pow2AtLeast(int64_t n)
{
    int64_t p = 1;
    while (p < n)
    {
        if (p > (int64_t(1) << 40))
            throw refuse("The requested output is too large");
        p <<= 1;
    }
    return p;
}
bool sameStamp(const FileStamp &s, const Asset &a)
{
    return s.size == a.size && s.modified == a.modified && s.inode == a.inode;
}
std::atomic<int64_t> reservedBytes{0};
} // namespace

tools::Buffer readToolInput(const ToolInput &in, double &rate, double maxSeconds)
{
    const auto &a = in.asset;
    const juce::File file(a.path);
    const auto name = in.name.isNotEmpty() ? in.name : a.name;
    FileStamp before;
    if (a.path.isEmpty() || !fileStamp(file, before))
        throw refuse("Source missing: " + name + ". The clip was not changed");
    if (!sameStamp(before, a))
        throw refuse("Source changed on disk since it was added: " + name +
                     ". Relink or re-add it; the clip was not changed");
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader)
        throw refuse("Cannot read " + name);
    if (std::abs(reader->sampleRate - a.sampleRate) > 0.5 || (int)reader->numChannels != a.channels ||
        (a.samples > 0 && reader->lengthInSamples != a.samples))
        throw refuse("Source format no longer matches the saved clip: " + name);
    rate = reader->sampleRate;
    const auto length = in.last - in.first;
    if (in.first < 0 || length <= 0 || in.last > reader->lengthInSamples)
        throw refuse("Clip range is outside its source: " + name);
    if ((double)length > rate * maxSeconds)
        throw refuse("Design tools work on clips up to " + juce::String((int)(maxSeconds / 60)) + " minutes");
    tools::Buffer b((int)reader->numChannels, (int)length);
    if (!reader->read(&b, 0, (int)length, in.first, true, true))
        throw refuse("Read failed for " + name);
    reader.reset();
    FileStamp after;
    if (!fileStamp(file, after) || !sameStamp(after, a))
        throw refuse("Source changed while it was being read: " + name);
    return b;
}

juce::var toolInputIdentity(const ToolInput &in, double rate)
{
    auto v = juce::var(new juce::DynamicObject());
    auto *o = v.getDynamicObject();
    o->setProperty("role", in.role);
    o->setProperty("clip", in.clipId);
    o->setProperty("path", in.asset.path);
    o->setProperty("assetId", in.asset.id);
    o->setProperty("size", (juce::int64)in.asset.size);
    o->setProperty("modified", (juce::int64)in.asset.modified);
    o->setProperty("inode", (juce::int64)in.asset.inode);
    o->setProperty("sampleRate", rate);
    o->setProperty("channels", in.asset.channels);
    o->setProperty("frames", (juce::int64)in.asset.samples);
    o->setProperty("first", (juce::int64)in.first);
    o->setProperty("last", (juce::int64)in.last);
    return v;
}

ToolEstimate estimateTool(const juce::String &tool, const std::map<juce::String, double> &params, int64_t frames,
                          int channels, double rate, int64_t secondFrames, int secondChannels)
{
    if (frames <= 0 || channels <= 0 || rate <= 0)
        throw refuse("Empty source");
    auto p = [&](const char *k, double fallback = 0)
    {
        auto it = params.find(k);
        return it == params.end() ? fallback : it->second;
    };
    const int64_t f4 = 4, c8 = 8;
    const int64_t input = add(mul(mul(frames, channels), f4), mul(mul(secondFrames, secondChannels), f4));
    const int64_t monoBytes = mul(frames, f4);
    ToolEstimate e;
    e.channels = channels;
    e.frames = frames;
    int64_t work = 0;
    if (tool == "time-stretch")
    {
        e.frames = add(framesOf((double)frames * p("factor", 1), 1), 4096);
        withinFrames(e.frames, "stretched output");
        work = add(mul(mul(e.frames, channels), f4), mul(add(frames, e.frames), 2 * f4));
    }
    else if (tool == "pitch-shift")
    {
        const auto mid = add(framesOf((double)frames * std::pow(2.0, p("semitones") / 12.0), 1), 4096);
        withinFrames(mid, "pitch-shift intermediate");
        work = add(add(mul(mul(mid, channels), f4), mul(mul(frames, channels), f4)), mul(add(frames, mid), 2 * f4));
    }
    else if (tool == "doppler")
    {
        e.frames = framesOf(p("seconds", 1), rate);
        e.channels = 2;
        withinFrames(e.frames, "pass-by output");
        work = add(monoBytes, mul(e.frames, 2 * f4));
    }
    else if (tool == "loop")
    {
        const auto fade = std::clamp<int64_t>(std::llround(p("crossfade", 0.5) * rate), 1, std::max<int64_t>(1, frames / 3));
        const auto cycle = frames - fade;
        e.repeats = std::max(1, (int)p("repeats", 1));
        e.frames = mul(cycle, e.repeats);
        withinFrames(e.frames, "loop bed");
        work = mul(mul(cycle, channels), f4); // One cycle in memory; repeats are streamed to disk.
    }
    else if (tool == "upmix")
    {
        e.channels = 6;
        work = add(mul(frames, 6 * f4), mul(frames, 2 * f4));
    }
    else if (tool == "reverse-reverb")
    {
        const auto pre = framesOf(p("decay", 1), rate);
        e.frames = add(frames, pre);
        withinFrames(e.frames, "reverb output");
        const auto size = pow2AtLeast(add(e.frames, 1));
        withinFrames(size, "reverb convolution");
        work = add(add(mul(mul(e.frames, channels), f4), mul(size, 3 * c8)), mul(e.frames, 3 * f4));
    }
    else if (tool == "tape-stop" || tool == "tape-start")
        work = mul(mul(frames, channels), 2 * f4);
    else if (tool == "frequency-shift")
    {
        const auto size = pow2AtLeast(frames);
        withinFrames(size, "frequency-shift transform");
        work = add(add(mul(mul(frames, channels), f4), mul(size, 2 * c8)), monoBytes);
    }
    else if (tool == "ring-mod")
        work = mul(mul(frames, channels), f4);
    else if (tool == "cross-synthesis")
        work = add(mul(mul(frames, channels), 2 * f4), mul(secondFrames, f4));
    else
        throw refuse("Unknown tool");
    e.bytes = add(input, work);
    return e;
}

void checkDesignFit(const ToolEstimate &e, double sourceRate, double designRate, int64_t placement)
{
    if (sourceRate <= 0 || designRate <= 0)
        throw refuse("Unknown sample rate");
    const double limit = designRate * maxDesignSeconds;
    const double length = std::ceil((double)e.frames * designRate / sourceRate);
    if ((double)std::max<int64_t>(0, placement) + length <= limit)
        return;
    auto clock = [](double seconds)
    {
        const auto s = (int64_t)std::ceil(seconds);
        return juce::String(s / 3600) + ":" + juce::String((s / 60) % 60).paddedLeft('0', 2) + ":" +
               juce::String(s % 60).paddedLeft('0', 2);
    };
    juce::String hint = "; shorten the clip or reduce the length";
    if (e.repeats > 1)
    {
        const double cycle = std::ceil((double)(e.frames / e.repeats) * designRate / sourceRate);
        const auto fit = (int64_t)std::floor((limit - (double)std::max<int64_t>(0, placement)) / cycle);
        hint = fit >= 1 ? "; at most " + juce::String(fit) + " repeats fit here" : "; move the clip earlier";
    }
    throw refuse("The result would end at " + clock(((double)placement + length) / designRate) +
                 ", past the design's 1-hour limit" + hint);
}
int64_t toolMemoryBudget()
{
    const int64_t mib = 1024 * 1024;
    const int64_t physical = (int64_t)juce::SystemStats::getMemorySizeInMegabytes() * mib;
    return std::clamp<int64_t>(physical / 4, 512 * mib, 4096 * mib);
}
ToolMemoryReservation::ToolMemoryReservation(int64_t bytes, int64_t budget)
{
    bytes = std::max<int64_t>(1, bytes);
    auto current = reservedBytes.load();
    while (true)
    {
        if (bytes > budget - current)
            return;
        if (reservedBytes.compare_exchange_weak(current, current + bytes))
        {
            held = bytes;
            return;
        }
    }
}
ToolMemoryReservation::~ToolMemoryReservation()
{
    if (held > 0)
        reservedBytes -= held;
}
int64_t ToolMemoryReservation::reserved() { return reservedBytes.load(); }

juce::File writeToolResult(const tools::Buffer &audio, double rate, int repeats, const juce::File &folder,
                           const juce::String &baseName, const juce::String &tool,
                           const std::map<juce::String, double> &params, const juce::Array<juce::var> &inputs)
{
    repeats = std::max(1, repeats);
    const int64_t frames = mul(audio.getNumSamples(), repeats);
    withinFrames(frames, "output");
    if (!folder.createDirectory())
        throw refuse("Cannot create the Design Tools folder");
    const int64_t bytes = add(mul(mul(frames, audio.getNumChannels()), 4), 1 << 20);
    const int64_t margin = 256LL * 1024 * 1024;
    if (folder.getBytesFreeOnVolume() < add(bytes, margin))
        throw refuse("Not enough disk space for the rendered clip (" + juce::File::descriptionOfSizeInBytes(bytes) +
                     " needed)");
    float peak = 0;
    for (int c = 0; c < audio.getNumChannels(); ++c)
        peak = std::max(peak, audio.getMagnitude(c, 0, audio.getNumSamples()));
    if (!std::isfinite(peak))
        throw refuse("The tool produced invalid samples");
    const auto base = juce::File::createLegalFileName(juce::File(baseName).getFileNameWithoutExtension() + " - " + tool);
    auto file = folder.getNonexistentChildFile(base, ".wav", false);
    try
    {
        juce::WavAudioFormat wav;
        juce::StringPairArray tags;
        tags.set(juce::WavAudioFormat::bwavDescription, "SoundPlus design tool " + tool);
        tags.set(juce::WavAudioFormat::bwavOriginator, "SoundPlus");
        std::unique_ptr<juce::AudioFormatWriter> writer(
            audio.getNumChannels() == 6
                ? wav.createWriterFor(file.createOutputStream().release(), rate, juce::AudioChannelSet::create5point1(), 32, tags, 0)
                : wav.createWriterFor(file.createOutputStream().release(), rate, (unsigned)audio.getNumChannels(), 32, tags, 0));
        if (!writer)
            throw refuse("Cannot write the rendered clip");
        for (int r = 0; r < repeats; ++r) // Loop beds stream their cycles instead of allocating them.
            if (!writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()))
                throw refuse("Cannot write the rendered clip");
        writer.reset();
        auto provenance = juce::var(new juce::DynamicObject());
        auto *o = provenance.getDynamicObject();
        o->setProperty("version", 2);
        o->setProperty("tool", tool);
        auto values = juce::var(new juce::DynamicObject());
        for (auto &[k, v] : params)
            values.getDynamicObject()->setProperty(k, v);
        o->setProperty("params", values);
        o->setProperty("inputs", inputs);
        if (!inputs.isEmpty()) // Version 1 fields, kept for older readers.
        {
            o->setProperty("source", inputs[0]["path"]);
            o->setProperty("sourceFirst", inputs[0]["first"]);
            o->setProperty("sourceLast", inputs[0]["last"]);
        }
        o->setProperty("frames", (juce::int64)frames);
        o->setProperty("repeats", repeats);
        o->setProperty("peak", peak);
        o->setProperty("created", juce::Time::getCurrentTime().toISO8601(true));
        if (!file.withFileExtension("json").replaceWithText(juce::JSON::toString(provenance)))
            throw refuse("Cannot write the provenance record");
        const int fd = ::open(file.getFullPathName().toRawUTF8(), O_RDONLY);
        fullSync(fd);
        if (fd >= 0)
            ::close(fd);
    }
    catch (...)
    {
        discardToolResult(file);
        throw;
    }
    return file;
}
void discardToolResult(const juce::File &file)
{
    if (file == juce::File())
        return;
    file.deleteFile();
    file.withFileExtension("json").deleteFile();
}
} // namespace sp
