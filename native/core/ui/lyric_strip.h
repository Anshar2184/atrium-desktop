// The top lyric strip: a thin, click-through band along the primary display's top edge that shows
// the playing track's current lyric line, like a macOS menu-bar now-playing. Independent of the
// dock (which keeps its own entry); fed render-side MusicLyrics by ExtrasHost from the media watcher.
#pragma once

#include "render/music_lyrics.h"
#include "ui/surface.h"

#include <windows.h>

#include <memory>

namespace atrium {

class LyricStrip {
public:
    explicit LyricStrip(HINSTANCE instance);
    ~LyricStrip();
    LyricStrip(const LyricStrip&) = delete;
    LyricStrip& operator=(const LyricStrip&) = delete;

    // UI thread. Show at the primary display's top edge / hide entirely.
    void SetVisible(bool visible);
    bool Visible() const { return shown_; }
    // New lyric document (nullptr: no track / no lines). The strip keeps drawing the old line until this.
    void SetLyrics(std::shared_ptr<const MusicLyrics> lyrics);
    // The playing state, so a paused track holds its line instead of scrolling.
    void SetPlaying(bool playing) { playing_ = playing; }

private:
    void Paint(Canvas& c);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& r);
    float DesiredWidthDip() const; // the band hugs the current line (up to eight characters)
    static constexpr UINT_PTR kTickTimer = 0x4E51;
    static constexpr UINT kTickMs = 90; // smooth enough for the scroll

    Surface surface_;
    std::shared_ptr<const MusicLyrics> lyrics_;
    float widthDip_ = 0.f; // last placed width; re-place only when the line's width changes
    bool shown_ = false;
    bool playing_ = false;
};

} // namespace atrium
