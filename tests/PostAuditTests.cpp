// Regressions for the post-E2E-audit improvements (docs/IMPROVEMENT_PLAN.md, P1–P4).
#include "Catalog.h"
#include "CacheQuota.h"
#include "CueSheet.h"
#include "DesignAudio.h"
#include "OutputVerification.h"
#include "DesignModel.h"
#include "SourcePools.h"
#include "Theme.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>
#include <map>
#include <set>
namespace
{
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> bool rejects(F &&f)
{
    try
    {
        f();
    }
    catch (const std::exception &)
    {
        return true;
    }
    return false;
}
double luminance(juce::uint32 argb)
{
    auto channel = [](int v)
    {
        double x = v / 255.0;
        return x <= .03928 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4);
    };
    juce::Colour c(argb);
    return .2126 * channel(c.getRed()) + .7152 * channel(c.getGreen()) + .0722 * channel(c.getBlue());
}
double contrast(juce::uint32 a, juce::uint32 b)
{
    auto x = luminance(a), y = luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
void writeWav(const juce::File &f, int bits, int channels, int frames, float nanAt = -1)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w(
        wav.createWriterFor(f.createOutputStream().release(), 48000, (unsigned)channels, bits, {}, 0));
    check(w != nullptr, "Create fixture WAV");
    juce::AudioBuffer<float> b(channels, frames);
    for (int c = 0; c < channels; ++c)
        for (int n = 0; n < frames; ++n)
            b.setSample(c, n, (float)(.4 * std::sin(.01 * n * (c + 1))));
    if (nanAt >= 0)
        b.setSample(0, (int)nanAt, std::numeric_limits<float>::quiet_NaN());
    check(w->writeFromAudioSampleBuffer(b, 0, frames), "Write fixture WAV");
}
} // namespace

