#include "TaggedCopy.h"
#include "FileSync.h"
#include <juce_cryptography/juce_cryptography.h>
#include <fcntl.h>
#include <unistd.h>
namespace sp
{
TaggedCopy writeTaggedCopy(const juce::File &source, const juce::var &fields, const juce::File &folder,
                           const juce::String &baseName)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(source));
    if (!reader)
        throw std::runtime_error("Cannot read the source recording");
    if (!folder.isDirectory())
        throw std::runtime_error("Choose an existing folder for tagged copies");
    const auto name = juce::File::createLegalFileName(baseName.isNotEmpty() ? baseName : source.getFileNameWithoutExtension());
    TaggedCopy out{folder.getNonexistentChildFile(name, ".wav", false), {}, {}};
    out.sidecar = out.audio.withFileExtension("xml");
    const int bits = reader->usesFloatingPointData ? 32 : juce::jlimit(16, 32, (int)reader->bitsPerSample);
    const int depth = bits == 16 || bits == 24 || bits == 32 ? bits : 24;
    auto field = [&](const char *key) { return fields[juce::Identifier(key)].toString(); };
    juce::StringPairArray tags;
    tags.set(juce::WavAudioFormat::bwavDescription, field("description").substring(0, 255));
    tags.set(juce::WavAudioFormat::bwavOriginator, "SoundPlus");
    tags.set(juce::WavAudioFormat::bwavOriginationDate, juce::Time::getCurrentTime().formatted("%Y-%m-%d"));
    tags.set(juce::WavAudioFormat::bwavOriginationTime, juce::Time::getCurrentTime().formatted("%H:%M:%S"));
    // JUCE's WAV writer supports INAM/ICMT/IKEY/ISBJ/IART/ICRD but not IGNR, so the UCS category goes
    // to ISBJ (Subject) as "Category / Subcategory"; the sidecar keeps every field verbatim.
    auto subject = field("category");
    if (field("subcategory").isNotEmpty())
        subject += (subject.isEmpty() ? "" : " / ") + field("subcategory");
    for (auto [info, value] : {std::pair{"INAM", name}, {"ICMT", field("description")}, {"IKEY", field("keywords")},
                               {"ISBJ", subject}, {"IART", field("creator")}, {"ICRD", field("date")}})
        if (value.isNotEmpty())
            tags.set(info, value);
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(
            out.audio.createOutputStream().release(), reader->sampleRate, reader->numChannels, depth, tags, 0));
        if (!writer)
            throw std::runtime_error("Cannot create the tagged copy");
        if (!writer->writeFromAudioReader(*reader, 0, reader->lengthInSamples))
            throw std::runtime_error("Writing the tagged copy failed");
    }
    // Prove the audio is untouched: every decoded sample must match the source.
    std::unique_ptr<juce::AudioFormatReader> copy(formats.createReaderFor(out.audio));
    if (!copy || copy->lengthInSamples != reader->lengthInSamples || copy->numChannels != reader->numChannels)
    {
        out.audio.deleteFile();
        throw std::runtime_error("Tagged copy verification failed: length or channels differ");
    }
    juce::AudioBuffer<float> a((int)reader->numChannels, 16384), b((int)reader->numChannels, 16384);
    for (juce::int64 at = 0; at < reader->lengthInSamples; at += 16384)
    {
        const int n = (int)std::min<juce::int64>(16384, reader->lengthInSamples - at);
        reader->read(&a, 0, n, at, true, true);
        copy->read(&b, 0, n, at, true, true);
        for (int c = 0; c < a.getNumChannels(); ++c)
            if (std::memcmp(a.getReadPointer(c), b.getReadPointer(c), sizeof(float) * (size_t)n) != 0)
            {
                out.audio.deleteFile();
                throw std::runtime_error("Tagged copy verification failed: samples differ");
            }
    }
    {
        auto in = out.audio.createInputStream();
        out.sha256 = juce::SHA256(*in).toHexString();
    }
    juce::XmlElement xml("SoundPlusTaggedCopy");
    xml.setAttribute("version", 1);
    xml.setAttribute("source", source.getFullPathName());
    xml.setAttribute("copy", out.audio.getFileName());
    xml.setAttribute("sha256", out.sha256);
    if (auto *o = fields.getDynamicObject())
        for (auto &p : o->getProperties())
        {
            auto *child = xml.createNewChildElement("field");
            child->setAttribute("name", p.name.toString());
            child->addTextElement(p.value.toString());
        }
    if (!out.sidecar.replaceWithText(xml.toString()))
        throw std::runtime_error("Cannot write the sidecar");
    for (auto &file : {out.audio, out.sidecar})
    {
        const int fd = ::open(file.getFullPathName().toRawUTF8(), O_RDONLY);
        fullSync(fd);
        if (fd >= 0)
            ::close(fd);
    }
    return out;
}
} // namespace sp
