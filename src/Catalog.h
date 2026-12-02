#pragma once
#include <juce_core/juce_core.h>
namespace juce { class AudioFormatReader; }
namespace sp { struct AcousticFeatures; }
#include <sqlite3.h>
#include "ChannelLayout.h"
#include <vector>
#include <optional>
#include <array>
#include <functional>
#include <map>

namespace sp
{
struct Root
{
    juce::String id, path, volume, volumeRelative, error;
    bool online = false, scanning = false;
    int discovered = 0, ready = 0, failed = 0;
};
struct MatchRegion
{
    int64_t startSample = 0, endSample = 0;
    float similarity = 0;
    int groupedWindows = 1;
};
struct Asset
{
    juce::String id, rootId, relative, name, path, state, error;
    int64_t size = 0, modified = 0, inode = 0, revision = 1;
    double duration = 0, sampleRate = 0;
    int channels = 0;
    ChannelLayout detectedChannels, layoutOverride;
    juce::String layoutConfidence;
    int waveformChannel = -1; // Derivative request only, never catalog/source identity.
    juce::String waveformLayoutKey;
    bool online = false;
    // Virtual Library reference only. Never serialized into a design/audio recipe.
    juce::String libraryReference;
    int64_t bookmarkFirst = -1, bookmarkLast = -1;
    bool favorite = false, needsReview = false, unresolved = false;
    juce::String resultKey() const
    {
        return libraryReference.isEmpty() ? id : libraryReference;
    }
    bool deliverable() const
    {
        return !needsReview && !unresolved;
    }
    int64_t samples = 0;
    juce::String matchReason;
    std::vector<MatchRegion> matches;
};
struct LibraryCollection
{
    juce::String id, parent, name;
    int position = 0, members = 0;
};
// M13: a saved search shown in the sidebar; selecting it re-runs the query live.
struct SmartCollection
{
    juce::String id, name, query, root;
};
struct CollectionState
{
    std::vector<LibraryCollection> nodes;
    std::vector<SmartCollection> smart;
    int favorites = 0, recent = 0;
    bool canUndo = false, canRedo = false;
    uint64_t version = 0;
    juce::String error, notice;
};
struct BookmarkRequest
{
    Asset asset;
    int64_t first = -1, last = -1;
};
struct CollectionEdit
{
    juce::String action, id, parent, name;
    int position = 0;
    bool enabled = true;
    std::vector<BookmarkRequest> items;
};
using ScopeRanges = std::map<juce::String, std::vector<MatchRegion>>;
struct AnalysisTask
{
    Asset asset;
    int64_t nextStart = 0;
};
struct AnalysisUpdate
{
    Asset asset;
    juce::String model, preprocessing, error;
    int64_t start = 0, end = 0, nextStart = 0;
    bool done = false;
    std::vector<float> embedding;
};
struct AnalysisCounts
{
    int total = 0, complete = 0, pending = 0, failed = 0, regions = 0;
    int64_t vectorBytes = 0;
    double analyzedSeconds = 0;
};
struct RetrievalMetrics
{
    double fetchFilterMs = 0, vectorScoreMs = 0, rankGroupMs = 0;
    int vectors = 0;
};
struct StoredRegion
{
    juce::String asset, root;
    int64_t revision = 0, first = 0, last = 0;
    std::array<float, 512> vector;
};
struct IndexState
{
    juce::String catalog;
    int64_t sequence = 0, oldest = 1;
};
struct FileStamp
{
    int64_t size = 0, modified = 0, inode = 0;
};
struct DirectoryRecord
{
    juce::String relative;
    int64_t modified = 0, inode = 0;
    juce::StringArray children;
    bool valid = false;
};
struct QueryCancelled : std::exception
{
    const char *what() const noexcept override
    {
        return "Query cancelled";
    }
};
bool fileStamp(const juce::File &, FileStamp &);
bool supportedExtension(const juce::File &);
// Frames physically present in an uncompressed (memory-mappable) PCM file. Returns `declared` when the
// format is compressed or cannot be mapped; those codecs report their own decode errors.
int64_t availablePcmFrames(const juce::File &, int64_t declared);
// First frame holding a NaN/Inf sample in floating-point audio, or -1 (none, integer PCM, or the
// file exceeds maximumBytes of decoded samples).
int64_t firstNonFiniteFrame(juce::AudioFormatReader &, int64_t maximumBytes = 512LL * 1024 * 1024);

// Newest catalog schema this build writes; older catalogs are backed up before migration.
inline constexpr int64_t currentSchemaVersion = 9;
// "<catalog>.v<N>.bak": the complete pre-migration copy of schema N (PRJ-04). Newest first.
juce::File catalogBackupFile(const juce::File &catalog, int64_t schemaVersion);
juce::Array<juce::File> catalogBackups(const juce::File &catalog);
// Replaces a closed catalog with a backup. The replaced catalog is kept as
// "<catalog>.before-restore-<time>", never deleted.
bool restoreCatalogBackup(const juce::File &catalog, const juce::File &backup, juce::String &error);

// Each connection belongs to exactly one worker. UI and audio never call SQLite.
class Catalog
{
  public:
    explicit Catalog(const juce::File &, bool readOnly = false,
                     std::function<void()> beforeMigrationCommit = {});
    ~Catalog();
    Catalog(const Catalog &) = delete;
    Catalog &operator=(const Catalog &) = delete;
    std::vector<Root> roots();
    CollectionState collections();
    bool bookmarkFavorite(const BookmarkRequest &);
    void editCollections(const CollectionEdit &);
    std::vector<StoredRegion> acousticWindows(const Asset &, const juce::String &model,
                                              const juce::String &prep, const std::function<bool()> &cancel);
    juce::StringArray dismissedAcoustic(const Asset &, const juce::String &policy);
    void snapshotMetadata(const Asset &, const juce::var &embedded);
    void providerMetadata(const Asset &, const juce::var &verified);
    juce::var describeMetadata(const juce::String &id);
    void editMetadata(const CollectionEdit &);
    juce::var metadataManifest(const std::vector<BookmarkRequest> &);
    void importMetadata(const juce::var &);
    // LIB-08 organization backup. Import returns a human-readable report of what was restored/skipped.
    juce::var exportOrganization();
    // Local relevance feedback for AI search: +1 good / -1 poor per (normalized query, asset).
    // value 0 removes one rating; an empty asset with value 0 clears all feedback.
    // M13 measured properties and captions (derived; regenerated when the source revision changes).
    std::vector<Asset> pendingFeatures(int limit);
    void storeFeatures(const Asset &, const AcousticFeatures *, const juce::String &error = {});
    std::vector<Asset> pendingCaptions(const juce::String &model, const juce::String &preprocessing, int limit);
    void storeCaption(const Asset &, const juce::String &caption, const juce::var &descriptors);
    juce::var featuresFor(const juce::String &id);
    std::map<juce::String, int> searchFeedback(const juce::String &query);
    void setSearchFeedback(const juce::String &query, const juce::String &asset, int value);
    juce::String importOrganization(const juce::var &);

