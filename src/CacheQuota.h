#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
namespace sp
{
// Cache quota (derived data only). Trims regenerable files in a cache folder, least recently used
// first, until the folder fits limitBytes. Only files matching `pattern` directly inside the folder
// are eligible, so source media, takes and catalog files can never be removed. limitBytes <= 0 means
// unlimited. Runs on a background thread; readers holding an open file are unaffected (unlink).
struct CacheTrimResult
{
    int64_t bytesBefore = 0, bytesAfter = 0;
    int filesRemoved = 0;
};
inline CacheTrimResult trimDerivedCache(const juce::File &folder, int64_t limitBytes,
                                        const juce::String &pattern = "*-peaks-v*.bin")
{
    CacheTrimResult result;
    if (!folder.isDirectory())
        return result;
    auto files = folder.findChildFiles(juce::File::findFiles, false, pattern);
    for (auto &f : files)
        result.bytesBefore += f.getSize();
    result.bytesAfter = result.bytesBefore;
    if (limitBytes <= 0 || result.bytesBefore <= limitBytes)
        return result;
    // Oldest access first; fall back to modification time where access times are not maintained.
    std::sort(files.begin(), files.end(),
              [](const juce::File &a, const juce::File &b)
              {
                  auto at = std::max(a.getLastAccessTime(), a.getLastModificationTime());
                  auto bt = std::max(b.getLastAccessTime(), b.getLastModificationTime());
                  return at < bt;
              });
    for (auto &f : files)
    {
        if (result.bytesAfter <= limitBytes)
            break;
        auto size = f.getSize();
        if (f.deleteFile())
        {
            result.bytesAfter -= size;
            ++result.filesRemoved;
        }
    }
    return result;
}
} // namespace sp