void runPostAuditTests(const juce::File &base)
{
    using namespace sp;
    juce::ScopedJuceInitialiser_GUI gui;
    auto root = base.getChildFile(juce::Uuid().toString());
    check(root.createDirectory().wasOk(), "Create isolated test folder");

    {
        DesignOutput o;
        auto saved = root.getChildFile("receipt.wav");
        saved.replaceWithText("immutable output");
        o.path = saved.getFullPathName();
        o.sha256 = juce::SHA256(saved).toHexString();
        auto stamp = receiptStamp(o);
        check(verifyOutputReceipt(o, stamp), "Saved bytes match receipt");
        saved.replaceWithText("different output");
        check(!verifyOutputReceipt(o, stamp) && !verifyOutputReceipt(o, receiptStamp(o)),
              "Changed bytes fail verification even after refreshing the stamp");
        DesignDocument scene;
        auto fingerprint = renderFingerprint(scene);
        scene.name = "Scene 4";
        scene.playhead = 1200;
        scene.revision++;
        check(renderFingerprint(scene) == fingerprint, "Renaming and seeking keep current mix identity");
        scene.activeMix().masterDb = -3;
        check(renderFingerprint(scene) != fingerprint, "Mix gain affects output comparison");
        scene.activeMix().masterDb = 0;
        scene.renderSettings.tailSeconds = 0;
        check(renderFingerprint(scene) != fingerprint, "Tail affects output comparison");
    }
    // Every theme is legible and the live colour map has no aliases.
    check(ui::themes[0].base == ui::darkPalette && ui::themes[1].base == ui::lightPalette,
          "Midnight and Daylight use the shared Dark and Light palettes");
    for (size_t t = 0; t < ui::themes.size(); ++t)
    {
        const auto &theme = ui::themes[t];
        const auto surface = theme.base[1];
        const double textMinimum = juce::String(theme.id) == "contrast" ? 7 : 4.5;
        check(contrast(theme.base[4], surface) >= textMinimum, "Theme text contrast");
        check(contrast(theme.base[5], surface) >= 4.5, "Theme muted-text contrast");
        check(contrast(theme.base[6], surface) >= 4.5, "Theme accent contrast");
        for (auto status : {theme.semantic.warning, theme.semantic.danger, theme.semantic.meterClip,
                            theme.semantic.clipIndicator, theme.semantic.clipSelection})
            check(contrast(status, surface) >= 3, "Theme status indicators reach 3:1 (WCAG non-text)");
        for (int accent = 0; accent < (int)ui::accentChoices.size(); ++accent)
        {
            auto all = ui::effectiveColours((int)t, accent);
            check(std::set<juce::uint32>(all.begin(), all.end()).size() == all.size(),
                  "Every effective token is unique so live re-theming is unambiguous");
        }
    }
    ui::setTheme(1, 0);
    check(ui::lightAppearance && ui::warning == juce::Colour(ui::themes[1].semantic.warning),
          "Daylight applies its own warning ink (was invisible amber)");
    ui::setTheme(0, 0);
    check(!ui::lightAppearance && ui::accent == juce::Colour(ui::darkPalette[6]), "Midnight restores defaults");
    check(ui::themeIndexFor("graphite") == 3 && ui::themeIndexFor("unknown") == 0, "Theme ids resolve");

    // P4 cache quota: only matching derived files are trimmed, oldest first.
    {
        auto cache = root.getChildFile("waveforms");
        cache.createDirectory();
        for (int i = 0; i < 6; ++i)
        {
            auto f = cache.getChildFile("asset" + juce::String(i) + "-1-peaks-v1.bin");
            juce::MemoryBlock bytes(1000, true);
            check(f.replaceWithData(bytes.getData(), bytes.getSize()), "Write cache fixture");
            f.setLastModificationTime(juce::Time::getCurrentTime() - juce::RelativeTime::hours(6 - i));
            f.setLastAccessTime(juce::Time::getCurrentTime() - juce::RelativeTime::hours(6 - i));
        }
        auto keep = cache.getChildFile("library.sqlite");
        check(keep.replaceWithText(juce::String::repeatedString("x", 5000)), "Write protected file");
        auto trimmed = trimDerivedCache(cache, 3500);
        check(trimmed.filesRemoved == 3 && trimmed.bytesAfter == 3000, "Trims to the limit");
        check(!cache.getChildFile("asset0-1-peaks-v1.bin").exists() &&
                  cache.getChildFile("asset5-1-peaks-v1.bin").exists(),
              "Least recently used peaks go first");
        check(keep.getSize() == 5000, "Non-cache files are never removed");
        check(trimDerivedCache(cache, 0).filesRemoved == 0, "Zero means unlimited");
    }

    // P4 CUE import.
    {
        auto cues = parseCueSheet("FILE \"x.wav\" WAVE\n  TRACK 01 AUDIO\n    TITLE \"Door slam\"\n"
                                  "    INDEX 00 00:00:00\n    INDEX 01 00:01:30\n  TRACK 02 AUDIO\n"
                                  "    INDEX 01 01:02:74\n");
        check(cues.size() == 2 && cues[0].name == "Door slam" && std::abs(cues[0].seconds - 1.4) < 1e-9 &&
                  cues[1].name == "Cue 2" && std::abs(cues[1].seconds - (62 + 74 / 75.0)) < 1e-9,
              "CUE INDEX 01 at 75 fps with titles");
        check(rejects([] { parseCueSheet("TRACK 01 AUDIO\nINDEX 01 00:00:80\n"); }), "Rejects frame >= 75");
        check(rejects([] { parseCueSheet("TRACK 01 AUDIO\nINDEX 01 00:05:00\nTRACK 02 AUDIO\nINDEX 01 00:01:00\n"); }),
              "Rejects backwards cues");
        check(rejects([] { parseCueSheet("REM nothing\n"); }), "Rejects a sheet without cues");
    }

    // P4 SMP-02 weighted / no-repeat pools; the original uniform policy is untouched.
    {
        SourcePool pool;
        pool.id = "pool";
        for (auto id : {"a", "b", "c"})
        {
            SourcePoolEntry e;
            e.id = id;
            e.source.id = juce::String("asset-") + id;
            e.source.path = "/tmp/" + e.source.id + ".wav";
            e.source.revision = 1;
            e.source.sampleRate = 48000;
            e.source.channels = 1;
            e.source.samples = 48000;
            e.region.endSample = 48000;
            pool.entries.push_back(e);
        }
        check(!usesWeightedChoice(pool), "Default pools keep the v1 policy");
        auto v1 = choosePoolEntry(pool, 7, "layer", 3);
        pool.noRepeat = 1;
        check(usesWeightedChoice(pool), "No-repeat selects the v2 policy");
        juce::String previous;
        for (uint64_t k = 0; k < 64; ++k)
        {
            auto choice = choosePoolEntry(pool, 7, "layer", k);
            check(choice != previous, "No immediate repeat");
            check(choice == choosePoolEntry(pool, 7, "layer", k), "Deterministic replay");
            previous = choice;
        }
        pool.noRepeat = 0;
        pool.entries[0].weight = 8;
        std::map<juce::String, int> counts;
        for (uint64_t k = 0; k < 2000; ++k)
            ++counts[choosePoolEntry(pool, 11, "layer", k)];
        check(counts["a"] > 1350 && counts["a"] < 1850 && counts["b"] > 60 && counts["c"] > 60,
              "Weights shape the distribution (8:1:1)");
        auto json = sourcePoolToJson(pool);
        auto back = sourcePoolFromJson(json);
        check(back.entries[0].weight == 8 && back.entries[1].weight == 1 && back.noRepeat == 0,
              "Weights round-trip");
        pool.entries[0].weight = 1;
        check(choosePoolEntry(pool, 7, "layer", 3) == v1, "Back at defaults, v1 choices are unchanged");
        check(!poolEntryToJson(pool.entries[1]).hasProperty("weight") &&
                  !sourcePoolToJson(pool).hasProperty("noRepeat"),
              "Defaults are omitted so existing documents serialize identically");
    }

    // P4 render settings: new options are opt-in and invisible at their defaults.
    {
        DesignDocument d;
        auto plain = designToJson(d);
        auto text = juce::JSON::toString(plain);
        check(!text.contains("timeReference") && !text.contains("aiffCopy"), "Defaults are not serialized");
        d.renderSettings.timeReference = d.renderSettings.aiffCopy = true;
        auto back = designFromJson(designToJson(d));
        check(back.renderSettings.timeReference && back.renderSettings.aiffCopy, "Options round-trip");
        d.renderSettings.bits = 32;
        check(rejects([&] { validateDesign(d); }), "AIFF needs 16/24-bit");
    }

    // P4 EXP-01 verified AIFF conversion.
    {
        auto wav = root.getChildFile("render.wav"), aiff = root.getChildFile("render.aiff");
        writeWav(wav, 24, 2, 9000);
        writeVerifiedAiff(wav, aiff, 24);
        juce::AiffAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> r(format.createReaderFor(aiff.createInputStream().release(), true));
        check(r && r->lengthInSamples == 9000 && r->numChannels == 2 && r->bitsPerSample == 24,
              "AIFF copy has the WAV's length, channels and depth");
        check(rejects([&] { writeVerifiedAiff(wav, root.getChildFile("x.aiff"), 32); }), "32-bit AIFF refused");
    }

    // P1 O4: invalid float samples are found; integer PCM is skipped.
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        auto bad = root.getChildFile("nan.wav"), good = root.getChildFile("ok.wav"), pcm = root.getChildFile("i.wav");
        writeWav(bad, 32, 1, 5000, 4321);
        writeWav(good, 32, 1, 5000);
        writeWav(pcm, 16, 1, 5000);
        std::unique_ptr<juce::AudioFormatReader> a(formats.createReaderFor(bad)), b(formats.createReaderFor(good)),
            c(formats.createReaderFor(pcm));
        check(firstNonFiniteFrame(*a) == 4321, "NaN located at its frame");
        check(firstNonFiniteFrame(*b) == -1 && firstNonFiniteFrame(*c) == -1, "Finite and integer files pass");
    }

    // P1 O2/PRJ-04: an upgrade is preceded by a consistent backup; restore keeps the replaced catalog.
    {
        auto file = root.getChildFile("cat.sqlite");
        {
            Catalog db(file);
            db.addRoot(root);
            db.setSearchFeedback("door", "asset-1", 1);
            check(db.searchFeedback("Door ")["asset-1"] == 1, "Feedback is stored per normalized query");
            db.setSearchFeedback("door", "asset-1", -1);
            check(db.searchFeedback("door")["asset-1"] == -1, "Feedback can be changed");
            db.setSearchFeedback({}, {}, 0);
            check(db.searchFeedback("door").empty(), "Feedback can be reset");
            {
                // A connection to a catalog without the feedback table (older writer) ranks normally.
                auto legacy = root.getChildFile("legacy.sqlite");
                sqlite3 *raw = nullptr;
                sqlite3_open(legacy.getFullPathName().toRawUTF8(), &raw);
                sqlite3_exec(raw, "CREATE TABLE t(x)", nullptr, nullptr, nullptr);
                sqlite3_close(raw);
                Catalog reader(legacy, true);
                check(reader.searchFeedback("door").empty(), "Missing feedback table never breaks ranking");
            }
            auto organization = db.exportOrganization();
            check(organization["format"] == "soundplus-organization" && (int)organization["version"] == 1,
                  "Organization backup is versioned");
            auto *refs = organization["references"].getArray();
            auto stray = juce::var(new juce::DynamicObject());
            for (auto key : {"id", "asset", "root", "name", "snapshot", "catalog"})
                stray.getDynamicObject()->setProperty(key, "missing");
            stray.getDynamicObject()->setProperty("revision", 1);
            stray.getDynamicObject()->setProperty("size", 10);
            refs->add(stray);
            auto report = db.importOrganization(organization);
            check(report.contains("1 items skipped") && report.contains("not relinked"),
                  "Missing recordings are reported, never relinked");
        }
        {
            sqlite3 *raw = nullptr;
            check(sqlite3_open(file.getFullPathName().toRawUTF8(), &raw) == SQLITE_OK, "Open raw catalog");
            sqlite3_exec(raw, "PRAGMA user_version=8", nullptr, nullptr, nullptr);
            sqlite3_close(raw);
        }
        {
            Catalog upgraded(file);
            check(upgraded.roots().size() == 1, "Upgrade keeps data");
        }
        auto backup = catalogBackupFile(file, 8);
        check(backup.existsAsFile() && catalogBackups(file).size() == 1, "Pre-migration backup written");
        {
            sqlite3 *raw = nullptr;
            sqlite3_open_v2(backup.getFullPathName().toRawUTF8(), &raw, SQLITE_OPEN_READONLY, nullptr);
            sqlite3_stmt *s = nullptr;
            sqlite3_prepare_v2(raw, "PRAGMA user_version", -1, &s, nullptr);
            check(sqlite3_step(s) == SQLITE_ROW && sqlite3_column_int(s, 0) == 8, "Backup holds the old schema");
            sqlite3_finalize(s);
            sqlite3_close(raw);
        }
        juce::String error;
        check(restoreCatalogBackup(file, backup, error) && file.existsAsFile(), "Restore succeeds");
        auto kept = root.findChildFiles(juce::File::findFiles, false, "cat.sqlite.before-restore-*");
        check(kept.size() >= 1, "Replaced catalog is kept, not deleted");
    }

    // P1 O5: saving over a damaged design succeeds and keeps the damaged bytes.
    {
        auto file = root.getChildFile("Damaged.soundplus");
        check(file.replaceWithText("{ not a design"), "Write damaged design");
        DesignDocument d;
        saveDesignAtomic(file, d);
        check(loadDesign(file).id == d.id, "New design saved over the damaged one");
        auto damaged = root.findChildFiles(juce::File::findFiles, false, "Damaged.damaged-*.soundplus");
        check(damaged.size() == 1 && damaged[0].loadFileAsString() == "{ not a design",
              "Damaged bytes preserved beside it");
    }

    std::cout << "Post-audit improvements: " << checks << " checks passed\n";
}
