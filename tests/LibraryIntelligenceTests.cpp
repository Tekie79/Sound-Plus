// M13 end-to-end regressions on an isolated catalog: background measurement through the real
// LibraryService, feature filters and words, details record, exact duplicates, smart collections
// (incl. organization backup), descriptor ranking rules and verified tagged copies.
#include "AcousticFeatures.h"
#include "AudioDescriptors.h"
#include "LibraryService.h"
#include "TaggedCopy.h"
#include <juce_cryptography/juce_cryptography.h>
#include <iostream>
#include <random>
#include <set>
#include <thread>
namespace
{
std::set<juce::String> tonePairNames() { return {"steady tone.wav", "steady tone copy.aif"}; }
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> void until(F f, const char *why, int ms = 30000)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32)ms;
    while (!f())
    {
        if (juce::Time::getMillisecondCounter() > end)
            throw std::runtime_error(why);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ++checks;
}
void write(const juce::File &file, juce::AudioFormat &format, const std::function<float(int, int)> &sample,
           int frames, int channels = 2)
{
    file.getParentDirectory().createDirectory();
    std::unique_ptr<juce::AudioFormatWriter> w(
        format.createWriterFor(file.createOutputStream().release(), 48000, (unsigned)channels, 16, {}, 0));
    juce::AudioBuffer<float> b(channels, frames);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < frames; ++i)
            b.setSample(c, i, sample(c, i));
    w->writeFromAudioSampleBuffer(b, 0, frames);
}
std::set<juce::String> names(const sp::LibrarySnapshot &s)
{
    std::set<juce::String> out;
    for (auto &a : s.results)
        out.insert(a.name);
    return out;
}
} // namespace
void runLibraryIntelligenceTests(const juce::File &base)
{
    using namespace sp;
    juce::ScopedJuceInitialiser_GUI gui;
    auto root = base.getChildFile(juce::Uuid().toString());
    auto media = root.getChildFile("media");
    juce::WavAudioFormat wav;
    juce::AiffAudioFormat aiff;
    // 200 ms fade-in: a genuinely soft attack (an abrupt start would correctly measure as hard).
    auto tone = [](int, int i)
    { return std::min(1.f, (float)i / 9600.f) * 0.25f * (float)std::sin(2 * M_PI * 440 * i / 48000.0); };
    write(media.getChildFile("steady tone.wav"), wav, tone, 48000 * 3);
    write(media.getChildFile("copies/steady tone copy.aif"), aiff, tone, 48000 * 3); // Same PCM, other container.
    std::mt19937 rng(11);
    std::normal_distribution<float> noise(0.f, 0.4f);
    std::vector<float> burst(48000 * 2);
    for (size_t i = 0; i < burst.size(); ++i)
        burst[i] = (float)(std::exp(-(double)i / 48000.0 / 0.02)) * noise(rng);
    write(media.getChildFile("door slam.wav"), wav, [&](int, int i) { return burst[(size_t)i]; }, 48000 * 2);
    write(media.getChildFile("room silence.wav"), wav, [](int, int) { return 0.f; }, 48000);
    // Stationary noise with no fade: a seamless loop (and an abrupt, hard start).
    std::normal_distribution<float> hum(0.f, 0.1f);
    std::vector<float> air(48000 * 4);
    for (auto &x : air)
        x = hum(rng);
    write(media.getChildFile("aircon room tone.wav"), wav, [&](int, int i) { return air[(size_t)i]; }, 48000 * 4);
    // Let file events settle past the 750 ms header-age guard.
    juce::Thread::sleep(900);

    auto dbFile = root.getChildFile("catalog/library.sqlite");
    dbFile.getParentDirectory().createDirectory();
    {
        LibraryService service(dbFile);
        service.addFolder(media);
        until([&] { auto s = service.snapshot(); return !s.roots.empty() && s.roots[0].ready == 5; }, "Import 5 recordings");
        auto query = [&](const juce::String &q)
        {
            const auto id = service.search(q);
            LibrarySnapshot s;
            until([&] { s = service.snapshot(); return s.request == id; }, "Search completes");
            return names(s);
        };
        check(query("door stereo under 2.001s wav") == std::set<juce::String>{"door slam.wav"},
              "Natural duration, format, channel and text in one query");
        check(query("door under 2 seconds").empty() && query("door over 2s").empty() &&
              query("door min:2 max:2").size() == 1, "Strict and inclusive duration boundaries");
        check(query("door mono").empty() && query("door under:NaN").empty() &&
              query("door under -2s").empty() && query("max:2.3.1").empty(), "Reject malformed filters");
        // Background measurement through the real worker.
        until([&]
              {
                  Catalog read(dbFile, true);
                  return read.pendingFeatures(10).empty();
              },
              "Every recording measured in the background");
        const std::set<juce::String> tonePair = tonePairNames();
        auto settle = [&](const juce::String &q, const std::set<juce::String> &want, const char *why)
        {
            until([&] { return query(q) == want; }, why, 10000);
        };
        const std::set<juce::String> slamAndAir{"door slam.wav", "aircon room tone.wav"};
        settle("attack:hard", slamAndAir, "attack:hard: the one-shot and the abrupt room tone");
        settle("loop:yes", {"aircon room tone.wav"}, "loop:yes: only the stationary room tone");
        settle("tail:none", {"door slam.wav"}, "tail:none finds the dry one-shot");
        settle("tonal:tonal", tonePair, "tonal:tonal finds the tones");
        settle("tonal:noisy", slamAndAir, "tonal:noisy finds noise-like sounds");
        settle("duplicates:exact", tonePair, "Exact duplicates across containers");
        settle("lufs:>-30", {"steady tone.wav", "steady tone copy.aif", "door slam.wav", "aircon room tone.wav"},
               "lufs:> filter (silence never matches)");
        settle("attack:bogus", {}, "Unknown filter value matches nothing");
        settle("loopable", {"aircon room tone.wav"}, "Plain-word search finds feature words");
        Catalog read(dbFile, true);
        Asset slam;
        for (auto &a : read.search("door slam"))
            slam = a;
        auto details = read.describeMetadata(slam.id)["features"];
        check(details.isObject() && details["attack"] == "hard" && details["tail"] == "none" &&
                  std::isfinite((double)details["lufs"]) && (double)details["truePeak"] <= 0.5,
              "Details record carries the measurements");
        Asset silence;
        for (auto &a : read.search("room silence"))
            silence = a;
        auto quiet = read.describeMetadata(silence.id)["features"];
        check(!quiet.hasProperty("lufs") && quiet["attack"].toString().isEmpty() && quiet["tonal"].toString().isEmpty(),
              "Silence has no loudness and no classes");
        settle("attack:soft", tonePair, "attack:soft finds the faded-in tones");

        // Smart collections: saved query, listed, travels with the organization backup, removable.
        CollectionEdit add;
        add.action = "smart-add";
        add.name = "Hard hits";
        add.parent = "attack:hard";
        service.editCollections(add);
        until([&] { return service.snapshot().organization.smart.size() == 1; }, "Smart collection listed");
        auto smart = service.snapshot().organization.smart.front();
        check(smart.name == "Hard hits" && smart.query == "attack:hard", "Smart collection keeps its query");
        {
            Catalog writer(dbFile);
            auto backup = writer.exportOrganization();
            check(backup["smart"].size() == 1, "Smart collections are in the organization backup");
        }
        CollectionEdit remove;
        remove.action = "smart-remove";
        remove.id = smart.id;
        service.editCollections(remove);
        until([&] { return service.snapshot().organization.smart.empty(); }, "Smart collection removed");

        // Tagged copy: fields embedded, PCM identical, source untouched.
        auto source = juce::File(slam.path);
        const auto before = juce::SHA256(source).toHexString();
        auto fields = juce::var(new juce::DynamicObject());
        fields.getDynamicObject()->setProperty("description", "Heavy wooden door slam, close");
        fields.getDynamicObject()->setProperty("category", "DOORS");
        fields.getDynamicObject()->setProperty("keywords", "door, slam, wood");
        auto out = root.getChildFile("tagged");
        out.createDirectory();
        auto copy = writeTaggedCopy(source, fields, out, "DOORWood_Slam");
        check(juce::SHA256(source).toHexString() == before, "Source is unchanged");
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(copy.audio));
        check(r && r->metadataValues[juce::WavAudioFormat::bwavDescription] == "Heavy wooden door slam, close" &&
                  r->metadataValues["ISBJ"] == "DOORS" && r->metadataValues["IKEY"] == "door, slam, wood",
              "bext and INFO fields are embedded");
        check(copy.sidecar.loadFileAsString().contains(copy.sha256) && copy.sha256 == juce::SHA256(copy.audio).toHexString(),
              "Sidecar records the copy's SHA-256");
        auto again = writeTaggedCopy(source, fields, out, "DOORWood_Slam");
        check(again.audio != copy.audio, "A second export never overwrites the first");
    }
    // Review SP-03 migration: earlier 16-bit/capped digests never group and are measured again, keeping captions.
    {
        sqlite3 *raw = nullptr;
        check(sqlite3_open(dbFile.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK, "Open catalog");
        check(sqlite3_exec(raw, "UPDATE acoustic_features SET pcm_digest='legacy16',caption='kept caption' WHERE "
                                "asset IN (SELECT id FROM assets WHERE name LIKE 'steady tone%')",
                           nullptr, nullptr, nullptr) == SQLITE_OK &&
                  sqlite3_changes(raw) == 2,
              "Simulate two legacy-digest records");
        sqlite3_close(raw);
        Catalog writer(dbFile);
        check(writer.search("duplicates:exact").empty(), "Legacy digests are not exact matches");
        auto pending = writer.pendingFeatures(10);
        check(pending.size() == 2, "Legacy-digest records are measured again");
        for (auto &a : pending)
        {
            auto f = measureAcousticFeatures(juce::File(a.path), {});
            writer.storeFeatures(a, &f);
        }
        std::set<juce::String> again;
        for (auto &a : writer.search("duplicates:exact"))
            again.insert(a.name);
        check(again == tonePairNames(), "Re-measured copies group again with v2 digests");
        check(writer.pendingFeatures(10).empty(), "Nothing left pending");
        check(writer.describeMetadata(pending[0].id)["features"]["caption"].toString() == "kept caption",
              "Caption carried over through re-measurement");
    }

    // Descriptor ranking rules on synthetic embeddings.
    {
        auto unit = [](int axis)
        {
            std::array<float, 512> v{};
            v[(size_t)axis] = 1.f;
            return v;
        };
        std::vector<StoredRegion> windows(3);
        for (auto &w : windows)
        {
            w.vector = unit(0);
            w.vector[1] = 0.2f;
        }
        std::vector<std::pair<juce::String, std::vector<DescriptorPrototype>>> groups{
            {"source", {{"metal", unit(0)}, {"wood", unit(1)}}},
            {"action", {{"impact", unit(0)}, {"scrape", unit(0)}}}}; // Tie: ambiguous.
        auto r = rankDescriptors(windows, groups);
        check(r.chosen.size() == 1 && r.chosen[0].term == "metal", "Clear winner chosen; tied group left out");
        check(r.caption({"hard attack", "no tail"}) == "metal, hard attack, no tail", "Caption composition");
        check(rankDescriptors({}, groups).chosen.empty(), "No windows, no descriptors");
    }
    std::cout << "Library intelligence (M13): " << checks << " checks passed\n";
}
