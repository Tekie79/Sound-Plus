#include "VoiceQuery.h"
#include "MacSources.h"
#include <juce_events/juce_events.h>
#import <AVFoundation/AVFoundation.h>
namespace sp
{
void recordVoiceQuery(const juce::File &target, double seconds, std::function<void(bool, juce::String)> done)
{
    requestAudioInputPermission(
        [target, seconds, done](bool granted)
        {
            juce::MessageManager::callAsync(
                [target, seconds, done, granted]
                {
                    if (!granted)
                        return done(false, "Microphone access is off for SoundPlus (System Settings > Privacy)");
                    target.deleteFile();
                    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:target.getFullPathName().toRawUTF8()]];
                    NSDictionary *settings = @{AVFormatIDKey : @(kAudioFormatLinearPCM), AVSampleRateKey : @48000.0,
                                               AVNumberOfChannelsKey : @1, AVLinearPCMBitDepthKey : @16,
                                               AVLinearPCMIsFloatKey : @NO, AVLinearPCMIsBigEndianKey : @NO};
                    NSError *error = nil;
                    AVAudioRecorder *recorder = [[AVAudioRecorder alloc] initWithURL:url settings:settings error:&error];
                    if (!recorder || ![recorder recordForDuration:seconds])
                        return done(false, "Could not start the microphone recording");
                    // Keep the recorder alive until the duration elapses, then confirm the file.
                    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((seconds + 0.3) * NSEC_PER_SEC)),
                                   dispatch_get_main_queue(),
                                   ^{
                                       [recorder stop];
                                       const bool ok = target.existsAsFile() && target.getSize() > 44;
                                       done(ok, ok ? juce::String() : juce::String("The microphone recorded nothing"));
                                   });
                });
        });
}
} // namespace sp
