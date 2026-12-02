#pragma once
#include "MidiClient.h"
#include <juce_core/juce_core.h>
namespace sp::qa
{
// Ensures MIDIServer is up and accepting before this process creates its first CoreMIDI client.
// Each attempt runs in a fresh child so a -304 refusal never sticks to the test process.
inline bool warmMidiServer(int timeoutMs = 15000)
{
    const auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const auto end = juce::Time::getMillisecondCounterHiRes() + timeoutMs;
    while (juce::Time::getMillisecondCounterHiRes() < end)
    {
        juce::ChildProcess probe;
        if (probe.start(juce::StringArray{exe.getFullPathName(), "--midi-probe"}, 0) &&
            probe.waitForProcessToFinish(8000) && probe.getExitCode() == 0)
            return true;
        probe.kill();
        juce::Thread::sleep(300);
    }
    return false;
}
} // namespace sp::qa