    void setSemanticFilter(juce::String q)
    {
        semanticFilter = std::move(q);
    }
    bool restrictedRanking() const
    {
        return activeScope.isNotEmpty() || semanticFilter.isNotEmpty();
    }
    void setScope(const juce::String &value)
    {
        activeScope = value;
    }
    const juce::String &scope() const
    {
        return activeScope;
    }
    ScopeRanges scopeRanges(const juce::String &root = {});
    std::vector<Asset> expandScope(const std::vector<Asset> &);
    Asset referenceAsset(const juce::String &);

    Root addRoot(const juce::File &);
    Root addRootRecord(const juce::File &);
    void removeEmptyRoot(const juce::String &);
    void rootState(const Root &);
    void begin();
    void commit();
    void rollback();
    bool discover(const Root &, const juce::String &relative, const FileStamp &, int64_t scan,
                  bool legacyRelink = true, const juce::String &confirmedRename = {});
    void finishScan(const Root &, int64_t scan);
    std::vector<Asset> pending(int limit = 24);
    bool setLayoutOverride(const juce::String &, int64_t, const ChannelLayout &);
    void metadata(const Asset &, double duration, int channels, double rate, const juce::String &error,
                  int64_t sourceSamples = 0);
    std::vector<Asset> search(const juce::String &, const juce::String &root = {}, int limit = 1000,
                              int offset = 0);
    int countMatches(const juce::String &, const juce::String &root = {});
    void materialize(const juce::String &, const juce::String &root = {}, bool empty = false);
    std::vector<Asset> page(int offset, int limit);
    int reconcileBrowse(); // Remove deleted identities while retaining remaining order.
    Asset asset(const juce::String &id);
    int promote(const std::vector<Asset> &prefix, bool keepLexicalTail = true);
    void seedAnalysis(const juce::String &model, const juce::String &preprocessing,
                      const juce::String &assetId = {});
    std::optional<AnalysisTask> nextAnalysis(const juce::String &model, const juce::String &preprocessing,
                                             const juce::String &preferred = {});
    bool commitAnalysis(const AnalysisUpdate &);
    AnalysisCounts analysisCounts(const juce::String &model, const juce::String &preprocessing);
    void retryAnalysis(const juce::String &model, const juce::String &preprocessing);
    IndexState indexState();
    juce::StringArray indexChanges(int64_t since);
    void visitRegions(const juce::String &model, const juce::String &preprocessing, const juce::String &asset,
                      const std::function<void(const StoredRegion &)> &);
    std::vector<Asset> semanticSearch(const std::vector<float> &, const juce::String &model,
                                      const juce::String &preprocessing, const juce::String &root = {},
                                      int limit = 100, RetrievalMetrics *metrics = nullptr,
                                      const juce::String &excludeAsset = {});
    Asset existing(const juce::String &root, const juce::String &relative);
    std::vector<Asset> inodeCandidates(const juce::String &root, int64_t inode);
    std::vector<Asset> pendingRoot(const juce::String &, int limit);
    DirectoryRecord directory(const juce::String &root, const juce::String &relative);
    void directoryDone(const Root &, const DirectoryRecord &, int64_t scan);
    void removeTree(const juce::String &root, const juce::String &relative);
    void cancelWhen(const std::atomic<uint64_t> *generation, uint64_t expected);
    int count();
    void exec(const char *);

  private:
    void backupBeforeMigration(const juce::File &catalog, int64_t schemaVersion);
    juce::var featuresForUnchecked(const juce::String &id);
    juce::String activeScope, semanticFilter;
    bool scopedBrowse = false;
    juce::String referenceWhere(const juce::String &, const juce::String &);
    juce::String metadataWhere(const juce::String &, const juce::String &);
    void indexMetadata(const Asset &);
    bool metadataSchema = false;
    std::vector<Asset> scopedRows(const juce::String &, const juce::String &, int, int);
    void scopedMaterialize(const juce::String &, const juce::String &, bool);
    juce::String ensureReference(const BookmarkRequest &);
    void applyCollectionPatch(const juce::var &);
    sqlite3 *db = nullptr;
    juce::String columns;
    const std::atomic<uint64_t> *cancellation = nullptr;
    uint64_t expectedGeneration = 0;
    int analysisRootCursor = 0;
};
} // namespace sp
