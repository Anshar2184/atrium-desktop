// The lyrics of the playing track, shown in the bar's now-playing entry. NetEase Cloud Music's own
// (music.163.com's lyric API), fetched by the track's id in the player's queue (netease_tracks.h) and
// kept for the recent tracks; a timed LRC parsed into lines. The first ask queues a fetch on the
// cache's own thread (the media worker's does not wait for the network); null until the answer is in.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace atrium {

struct LyricLine {
    int64_t timeUs = 0; // from the track's start
    std::wstring text;  // without the timestamps, trimmed
};

struct LyricDoc {
    std::vector<LyricLine> lines; // by time, without the empty ones
};

// What the fetched answers live in: one fetcher thread of its own (joined at shutdown), the recent
// tracks' documents, and a while before a track without lyrics is asked again.
class LyricCache {
public:
    LyricCache() = default;
    ~LyricCache();
    LyricCache(const LyricCache&) = delete;
    LyricCache& operator=(const LyricCache&) = delete;
    // The track's lines from the cache; the first ask queues a fetch and returns null meanwhile.
    std::shared_ptr<const LyricDoc> Get(const std::wstring& trackId);

private:
    void Run();

    std::mutex lock_;
    std::map<std::wstring, std::shared_ptr<const LyricDoc>> cache_; // a null value: asked and not found
    std::map<std::wstring, uint64_t> askedMs_;                      // failed asks, not before their retry
    std::set<std::wstring> waiting_;                                // queued for the fetcher
    std::vector<std::wstring> queue_;
    std::condition_variable workerIdle_; // the fetcher's, when the queue is empty
    std::thread worker_;                 // started with the first ask
    bool stopping_ = false;
};

LyricCache& Lyrics(); // the process's cache (the media worker's alone)

} // namespace atrium
