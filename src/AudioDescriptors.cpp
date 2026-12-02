#include "AudioDescriptors.h"
#include "ModelPack.h"
#include "NativePresetsData.h"
#include <algorithm>
namespace sp
{
namespace
{
std::array<float, 512> decodeVector(const juce::String &base64)
{
    juce::MemoryOutputStream bytes;
    if (!juce::Base64::convertFromBase64(bytes, base64) || bytes.getDataSize() != 2048)
        throw std::runtime_error("Invalid descriptor prototype");
    std::array<float, 512> v{};
    std::memcpy(v.data(), bytes.getData(), 2048);
    return v;
}
float dot(const std::array<float, 512> &a, const std::array<float, 512> &b)
{
    float s = 0;
    for (size_t i = 0; i < 512; ++i)
        s += a[i] * b[i];
    return s;
}
} // namespace
const std::vector<std::pair<juce::String, std::vector<DescriptorPrototype>>> &descriptorBank()
{
    static const auto bank = []
    {
        std::vector<std::pair<juce::String, std::vector<DescriptorPrototype>>> out;
        int size = 0;
        const char *raw = NativePresetData::getNamedResource("descriptorsv1_json", size);
        if (!raw)
            return out;
        auto json = juce::JSON::parse(juce::String::fromUTF8(raw, size));
        if ((int)json["version"] != 1 || json["model"].toString() != modelId() ||
            json["preprocessing"].toString() != preprocessingId())
            return out; // Different embedding space: never compare across spaces.
        for (auto group : {"source", "action"})
        {
            std::vector<DescriptorPrototype> rows;
            if (auto *a = json["groups"][group].getArray())
                for (auto &row : *a)
                    rows.push_back({row["term"].toString(), decodeVector(row["vector"].toString())});
            out.emplace_back(group, std::move(rows));
        }
        return out;
    }();
    return bank;
}
DescriptorResult rankDescriptors(const std::vector<StoredRegion> &windows,
                                 const std::vector<std::pair<juce::String, std::vector<DescriptorPrototype>>> &groups,
                                 float floor, float margin)
{
    DescriptorResult result;
    if (windows.empty())
        return result;
    for (const auto &[group, prototypes] : groups)
    {
        std::vector<DescriptorChoice> scored;
        for (const auto &p : prototypes)
        {
            std::vector<float> s;
            for (const auto &w : windows)
                s.push_back(dot(p.vector, w.vector));
            std::sort(s.begin(), s.end(), std::greater<>());
            const size_t k = std::min<size_t>(3, s.size());
            float mean = 0;
            for (size_t i = 0; i < k; ++i)
                mean += s[i] / (float)k;
            scored.push_back({group, p.term, 0.65f * s.front() + 0.35f * mean});
        }
        std::sort(scored.begin(), scored.end(), [](auto &a, auto &b)
                  { return a.score != b.score ? a.score > b.score : a.term < b.term; });
        for (size_t i = 0; i < std::min<size_t>(3, scored.size()); ++i)
            result.ranked.push_back(scored[i]);
        if (!scored.empty() && scored[0].score >= floor && (scored.size() < 2 || scored[0].score - scored[1].score >= margin))
            result.chosen.push_back(scored[0]);
    }
    return result;
}
juce::String DescriptorResult::caption(const juce::StringArray &measured) const
{
    juce::String source, action;
    for (const auto &c : chosen)
        (c.group == "source" ? source : action) = c.term;
    juce::String head = source.isNotEmpty() && action.isNotEmpty() ? source + " " + action
                        : source.isNotEmpty()                      ? source
                                                                   : action;
    juce::StringArray parts;
    if (head.isNotEmpty())
        parts.add(head);
    parts.addArray(measured);
    return parts.joinIntoString(", ");
}
juce::var DescriptorResult::toJson() const
{
    juce::Array<juce::var> rows;
    for (const auto &c : ranked)
    {
        auto v = juce::var(new juce::DynamicObject());
        v.getDynamicObject()->setProperty("group", c.group);
        v.getDynamicObject()->setProperty("term", c.term);
        v.getDynamicObject()->setProperty("score", c.score);
        v.getDynamicObject()->setProperty("chosen", std::any_of(chosen.begin(), chosen.end(), [&](auto &x)
                                                                { return x.term == c.term && x.group == c.group; }));
        rows.add(v);
    }
    auto o = juce::var(new juce::DynamicObject());
    o.getDynamicObject()->setProperty("version", 1);
    o.getDynamicObject()->setProperty("model", modelId());
    o.getDynamicObject()->setProperty("ranked", rows);
    return o;
}
} // namespace sp
