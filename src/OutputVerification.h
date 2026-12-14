#pragma once
#include "DesignModel.h"
#include "Catalog.h"
#include <juce_cryptography/juce_cryptography.h>
namespace sp
{
// A revision, file name, and existence check are insufficient for external handoff.
inline juce::String receiptStamp(const DesignOutput &o)
{
    juce::String key;
    auto add = [&](const juce::String &path, const juce::String &digest)
    {
        FileStamp stamp;
        if (digest.length() != 64 || !juce::File::isAbsolutePath(path) ||
            !fileStamp(juce::File(path), stamp) || stamp.size <= 0)
            return false;
        key += path + "|" + digest + "|" + juce::String(stamp.inode) + "|" +
               juce::String(stamp.size) + "|" + juce::String(stamp.modified) + "\\n";
        return true;
    };
    if (!add(o.path, o.sha256)) return {};
    if (auto *files = o.files.getArray())
    {
        if (files->isEmpty() || files->size() > maxBusChannels) return {};
        for (auto &item : *files)
            if (!add(item["path"].toString(), item["sha256"].toString())) return {};
    }
    return key;
}
inline bool verifyOutputReceipt(const DesignOutput &o, const juce::String &expected)
{
    if (expected.isEmpty() || receiptStamp(o) != expected) return false;
    auto matches = [](const juce::String &path, const juce::String &digest)
    {
        auto stream = juce::File(path).createInputStream();
        return stream && juce::SHA256(*stream).toHexString() == digest &&
               stream->getPosition() == stream->getTotalLength() && stream->getStatus().wasOk();
    };
    if (!matches(o.path, o.sha256)) return false;
    if (auto *files = o.files.getArray())
        for (auto &item : *files)
            if (!matches(item["path"].toString(), item["sha256"].toString())) return false;
    return receiptStamp(o) == expected;
}
} // namespace sp
