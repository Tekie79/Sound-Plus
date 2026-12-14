// M12 regressions: picture inspection (rate, frames, timecode incl. drop-frame), cut/hit detection on
// synthetic videos with known ground truth, sample<->picture clock, timecode labels, design JSON.
#include "DesignModel.h"
#include "PictureCues.h"
#include "PictureReference.h"
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#include <iostream>
#include <set>
namespace
{
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
struct Fixture
{
    int64_t fpsNum = 24, fpsDen = 1;
    int frames = 240;
    std::set<int> cuts, flashes;
    bool timecode = false, drop = false;
    int32_t firstFrame = 0;
};
// Each shot is a distinct textured pattern; a small square moves every frame so the motion baseline is
// never zero. Flash frames are pure white for one frame. ProRes Proxy keeps frames exact (intra-only).
void writeFixture(const juce::File &file, const Fixture &f)
{
    file.deleteFile();
    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.getFullPathName().toRawUTF8()]];
    NSError *error = nil;
    AVAssetWriter *writer = [AVAssetWriter assetWriterWithURL:url fileType:AVFileTypeQuickTimeMovie error:&error];
    check(writer != nil, "Create fixture writer");
    const int width = 320, height = 180;
    AVAssetWriterInput *video = [AVAssetWriterInput
        assetWriterInputWithMediaType:AVMediaTypeVideo
                       outputSettings:@{AVVideoCodecKey : AVVideoCodecTypeAppleProRes422Proxy,
                                        AVVideoWidthKey : @(width), AVVideoHeightKey : @(height)}];
    video.expectsMediaDataInRealTime = NO;
    video.mediaTimeScale = (CMTimeScale)f.fpsNum; // Otherwise 1001/24000 s frames are rounded onto a 1/24 grid.
    AVAssetWriterInputPixelBufferAdaptor *adaptor = [AVAssetWriterInputPixelBufferAdaptor
        assetWriterInputPixelBufferAdaptorWithAssetWriterInput:video
                                   sourcePixelBufferAttributes:@{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
                                                                 (id)kCVPixelBufferWidthKey : @(width),
                                                                 (id)kCVPixelBufferHeightKey : @(height)}];
    [writer addInput:video];
    const CMTime frameDuration = CMTimeMake(f.fpsDen, (int32_t)f.fpsNum);
    AVAssetWriterInput *tc = nil;
    CMTimeCodeFormatDescriptionRef tcFormat = nullptr;
    if (f.timecode)
    {
        const uint32_t quanta = (uint32_t)((f.fpsNum + f.fpsDen / 2) / f.fpsDen);
        check(CMTimeCodeFormatDescriptionCreate(kCFAllocatorDefault, kCMTimeCodeFormatType_TimeCode32, frameDuration,
                                                quanta, f.drop ? kCMTimeCodeFlag_DropFrame : 0, nullptr,
                                                &tcFormat) == noErr,
              "Timecode format");
        tc = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeTimecode outputSettings:nil
                                              sourceFormatHint:tcFormat];
        [writer addInput:tc];
        [video addTrackAssociationWithTrackOfInput:tc type:AVTrackAssociationTypeTimecode];
    }
    check([writer startWriting], "Start fixture writing");
    [writer startSessionAtSourceTime:kCMTimeZero];
    if (tc)
    {
        int32_t be = (int32_t)CFSwapInt32HostToBig((uint32_t)f.firstFrame);
        CMBlockBufferRef block = nullptr;
        CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, 4, kCFAllocatorDefault, nullptr, 0, 4,
                                           kCMBlockBufferAssureMemoryNowFlag, &block);
        CMBlockBufferReplaceDataBytes(&be, block, 0, 4);
        CMSampleTimingInfo timing{CMTimeMultiply(frameDuration, f.frames), kCMTimeZero, kCMTimeInvalid};
        size_t size = 4;
        CMSampleBufferRef sample = nullptr;
        CMSampleBufferCreate(kCFAllocatorDefault, block, true, nullptr, nullptr, tcFormat, 1, 1, &timing, 1, &size,
                             &sample);
        while (!tc.readyForMoreMediaData)
            [NSThread sleepForTimeInterval:0.002];
        check([tc appendSampleBuffer:sample], "Append timecode sample");
        CFRelease(sample);
        CFRelease(block);
        [tc markAsFinished];
    }
    int shot = 0;
    for (int n = 0; n < f.frames; ++n)
    {
        if (f.cuts.count(n))
            ++shot;
        CVPixelBufferRef buffer = nullptr;
        CVPixelBufferPoolCreatePixelBuffer(nullptr, adaptor.pixelBufferPool, &buffer);
        check(buffer != nullptr, "Fixture pixel buffer");
        CVPixelBufferLockBaseAddress(buffer, 0);
        auto *base = (uint8_t *)CVPixelBufferGetBaseAddress(buffer);
        const auto stride = CVPixelBufferGetBytesPerRow(buffer);
        const bool flash = f.flashes.count(n) > 0;
        const int brightness = 40 + (shot * 70) % 160, slope = 1 + shot % 3;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                auto *px = base + (size_t)y * stride + (size_t)x * 4;
                int v = flash ? 255 : std::clamp(brightness + ((x * slope + y * (4 - slope)) % 60) - 30, 0, 255);
                const int sx = 20 + (n * 3) % 260, sy = 70; // Moving square: steady low motion energy.
                if (!flash && x >= sx && x < sx + 20 && y >= sy && y < sy + 20)
                    v = 255 - v;
                px[0] = px[1] = px[2] = (uint8_t)v;
                px[3] = 255;
            }
        CVPixelBufferUnlockBaseAddress(buffer, 0);
        while (!video.readyForMoreMediaData)
            [NSThread sleepForTimeInterval:0.002];
        check([adaptor appendPixelBuffer:buffer withPresentationTime:CMTimeMultiply(frameDuration, n)],
              "Append fixture frame");
        CVPixelBufferRelease(buffer);
    }
    [video markAsFinished];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    if (tcFormat)
        CFRelease(tcFormat);
    check(writer.status == AVAssetWriterStatusCompleted, "Fixture written");
}
} // namespace
// Exposed for receiver QA (tests/m12_receiver.py) and manual native checks.
void writePictureFixture(const juce::File &file, int64_t num, int64_t den, int frames, const std::set<int> &cuts,
                         const std::set<int> &flashes, int32_t firstFrame, bool drop)
{
    Fixture f;
    f.fpsNum = num;
    f.fpsDen = den;
    f.frames = frames;
    f.cuts = cuts;
    f.flashes = flashes;
    f.timecode = true;
    f.firstFrame = firstFrame;
    f.drop = drop;
    writeFixture(file, f);
}
void runPictureTests(const juce::File &base)
{
    using namespace sp;
    juce::ScopedJuceInitialiser_GUI gui;
    auto root = base.getChildFile(juce::Uuid().toString());
    root.createDirectory();

    // Inspection: exact rational rate, frame count, timecode track (incl. drop-frame flag).
    struct Case
    {
        int64_t num, den;
        bool drop;
        int32_t first;
    };
    for (auto c : {Case{24000, 1001, false, 86400}, Case{25, 1, false, 90000}, Case{30000, 1001, true, 107892}})
    {
        Fixture f;
        f.fpsNum = c.num;
        f.fpsDen = c.den;
        f.frames = 96;
        f.timecode = true;
        f.drop = c.drop;
        f.firstFrame = c.first;
        auto file = root.getChildFile("inspect-" + juce::String(c.num) + ".mov");
        writeFixture(file, f);
        auto info = inspectPicture(file);
        check(info.valid && info.fpsNum == c.num && info.fpsDen == c.den, "Exact rational frame rate");
        check(info.frames == 96 && info.width == 320 && info.height == 180, "Frame count and size");
        check(info.hasTimecode && info.firstFrame == c.first && info.dropFrame == c.drop, "Timecode track start and DF flag");
    }
    check(!inspectPicture(root.getChildFile("missing.mov")).valid, "Missing picture is reported");

    // Detection on ground truth: cuts exact, flashes become hits (not cuts), no false positives.
    {
        Fixture f;
        f.fpsNum = 24000;
        f.fpsDen = 1001;
        f.frames = 288;
        f.cuts = {37, 90, 151, 152 /* within min shot length: only one */, 230};
        f.flashes = {60, 120, 200};
        auto file = root.getChildFile("spotting.mov");
        writeFixture(file, f);
        auto analysis = analysePicture(file, [] { return false; });
        check(analysis.frames == 288, "Every frame decoded");
        std::set<int64_t> cuts, hits;
        for (auto &e : analysis.events)
            (e.kind == "cut" ? cuts : hits).insert(e.frame);
        // 151 and 152 are both cuts inside the 6-frame shot minimum: exactly one of them is kept.
        const std::vector<std::set<int64_t>> expectCuts{{37}, {90}, {151, 152}, {230}};
        int truePositive = 0;
        for (auto &accepted : expectCuts)
            truePositive += std::count_if(accepted.begin(), accepted.end(), [&](auto c) { return cuts.count(c) > 0; }) == 1;
        const double precision = cuts.empty() ? 0 : (double)truePositive / (double)cuts.size(),
                     recall = (double)truePositive / (double)expectCuts.size();
        std::cout << "cuts " << cuts.size() << " hits " << hits.size() << " precision " << precision << " recall "
                  << recall << "\n";
        check(precision == 1 && recall == 1, "Cuts: F1 = 1 on the ground-truth fixture");
        for (auto flash : f.flashes)
            check(hits.count(flash) && !cuts.count(flash), "Flash is a hit at its frame, never a cut");
        check(hits.size() == f.flashes.size(), "No spurious hits from steady motion");
        bool cancelled = false;
        try
        {
            analysePicture(file, [] { return true; });
        }
        catch (const std::exception &)
        {
            cancelled = true;
        }
        check(cancelled, "Analysis honours cancellation");
    }

    // Pure detector: minimum shot length and persistence (flash) rules.
    {
        std::vector<float> cut(60, 0.02f), persist(60, 0.02f), hit(60, 0.01f);
        cut[20] = persist[20] = 0.8f; // Real cut.
        cut[23] = persist[23] = 0.6f; // Within 6 frames: suppressed.
        cut[40] = 0.8f;               // Flash-like: change does not persist.
        persist[40] = 0.05f;
        hit[40] = 0.5f;
        auto events = detectPictureEvents(cut, persist, hit);
        int cuts = 0, hitsAt40 = 0;
        for (auto &e : events)
        {
            cuts += e.kind == "cut";
            hitsAt40 += e.kind == "hit" && e.frame == 40;
        }
        check(cuts == 1 && hitsAt40 == 1, "Shot minimum and flash persistence rules");
    }

    // Clock: exact frame<->sample at NTSC rates, offsets, and timecode labels.
    for (auto [num, den] : {std::pair<int64_t, int64_t>{24000, 1001}, {25, 1}, {30000, 1001}, {60000, 1001}})
        for (int64_t rate : {44100, 48000, 96000})
        {
            PictureLink p;
            p.fpsNum = num;
            p.fpsDen = den;
            p.offsetSample = 12345;
            for (int64_t frame = 0; frame < 50000; frame += 773)
                check(sampleToPictureFrame(p, pictureFrameToSample(p, frame, rate), rate) == frame,
                      "Picture frame -> sample -> frame is exact");
            check(sampleToPictureFrame(p, 12344, rate) == -1, "Before the picture starts is negative");
        }
    check(pictureTimecode(1800, 30000, 1001, true) == "00:01:00;02" &&
              pictureTimecode(17982, 30000, 1001, true) == "00:10:00;00" &&
              pictureTimecode(86400, 24000, 1001, false) == "01:00:00:00",
          "Picture timecode labels (DF boundaries)");

    // Design JSON: picture is additive and absent when unused.
    {
        DesignDocument d;
        check(!juce::JSON::toString(designToJson(d)).contains("\"picture\""), "Unused picture is not written");
        PictureLink p;
        p.path = "/Volumes/Edit/reel1.mov";
        p.fpsNum = 24000;
        p.fpsDen = 1001;
        p.offsetSample = -48000;
        p.firstFrame = 86400;
        p.timecode = "01:00:00:00";
        d.picture = p;
        check(designFromJson(designToJson(d)).picture == d.picture, "Picture link round-trips");
    }
    {
        DesignDocument d;
        PictureLink movie;
        movie.path = "/fixtures/test.mov";
        movie.fpsNum = 25;
        d.picture = movie;
        std::vector<SpotProposal> cues{proposedCue(movie, 48000, "cut", 25, 1),
                                      proposedCue(movie, 48000, "cut", 50, 1)};
        d.picture->offsetSample = -1920;
        check(newPictureSpots(d, cues).front().frame == 46080, "Reproject negative slip");
        d.picture->offsetSample = 1920;
        d.spots = newPictureSpots(d, cues);
        check(d.spots.size() == 2 && d.spots.front().frame == 49920 && d.spots.back().frame == 97920,
              "Accept original frames after slip");
        d = designFromJson(designToJson(d));
        d.spots[0].name = "Door";
        d.picture->offsetSample = 0;
        check(newPictureSpots(d, cues).empty(), "Do not duplicate moved or renamed detections");
        cues.push_back(proposedCue(movie, 48000, "hit", 25, 1));
        check(newPictureSpots(d, cues).size() == 1, "Same frame allows another kind");
        d.spots.clear();
        d.spots.emplace_back().frame = 48000;
        check(newPictureSpots(d, cues).size() == 3, "Respect editor-owned cues");
        d.picture->path = "/fixtures/new.mov";
        check(newPictureSpots(d, cues).empty(), "Reject detections for a different picture");
    }
    std::cout << "Picture (M12): " << checks << " checks passed\n";
}
