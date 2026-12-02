#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
namespace sp
{
// M13 metadata write-out. Writes `<folder>/<name>.wav` — a PCM-identical copy of `source` carrying
// the catalog fields in BWF bext (description, originator) and RIFF LIST/INFO (INAM, ICMT, IKEY,
// ISBJ = "Category / Subcategory", IART, ICRD) — plus `<name>.xml` with every field and the SHA-256 of the copy. The
// source is only read. Throws if the copy's samples differ from the source in any way.
struct TaggedCopy
{
    juce::File audio, sidecar;
    juce::String sha256;
};
TaggedCopy writeTaggedCopy(const juce::File &source, const juce::var &fields, const juce::File &folder,
                           const juce::String &baseName);
} // namespace sp
