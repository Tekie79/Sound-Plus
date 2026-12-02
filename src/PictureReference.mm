#include "PictureReference.h"
#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreMedia/CoreMedia.h>
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <array>
#include <cmath>
#pragma clang diagnostic ignored "-Wdeprecated-declarations" // Synchronous track access on worker threads.
namespace sp
{
namespace
{
std::pair<int64_t, int64_t> rationalFps(AVAssetTrack *video)
{
    const CMTime frame = video.minFrameDuration;
    if (CMTIME_IS_VALID(frame) && frame.value > 0 && frame.timescale > 0)
    {
        int64_t num = frame.timescale, den = frame.value;
        const auto g = std::gcd(num, den);
        num /= g;
        den /= g;
        // Common NTSC rates are reported as e.g. 2997/100; normalise to the exact 1001 form.
        const double fps = (double)num / (double)den;
        for (int base : {24, 30, 48, 60, 120})
            if (std::abs(fps - base * 1000.0 / 1001.0) < 0.002)
                return {base * 1000, 1001};
        return {num, den};
    }
    const double nominal = video.nominalFrameRate;
    for (int base : {24, 30, 48, 60, 120})
        if (std::abs(nominal - base * 1000.0 / 1001.0) < 0.01)
            return {base * 1000, 1001};
    return {(int64_t)std::llround(nominal), 1};
}
} // namespace
PictureInfo inspectPicture(const juce::File &file)
{
    PictureInfo info;
    @autoreleasepool
    {
        if (!file.existsAsFile())
        {
            info.error = "Picture file not found";
            return info;
        }
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.getFullPathName().toRawUTF8()]];
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey : @YES}];
        AVAssetTrack *video = [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
        if (!video)
        {
            info.error = "No video track in " + file.getFileName();
            return info;
        }
        const auto [num, den] = rationalFps(video);
        if (num <= 0 || den <= 0)
        {
            info.error = "Unknown frame rate";
            return info;
        }
        info.fpsNum = num;
        info.fpsDen = den;
        info.width = (int)std::lround(video.naturalSize.width);
        info.height = (int)std::lround(video.naturalSize.height);
        info.seconds = CMTimeGetSeconds(asset.duration);
        info.frames = (int64_t)std::llround(info.seconds * (double)num / (double)den);
        if (AVAssetTrack *tc = [[asset tracksWithMediaType:AVMediaTypeTimecode] firstObject])
        {
            auto desc = (__bridge CMFormatDescriptionRef)tc.formatDescriptions.firstObject;
            if (desc)
            {
                info.dropFrame = (CMTimeCodeFormatDescriptionGetTimeCodeFlags(desc) & kCMTimeCodeFlag_DropFrame) != 0;
                const auto subtype = CMFormatDescriptionGetMediaSubType(desc);
                NSError *error = nil;
                AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:&error];
                AVAssetReaderTrackOutput *output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:tc
                                                                                             outputSettings:nil];
                if (reader && [reader canAddOutput:output])
                {
                    [reader addOutput:output];
                    // The reader may first deliver empty marker buffers (0 samples); skip to real data.
                    CMSampleBufferRef sample = nullptr;
                    if ([reader startReading])
                        for (int attempt = 0; attempt < 8 && (sample = [output copyNextSampleBuffer]); ++attempt)
                        {
                            if (CMSampleBufferGetNumSamples(sample) > 0 && CMSampleBufferGetDataBuffer(sample))
                                break;
                            CFRelease(sample);
                            sample = nullptr;
                        }
                    if (sample)
                        {
                            CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
                            if (subtype == kCMTimeCodeFormatType_TimeCode64)
                            {
                                int64_t be = 0;
                                if (block && CMBlockBufferCopyDataBytes(block, 0, 8, &be) == noErr)
                                {
                                    info.firstFrame = (int64_t)CFSwapInt64BigToHost((uint64_t)be);
                                    info.hasTimecode = true;
                                }
                            }
                            else
                            {
                                int32_t be = 0;
                                if (block && CMBlockBufferCopyDataBytes(block, 0, 4, &be) == noErr)
                                {
                                    info.firstFrame = (int32_t)CFSwapInt32BigToHost((uint32_t)be);
                                    info.hasTimecode = true;
                                }
                            }
                            CFRelease(sample);
                        }
                    [reader cancelReading];
                }
            }
        }
        info.valid = true;
    }
    return info;
}
std::vector<PictureEvent> detectPictureEvents(const std::vector<float> &cut, const std::vector<float> &persist,
                                              const std::vector<float> &hit)
{
    const auto n = (int64_t)cut.size();
    auto robust = [&](const std::vector<float> &v, int64_t i, float &median, float &mad)
    {
        std::vector<float> window;
        for (int64_t k = std::max<int64_t>(1, i - 12); k <= std::min<int64_t>(n - 1, i + 12); ++k)
            if (k != i)
                window.push_back(v[(size_t)k]);
        if (window.empty())
        {
            median = mad = 0;
            return;
        }
        std::nth_element(window.begin(), window.begin() + (long)window.size() / 2, window.end());
        median = window[window.size() / 2];
        for (auto &x : window)
            x = std::abs(x - median);
        std::nth_element(window.begin(), window.begin() + (long)window.size() / 2, window.end());
        mad = window[window.size() / 2];
    };
    std::vector<PictureEvent> cuts, hits;
    // Cuts: a large, local-maximum histogram change that persists (a flash returns to the old image).
    for (int64_t i = 1; i < n; ++i)
    {
        float median, mad;
        robust(cut, i, median, mad);
        const float threshold = std::max(0.25f, median + 8 * mad + 0.05f);
        const bool peak = cut[(size_t)i] >= cut[(size_t)(i - 1)] && (i + 1 >= n || cut[(size_t)i] >= cut[(size_t)(i + 1)]);
        if (cut[(size_t)i] > threshold && peak && persist[(size_t)i] > 0.7f * threshold)
        {
            if (!cuts.empty() && i - cuts.back().frame < 6) // Minimum shot length: keep the stronger.
            {
                if (cut[(size_t)i] > cuts.back().score)
                    cuts.back() = {"cut", i, cut[(size_t)i]};
                continue;
            }
            cuts.push_back({"cut", i, cut[(size_t)i]});
        }
    }
    auto nearCut = [&](int64_t i)
    {
        return std::any_of(cuts.begin(), cuts.end(), [&](auto &c) { return std::abs(c.frame - i) <= 2; });
    };
    // Hits: motion-energy / flash spikes well above the local baseline, away from cuts.
    for (int64_t i = 1; i < n; ++i)
    {
        if (nearCut(i))
            continue;
        float median, mad;
        robust(hit, i, median, mad);
        // Onset detection: the first frame of an excursion above the threshold marks the hit (a sync
        // point is where the event starts, not where its energy peaks).
        const float threshold = std::max(0.04f, 6 * 1.4826f * mad);
        const bool onset = hit[(size_t)i] - median > threshold && hit[(size_t)(i - 1)] - median <= threshold;
        if (onset)
        {
            float strongest = hit[(size_t)i];
            for (int64_t k = i + 1; k < std::min(n, i + 3); ++k)
                strongest = std::max(strongest, hit[(size_t)k]);
            const float z = (strongest - median) / (1.4826f * mad + 1e-3f);
            if (!hits.empty() && i - hits.back().frame < 8) // Minimum spacing: keep the earlier onset.
                continue;
            hits.push_back({"hit", i, z});
        }
    }
    std::vector<PictureEvent> all = cuts;
    all.insert(all.end(), hits.begin(), hits.end());
    std::sort(all.begin(), all.end(), [](auto &a, auto &b) { return a.frame < b.frame; });
    return all;
}
PictureAnalysis analysePicture(const juce::File &file, const std::function<bool()> &cancelled,
                               const std::function<void(double)> &progress)
{
    constexpr int gridW = 96, gridH = 54, bins = 32;
    PictureAnalysis result;
    std::vector<std::array<float, bins>> histograms;
    std::vector<float> previousLuma, luma(gridW * gridH);
    @autoreleasepool
    {
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.getFullPathName().toRawUTF8()]];
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:nil];
        AVAssetTrack *video = [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
        if (!video)
            throw std::runtime_error("No video track to analyse");
        NSError *error = nil;
        AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:&error];
        AVAssetReaderTrackOutput *output = [AVAssetReaderTrackOutput
            assetReaderTrackOutputWithTrack:video
                             outputSettings:@{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)}];
        output.alwaysCopiesSampleData = NO;
        if (!reader || ![reader canAddOutput:output])
            throw std::runtime_error("Cannot decode the picture for analysis");
        [reader addOutput:output];
        if (![reader startReading])
            throw std::runtime_error("Cannot start decoding the picture");
        const double expected = std::max(1.0, CMTimeGetSeconds(asset.duration) * video.nominalFrameRate);
        while (true)
        {
            if (cancelled && cancelled())
            {
                [reader cancelReading];
                throw std::runtime_error("Picture analysis cancelled");
            }
            CMSampleBufferRef sample = [output copyNextSampleBuffer];
            if (!sample)
                break;
            CVImageBufferRef image = CMSampleBufferGetImageBuffer(sample);
            if (image)
            {
                CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
                const auto *base = (const uint8_t *)CVPixelBufferGetBaseAddress(image);
                const auto stride = CVPixelBufferGetBytesPerRow(image);
                const auto w = CVPixelBufferGetWidth(image), h = CVPixelBufferGetHeight(image);
                std::array<float, bins> histogram{};
                for (int y = 0; y < gridH; ++y)
                    for (int x = 0; x < gridW; ++x)
                    {
                        const auto *px = base + (size_t)((y * 2 + 1) * (int)h / (gridH * 2)) * stride +
                                         (size_t)((x * 2 + 1) * (int)w / (gridW * 2)) * 4;
                        const float v = 0.114f * px[0] + 0.587f * px[1] + 0.299f * px[2]; // BGRA
                        luma[(size_t)(y * gridW + x)] = v;
                        histogram[(size_t)std::min(bins - 1, (int)(v * bins / 256.f))] += 1.f / (gridW * gridH);
                    }
                CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
                float diff = 0;
                if (!previousLuma.empty())
                    for (size_t k = 0; k < luma.size(); ++k)
                        diff += std::abs(luma[k] - previousLuma[k]);
                result.hitScore.push_back(previousLuma.empty() ? 0.f : diff / (float)luma.size() / 255.f);
                previousLuma = luma;
                histograms.push_back(histogram);
            }
            CFRelease(sample);
            if (progress && histograms.size() % 48 == 0)
                progress(std::min(1.0, (double)histograms.size() / expected));
        }
        if (reader.status == AVAssetReaderStatusFailed)
            throw std::runtime_error("Picture decoding failed");
    }
    auto l1 = [](const std::array<float, bins> &a, const std::array<float, bins> &b)
    {
        float d = 0;
        for (int k = 0; k < bins; ++k)
            d += std::abs(a[(size_t)k] - b[(size_t)k]);
        return 0.5f * d;
    };
    const auto n = histograms.size();
    result.frames = (int64_t)n;
    result.cutScore.assign(n, 0.f);
    result.persistScore.assign(n, 0.f);
    for (size_t i = 1; i < n; ++i)
    {
        result.cutScore[i] = l1(histograms[i], histograms[i - 1]);
        // Two frames after vs two before the boundary: a cut persists, a flash (in and out) does not.
        result.persistScore[i] = l1(histograms[std::min(n - 1, i + 2)], histograms[i >= 2 ? i - 2 : 0]);
    }
    result.events = detectPictureEvents(result.cutScore, result.persistScore, result.hitScore);
    return result;
}

