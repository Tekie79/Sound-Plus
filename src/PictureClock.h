#pragma once
#include "DesignModel.h"
namespace sp
{
// M12: exact mapping between design samples and picture frames/time (integer rational arithmetic).
// Picture frame n starts at design sample offset + ceil(n · rate · den / num).
inline int64_t pictureFrameToSample(const PictureLink &p, int64_t frame, int64_t sampleRate)
{
    const __int128 n = (__int128)frame * sampleRate * p.fpsDen, d = p.fpsNum;
    __int128 q = n / d;
    if (n > 0 && q * d != n)
        ++q;
    return p.offsetSample + (int64_t)q;
}
// The picture frame that contains a design sample (floor); negative before the picture starts.
inline int64_t sampleToPictureFrame(const PictureLink &p, int64_t sample, int64_t sampleRate)
{
    const __int128 n = (__int128)(sample - p.offsetSample) * p.fpsNum, d = (__int128)sampleRate * p.fpsDen;
    __int128 q = n / d;
    if (n < 0 && q * d != n)
        --q;
    return (int64_t)q;
}
inline double sampleToPictureSeconds(const PictureLink &p, int64_t sample, int64_t sampleRate)
{
    return (double)(sample - p.offsetSample) / (double)sampleRate;
}
// HH:MM:SS:FF (non-drop) or HH:MM:SS;FF (drop-frame for 29.97/59.94) for an absolute frame count.
inline juce::String pictureTimecode(int64_t frame, int64_t fpsNum, int64_t fpsDen, bool drop)
{
    const int64_t nominal = (fpsNum + fpsDen / 2) / fpsDen;
    if (frame < 0)
        return "-" + pictureTimecode(-frame, fpsNum, fpsDen, drop);
    if (drop && nominal % 30 == 0)
    {
        const int64_t skipped = nominal / 15, perMinute = nominal * 60 - skipped, perTen = nominal * 600 - skipped * 9;
        const auto tens = frame / perTen, rest = frame % perTen;
        frame += skipped * 9 * tens;
        if (rest > skipped)
            frame += skipped * ((rest - skipped) / perMinute);
    }
    const auto ff = frame % nominal, ss = frame / nominal % 60, mm = frame / (nominal * 60) % 60,
               hh = frame / (nominal * 3600) % 24;
    return juce::String::formatted("%02d:%02d:%02d%c%02d", (int)hh, (int)mm, (int)ss, drop ? ';' : ':', (int)ff);
}
} // namespace sp
