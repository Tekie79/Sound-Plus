#pragma once
#include <CoreMIDI/CoreMIDI.h>
#include <chrono>
#include <thread>
namespace sp
{
// CoreMIDI's server can briefly refuse new clients while it starts, or while it winds down after
// another process (e.g. a SoundPlus window that just quit) disposed its client. Creation is retried
// for a bounded time; the final OSStatus is returned so callers can report it. Never call this on
// a real-time thread.
inline OSStatus createMidiClient(CFStringRef name, MIDINotifyProc notify, void *context, MIDIClientRef *client,
                                 int attempts = 30, std::chrono::milliseconds pause = std::chrono::milliseconds(100))
{
    OSStatus status = noErr;
    for (int i = 0; i < attempts; ++i)
    {
        *client = 0;
        status = MIDIClientCreate(name, notify, context, client);
        if (status == noErr && *client != 0)
            return noErr;
        std::this_thread::sleep_for(pause);
    }
    return status == noErr ? (OSStatus)kMIDIServerStartErr : status;
}
inline OSStatus createMidiSource(MIDIClientRef client, CFStringRef name, MIDIEndpointRef *source,
                                 int attempts = 30, std::chrono::milliseconds pause = std::chrono::milliseconds(100))
{
    OSStatus status = noErr;
    for (int i = 0; i < attempts; ++i)
    {
        *source = 0;
        status = MIDISourceCreate(client, name, source);
        if (status == noErr && *source != 0)
            return noErr;
        std::this_thread::sleep_for(pause);
    }
    return status == noErr ? (OSStatus)kMIDIServerStartErr : status;
}
// Test harness only: CoreMIDI's -304 refusal sticks to the process that connected during
// MIDIServer's idle exit. A short-lived probe child (`<exe> --midi-probe`) absorbs that risk; once a
// probe connects, the server stays up for ~5 s, so the caller's own client then connects safely.
inline int midiProbeMain()
{
    MIDIClientRef client = 0;
    const auto status = MIDIClientCreate(CFSTR("SoundPlus MIDI probe"), nullptr, nullptr, &client);
    if (status == noErr)
        MIDIClientDispose(client);
    return status == noErr ? 0 : 1;
}
} // namespace sp
