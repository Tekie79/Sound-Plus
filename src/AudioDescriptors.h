#pragma once
#include "Catalog.h"
#include <array>
#include <vector>
namespace sp
{
// M13: zero-shot audio descriptors from cached CLAP audio embeddings and a pinned text-prototype bank
// (resources/descriptors-v1.json). Captions are suggestions ("AI, unverified"), never authored metadata.
struct DescriptorPrototype
{
    juce::String term;
    std::array<float, 512> vector{};
};
struct DescriptorChoice
{
    juce::String group, term;
    float score = 0;
};
struct DescriptorResult
{
    std::vector<DescriptorChoice> chosen;            // At most one per group, only when unambiguous.
    std::vector<DescriptorChoice> ranked;            // Top 3 per group, for transparency.
    juce::String caption(const juce::StringArray &measuredWords) const;
    juce::var toJson() const;
};
// Picks per group the term whose aggregate similarity (0.65·best window + 0.35·mean of top 3) is at
// least `floor` and beats the runner-up by `margin`; otherwise the group is left out.
DescriptorResult rankDescriptors(const std::vector<StoredRegion> &windows,
                                 const std::vector<std::pair<juce::String, std::vector<DescriptorPrototype>>> &groups,
                                 float floor = 0.22f, float margin = 0.015f);
// The bundled bank; empty when it was built for a different model/preprocessing.
const std::vector<std::pair<juce::String, std::vector<DescriptorPrototype>>> &descriptorBank();
} // namespace sp
