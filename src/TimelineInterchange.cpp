#include "TimelineInterchange.h"
#include "ResolveSpots.h"
#include <map>
#include <numeric>
namespace sp
{
namespace
{
// Exact rational seconds "N/Ds" (reduced), or "Ns" for whole seconds, as FCPXML requires.
juce::String seconds(__int128 numerator, __int128 denominator)
{
    if (numerator == 0)
        return "0s";
    auto gcd = [](__int128 a, __int128 b)
    {
        if (a < 0)
            a = -a;
        while (b != 0)
        {
            auto t = a % b;
            a = b;
            b = t;
        }
        return a;
    };
    const auto g = gcd(numerator, denominator);
    numerator /= g;
    denominator /= g;
    auto text = [](__int128 v)
    {
        juce::String s;
        bool negative = v < 0;
        if (negative)
            v = -v;
        do
        {
            s = juce::String((int)(v % 10)) + s;
            v /= 10;
        } while (v > 0);
        return negative ? "-" + s : s;
    };
    return denominator == 1 ? text(numerator) + "s" : text(numerator) + "/" + text(denominator) + "s";
}
juce::String frameTime(const InterchangeTimeline &t, int64_t frames)
{
    return seconds((__int128)frames * t.rateDen, t.rateNum);
}
juce::String sampleTime(int64_t samples, int64_t rate) { return seconds(samples, rate); }
juce::var object() { return juce::var(new juce::DynamicObject()); }
void put(juce::var &o, const juce::Identifier &k, const juce::var &v) { o.getDynamicObject()->setProperty(k, v); }
juce::var rational(double value, double rate)
{
    auto o = object();
    put(o, "OTIO_SCHEMA", "RationalTime.1");
    put(o, "rate", rate);
    put(o, "value", value);
    return o;
}
juce::var range(double start, double duration, double rate)
{
    auto o = object();
    put(o, "OTIO_SCHEMA", "TimeRange.1");
    put(o, "start_time", rational(start, rate));
    put(o, "duration", rational(duration, rate));
    return o;
}
double fps(const InterchangeTimeline &t) { return (double)t.rateNum / (double)t.rateDen; }
// Record length of a clip in timeline frames (exact rational, may be fractional).
double clipFrames(const InterchangeTimeline &t, const InterchangeClip &c)
{
    return (double)((long double)c.samples * t.rateNum / ((long double)c.sampleRate * t.rateDen));
}
} // namespace
void validateInterchange(const InterchangeTimeline &t)
{
    if (t.name.trim().isEmpty() || t.rateNum <= 0 || t.rateDen <= 0 || t.startFrame < 0)
        throw std::runtime_error("Timeline export needs a name and a valid frame rate");
    if (t.clips.empty() && t.markers.empty())
        throw std::runtime_error("Nothing to export: no plain source clips or spots");
    std::map<int, std::vector<std::pair<long double, long double>>> lanes;
    for (const auto &c : t.clips)
    {
        if (!c.file.existsAsFile())
            throw std::runtime_error(("Source file is missing: " + c.file.getFullPathName()).toStdString());
        if (c.samples <= 0 || c.sourceFirst < 0 || c.sampleRate <= 0 || c.channels < 1 || c.lane < 1 ||
            c.recordFrame < t.startFrame)
            throw std::runtime_error(("Invalid clip range for " + c.name).toStdString());
        const long double first = c.recordFrame, end = first + clipFrames(t, c);
        lanes[c.lane].push_back({first, end});
    }
    for (auto &[lane, spans] : lanes)
    {
        std::sort(spans.begin(), spans.end());
        for (size_t i = 1; i < spans.size(); ++i)
            if (spans[i].first < spans[i - 1].second)
                throw std::runtime_error(("Clips overlap on audio track A" + juce::String(lane) +
                                          "; move one to another track before exporting")
                                             .toStdString());
    }
}
juce::String writeFcpxml(const InterchangeTimeline &t)
{
    validateInterchange(t);
    juce::XmlElement root("fcpxml");
    root.setAttribute("version", "1.10");
    auto *resources = root.createNewChildElement("resources");
    auto *format = resources->createNewChildElement("format");
    format->setAttribute("id", "r1");
    format->setAttribute("frameDuration", frameTime(t, 1));
    format->setAttribute("width", 1920);
    format->setAttribute("height", 1080);
    // One asset per distinct source file; ids r2…
    std::map<juce::String, juce::String> assetIds;
    for (const auto &c : t.clips)
    {
        const auto path = c.file.getFullPathName();
        if (assetIds.count(path))
            continue;
        const auto id = "r" + juce::String((int)assetIds.size() + 2);
        assetIds[path] = id;
        auto *asset = resources->createNewChildElement("asset");
        asset->setAttribute("id", id);
        asset->setAttribute("name", c.file.getFileNameWithoutExtension());
        asset->setAttribute("start", "0s");
        // Duration covers the furthest range used; Resolve reads the true length from the media.
        int64_t extent = 0;
        for (const auto &other : t.clips)
            if (other.file.getFullPathName() == path)
                extent = std::max(extent, other.sourceFirst + other.samples);
        asset->setAttribute("duration", sampleTime(extent, c.sampleRate));
        asset->setAttribute("hasAudio", "1");
        asset->setAttribute("audioSources", "1");
        asset->setAttribute("audioChannels", c.channels);
        asset->setAttribute("audioRate", juce::String(c.sampleRate));
        auto *rep = asset->createNewChildElement("media-rep");
        rep->setAttribute("kind", "original-media");
        rep->setAttribute("src", juce::URL(c.file).toString(false));
    }
    int64_t endFrame = t.startFrame + 1;
    for (const auto &c : t.clips)
        endFrame = std::max<int64_t>(endFrame, c.recordFrame + (int64_t)std::ceil(clipFrames(t, c)));
    for (const auto &m : t.markers)
        endFrame = std::max<int64_t>(endFrame, m.recordFrame + 1);
    auto *library = root.createNewChildElement("library");
    auto *event = library->createNewChildElement("event");
    event->setAttribute("name", "SoundPlus");
    auto *project = event->createNewChildElement("project");
    project->setAttribute("name", t.name);
    auto *sequence = project->createNewChildElement("sequence");
    sequence->setAttribute("format", "r1");
    sequence->setAttribute("duration", frameTime(t, endFrame - t.startFrame));
    sequence->setAttribute("tcStart", frameTime(t, t.startFrame));
    sequence->setAttribute("tcFormat", t.dropFrame ? "DF" : "NDF");
    sequence->setAttribute("audioLayout", "stereo");
    sequence->setAttribute("audioRate", "48k");
    auto *spine = sequence->createNewChildElement("spine");
    // A gap spans the timeline; its local time starts at tcStart, so child offsets are absolute.
    auto *gap = spine->createNewChildElement("gap");
    gap->setAttribute("name", "Gap");
    gap->setAttribute("offset", frameTime(t, t.startFrame));
    gap->setAttribute("start", frameTime(t, t.startFrame));
    gap->setAttribute("duration", frameTime(t, endFrame - t.startFrame));
    for (const auto &m : t.markers)
    {
        auto *marker = gap->createNewChildElement("marker");
        marker->setAttribute("start", frameTime(t, m.recordFrame));
        marker->setAttribute("duration", frameTime(t, 1));
        marker->setAttribute("value", m.name.isEmpty() ? juce::String("Spot") : m.name);
        if (m.note.isNotEmpty())
            marker->setAttribute("note", m.note);
    }
    for (const auto &c : t.clips)
    {
        auto *clip = gap->createNewChildElement("asset-clip");
        clip->setAttribute("ref", assetIds[c.file.getFullPathName()]);
        clip->setAttribute("lane", -c.lane);
        clip->setAttribute("offset", frameTime(t, c.recordFrame));
        clip->setAttribute("name", c.name);
        clip->setAttribute("start", sampleTime(c.sourceFirst, c.sampleRate));
        clip->setAttribute("duration", sampleTime(c.samples, c.sampleRate));
        clip->setAttribute("audioRole", "effects");
    }
    juce::XmlElement::TextFormat format_;
    format_.customHeader = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE fcpxml>";
    return root.toString(format_);
}
juce::String writeOtio(const InterchangeTimeline &t)
{
    validateInterchange(t);
    const double rate = fps(t);
    auto timeline = object();
    put(timeline, "OTIO_SCHEMA", "Timeline.1");
    put(timeline, "name", t.name);
    put(timeline, "metadata", object());
    put(timeline, "global_start_time", rational((double)t.startFrame, rate));
    auto stack = object();
    put(stack, "OTIO_SCHEMA", "Stack.1");
    put(stack, "name", "tracks");
    put(stack, "metadata", object());
    juce::Array<juce::var> stackMarkers;
    for (const auto &m : t.markers)
    {
        auto marker = object();
        put(marker, "OTIO_SCHEMA", "Marker.2");
        put(marker, "name", m.name);
        put(marker, "color", "RED");
        auto meta = object();
        put(meta, "soundplus", m.id);
        if (m.note.isNotEmpty())
            put(meta, "note", m.note);
        put(marker, "metadata", meta);
        put(marker, "marked_range", range((double)(m.recordFrame - t.startFrame), 1, rate));
        stackMarkers.add(marker);
    }
    put(stack, "markers", stackMarkers);
    int lanes = 0;
    for (const auto &c : t.clips)
        lanes = std::max(lanes, c.lane);
    juce::Array<juce::var> tracks;
    for (int lane = 1; lane <= lanes; ++lane)
    {
        std::vector<const InterchangeClip *> clips;
        for (const auto &c : t.clips)
            if (c.lane == lane)
                clips.push_back(&c);
        std::sort(clips.begin(), clips.end(), [](auto *a, auto *b) { return a->recordFrame < b->recordFrame; });
        auto track = object();
        put(track, "OTIO_SCHEMA", "Track.1");
        put(track, "name", "A" + juce::String(lane));
        put(track, "kind", "Audio");
        put(track, "metadata", object());
        juce::Array<juce::var> children;
        double cursor = 0; // Timeline-relative frames.
        for (auto *c : clips)
        {
            const double at = (double)(c->recordFrame - t.startFrame);
            if (at > cursor)
            {
                auto gap = object();
                put(gap, "OTIO_SCHEMA", "Gap.1");
                put(gap, "name", "");
                put(gap, "metadata", object());
                put(gap, "source_range", range(0, at - cursor, rate));
                children.add(gap);
            }
            auto reference = object();
            put(reference, "OTIO_SCHEMA", "ExternalReference.1");
            put(reference, "target_url", juce::URL(c->file).toString(false));
            put(reference, "metadata", object());
            put(reference, "available_range", juce::var());
            auto clip = object();
            put(clip, "OTIO_SCHEMA", "Clip.1");
            put(clip, "name", c->name);
            put(clip, "metadata", object());
            put(clip, "media_reference", reference);
            // Source ranges stay in samples so the exact range survives; OTIO converts rates on read.
            put(clip, "source_range", range((double)c->sourceFirst, (double)c->samples, (double)c->sampleRate));
            children.add(clip);
            cursor = at + clipFrames(t, *c);
        }
        put(track, "children", children);
        tracks.add(track);
    }
    put(stack, "children", tracks);
    put(timeline, "tracks", stack);
    return juce::JSON::toString(timeline, false);
}
std::vector<OccupiedRange> readOtioAudioRanges(const juce::var &otio, int64_t rateNum, int64_t rateDen)
{
    std::vector<OccupiedRange> out;
    if (otio["OTIO_SCHEMA"].toString().upToFirstOccurrenceOf(".", false, false) != "Timeline")
        throw std::runtime_error("Not an OTIO timeline");
    const double timelineRate = (double)rateNum / (double)rateDen;
    auto toFrames = [&](const juce::var &time)
    {
        const double r = (double)time["rate"];
        return r > 0 ? (double)time["value"] * timelineRate / r : 0.0;
    };
    double start = toFrames(otio["global_start_time"]);
    int audio = 0;
    if (auto *tracks = otio["tracks"]["children"].getArray())
        for (auto &track : *tracks)
        {
            if (track["kind"].toString() != "Audio")
                continue;
            ++audio;
            double cursor = start;
            if (auto *children = track["children"].getArray())
                for (auto &child : *children)
                {
                    const auto schema = child["OTIO_SCHEMA"].toString().upToFirstOccurrenceOf(".", false, false);
                    const double length = toFrames(child["source_range"]["duration"]);
                    if (schema == "Clip")
                        out.push_back({audio, (int64_t)std::floor(cursor + 1e-6),
                                       (int64_t)std::ceil(cursor + length - 1e-6), child["name"].toString()});
                    if (schema != "Transition")
                        cursor += length;
                }
        }
    return out;
}
InterchangeTimeline interchangeFromDesign(const DesignDocument &d, const ResolveLink &link,
                                          juce::StringArray &skipped)
{
    InterchangeTimeline t;
    t.name = d.name;
    t.rateNum = link.rateNum;
    t.rateDen = link.rateDen;
    t.dropFrame = link.dropFrame;
    t.startFrame = link.startFrame;
    const auto &mix = d.original;
    std::map<juce::String, int> laneOf;
    int lanes = 0;
    for (const auto &track : mix.tracks)
        if (track.kind == TrackKind::audio)
            laneOf[track.id] = ++lanes;
    for (const auto &layer : mix.layers)
    {
        const auto timing = sourceTiming(layer);
        const bool hasInserts = !layer.inserts.order.empty() || !layer.inserts.stock.empty() ||
                                !layer.inserts.hosted.slots.empty();
        if (layer.mute || layer.external || timing.reverse || std::abs(timing.rate - 1) > 1e-12 || hasInserts ||
            layer.pool || usesSplitHistory(layer) || layer.source.path.isEmpty() || layer.source.sampleRate <= 0 ||
            std::abs(layer.source.sampleRate - std::round(layer.source.sampleRate)) > 1e-9)
        {
            skipped.add(layer.name.isNotEmpty() ? layer.name : layer.source.name);
            continue;
        }
        InterchangeClip c;
        c.file = juce::File(layer.source.path);
        c.name = layer.name.isNotEmpty() ? layer.name : layer.source.name;
        c.sourceFirst = timing.first;
        c.samples = (timing.last < 0 ? layer.source.samples : timing.last) - timing.first; // -1 = to source end
        c.sampleRate = (int64_t)std::llround(layer.source.sampleRate);
        c.channels = std::max(1, layer.source.channels);
        c.recordFrame = sampleToResolveFrame(link, timing.placement, d.sampleRate);
        c.lane = laneOf.count(layer.trackId) ? laneOf[layer.trackId] : 1;
        if (c.samples > 0)
            t.clips.push_back(std::move(c));
    }
    for (const auto &spot : d.spots)
        if (!spot.removedInResolve)
            t.markers.push_back({sampleToResolveFrame(link, spot.frame, d.sampleRate), spot.name, spot.note, spot.id});
    return t;
}
} // namespace sp
