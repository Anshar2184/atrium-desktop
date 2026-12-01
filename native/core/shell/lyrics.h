// The lyrics of the playing track, shown in the bar's now-playing entry. NetEase Cloud Music's own
// (music.163.com's lyric API), fetched by the track's id in the player's queue (netease_tracks.h) and
// kept for the recent tracks; a timed LRC parsed into lines. The first ask sends a fetch off on its
// own thread (the media worker's does not wait for the network); null until the answer is in.
#pragma once

#include "shell/media_timeline.h"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace atrium {

// The entry shows at most this many characters of a line; a longer one scrolls through.
inline constexpr size_t kLyricChars = 8;

// The lyric's size (px), of the bar's height; the same number sizes the entry's room for it.
inline constexpr float LyricFontOf(float barH) { return barH * 0.26f; }

struct LyricLine {
    int64_t timeUs = 0; // from the track's start
    std::wstring text;  // without the timestamps, trimmed
};

struct LyricDoc {
    std::vector<LyricLine> lines; // by time, without the empty ones
    // The line `positionUs` is in (the last that began), or the first past it; -1: before the first.
    int LineAt(int64_t positionUs) const;
};

// What the bar's entry draws with: the track's lines and the timeline to find the current one by.
struct MusicLyrics {
    std::shared_ptr<const LyricDoc> doc; // null: no lyrics for this track (yet)
    MediaTimeline timeline;
};

class LyricCache {
public:
    // The track's lines from the cache; the first ask sends a fetch off (its answer lands in the
    // cache for the next ask) and returns null meanwhile.
    std::shared_ptr<const LyricDoc> Get(const std::wstring& trackId);

private:
    std::mutex lock_;
    std::map<std::wstring, std::shared_ptr<const LyricDoc>> cache_; // a null value: asked and not found
    std::map<std::wstring, uint64_t> askedMs_;                      // failed asks, not before their retry
    std::set<std::wstring> inFlight_;                               // fetches out now
};

LyricCache& Lyrics(); // the process's cache (the media worker's alone)

} // namespace atrium
