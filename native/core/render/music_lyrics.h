// The bar's now-playing entry's lyrics: what the render side needs to find the line the track is in.
// The shell's lyric document (shell/lyrics.h) is copied into this by ExtrasHost, with the timeline's
// plain numbers, because the render layer and the shell do not see each other's headers.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace atrium {

// The entry shows at most this many characters of a line; a longer one scrolls through.
inline constexpr size_t kLyricChars = 8;

// The lyric's size (px), of the bar's height; the same number sizes the entry's room for it.
constexpr float LyricFontOf(float barH) { return barH * 0.26f; }

struct MusicLyricLine {
    int64_t timeUs = 0; // from the track's start
    std::wstring text;
};

struct MusicLyrics {
    std::vector<MusicLyricLine> lines; // by time
    // The timeline the shell interpolates (shell/media_timeline.h), as plain numbers.
    int64_t startUs = 0, endUs = 0, anchorPosUs = 0;
    double anchorMs = 0, rate = 1;

    // Where the track is at `nowMs` (ClockMs), as the card's progress shows it.
    int64_t PositionUs(double nowMs) const
    {
        int64_t pos = anchorPosUs;
        if (std::isfinite(nowMs) && std::isfinite(anchorMs) && std::isfinite(rate)) {
            const double deltaUs = (nowMs - anchorMs) * 1000.0 * rate;
            if (std::isfinite(deltaUs))
                pos += static_cast<int64_t>(std::llround(deltaUs));
        }
        if (endUs > startUs)
            return std::clamp(pos, startUs, endUs);
        return pos;
    }

    // The line `positionUs` is in (the last that began), or the first past it; -1: before the first.
    int LineAt(int64_t positionUs) const
    {
        if (lines.empty())
            return -1;
        size_t lo = 0, hi = lines.size();
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (lines[mid].timeUs <= positionUs)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo == 0 ? -1 : int(lo - 1);
    }
};

} // namespace atrium