struct PictureView::Impl
{
    AVPlayer *player = nil;
    AVPlayerLayer *layer = nil;
    NSView *view = nil;
};
PictureView::PictureView() : impl(std::make_unique<Impl>())
{
    impl->view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 640, 360)];
    impl->view.wantsLayer = YES;
    impl->layer = [AVPlayerLayer playerLayerWithPlayer:nil];
    impl->layer.videoGravity = AVLayerVideoGravityResizeAspect;
    impl->layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
    impl->view.layer = impl->layer;
    host.setView((__bridge void *)impl->view);
    addAndMakeVisible(host);
    setTitle("Picture reference");
}
PictureView::~PictureView()
{
    close();
    host.setView(nullptr);
}
bool PictureView::open(const juce::File &file)
{
    close();
    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.getFullPathName().toRawUTF8()]];
    AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey : @YES}];
    AVPlayerItem *item = [AVPlayerItem playerItemWithAsset:asset];
    impl->player = [AVPlayer playerWithPlayerItem:item];
    impl->player.muted = YES; // SoundPlus is the audio authority; picture is silent.
    impl->player.automaticallyWaitsToMinimizeStalling = NO;
    impl->layer.player = impl->player;
    return true;
}
void PictureView::close()
{
    if (impl->player)
        [impl->player pause];
    impl->layer.player = nil;
    impl->player = nil;
}
bool PictureView::ready() const
{
    return impl->player && impl->player.currentItem.status == AVPlayerItemStatusReadyToPlay;
}
void PictureView::seek(double seconds, bool exact)
{
    if (!impl->player)
        return;
    const CMTime t = CMTimeMakeWithSeconds(std::max(0.0, seconds), 600000);
    if (exact)
        [impl->player seekToTime:t toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
    else
        [impl->player seekToTime:t];
}
void PictureView::setRate(float rate)
{
    if (impl->player)
        impl->player.rate = rate;
}
double PictureView::currentSeconds() const
{
    return impl->player ? CMTimeGetSeconds(impl->player.currentTime) : 0.0;
}
void PictureView::resized()
{
    host.setBounds(getLocalBounds());
}
void PictureView::paint(juce::Graphics &g)
{
    g.fillAll(juce::Colours::black);
}
} // namespace sp
