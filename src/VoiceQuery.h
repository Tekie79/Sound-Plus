#pragma once
#include <juce_core/juce_core.h>
#include <functional>
namespace sp
{
// M13 search by voice: records `seconds` of mono 48 kHz PCM from the default input to `target`
// (after the system microphone permission), then calls `done(ok, error)` on the message thread.
// The take is a temporary query, not a Library recording.
void recordVoiceQuery(const juce::File &target, double seconds, std::function<void(bool, juce::String)> done);
} // namespace sp
