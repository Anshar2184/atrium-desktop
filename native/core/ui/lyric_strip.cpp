// The top lyric strip (see lyric_strip.h). A glassless Surface: it paints its own translucent band,
// so it needs no bar's glass host and survives the dock sliding away for a full-screen app.
#include "lyric_strip.h"

#include "clock.h"
#include "ui/popup_theme.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace atrium {

namespace {

// Height of the band (DIP) and the lyric type size; a menu-bar kind of strip.
constexpr float kHeight = 30.f;
constexpr float kFontPx = 18.f;
constexpr size_t kMaxChars = 8;

D2D1_COLOR_F BandColor() { return D2D1::ColorF(0.08f, 0.09f, 0.11f, 0.42f); }

// The primary display's top edge (physical px).
RECT TopRect()
{
    MONITORINFO mi{sizeof(mi)};
    const HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(monitor, &mi))
        return RECT{};
    const RECT& work = mi.rcWork;
    const long h = long(std::lround(kHeight * PopupScale(work)));
    return RECT{work.left, work.top, work.right, work.top + h};
}

} // namespace

LyricStrip::LyricStrip(HINSTANCE instance) : surface_(instance, L"Atrium Lyric Strip", false, 0.f, false, true)
{
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
}

LyricStrip::~LyricStrip() { surface_.Hide(false); }

bool LyricStrip::Message(UINT m, WPARAM w, LPARAM, LRESULT&)
{
    if (m != WM_TIMER || w != kTickTimer)
        return false;
    // The primary display's work area can move (taskbar, resolution); keep the band pinned.
    const RECT now = TopRect();
    RECT cur = surface_.Rect();
    if (now.left != cur.left || now.top != cur.top || now.right != cur.right || now.bottom != cur.bottom)
        surface_.Move(now);
    surface_.Invalidate();
    return true;
}

void LyricStrip::SetVisible(bool visible)
{
    if (visible == shown_)
        return;
    shown_ = visible;
    if (!visible) {
        if (const HWND h = surface_.Hwnd())
            KillTimer(h, kTickTimer);
        surface_.Hide(false);
        return;
    }
    surface_.Show(TopRect(), false, POINT{}, false);
    if (const HWND h = surface_.Hwnd())
        SetTimer(h, kTickTimer, kTickMs, nullptr);
}

void LyricStrip::SetLyrics(std::shared_ptr<const MusicLyrics> lyrics)
{
    lyrics_ = std::move(lyrics);
    if (shown_)
        surface_.Invalidate();
}

void LyricStrip::Paint(Canvas& c)
{
    const float scale = c.scale;
    const RECT rect = surface_.Rect();
    const float widthDip = float(rect.right - rect.left) / scale;
    if (!(widthDip > 0.f) || !std::isfinite(widthDip))
        return;

    c.Fill(D2D1::RectF(0.f, 0.f, widthDip, kHeight), 0.f, BandColor());

    if (!lyrics_ || lyrics_->lines.empty())
        return;
    const int idx = lyrics_->LineAt(lyrics_->PositionUs(ClockMs()));
    if (idx < 0)
        return;
    const std::wstring& text = lyrics_->lines[size_t(idx)].text;
    if (text.empty())
        return;

    // At most eight characters, like the dock's entry.
    const std::wstring shown = text.size() > kMaxChars ? text.substr(0, kMaxChars) : text;
    const D2D1_COLOR_F ink = D2D1::ColorF(1.f, 1.f, 1.f, 0.95f);
    const float textW = c.TextWidth(shown, kFontPx, DWRITE_FONT_WEIGHT_NORMAL);
    const D2D1_RECT_F box = D2D1::RectF(0.f, 0.f, widthDip, kHeight);
    c.Clip(box);

    if (textW <= widthDip - 24.f || !playing_) {
        c.Text(shown, box, kFontPx, ink, DWRITE_FONT_WEIGHT_NORMAL, 1);
    } else {
        // Longer than the band: scroll through, a breath at each end, about 22 px a second.
        constexpr double kPxPerMs = 22.0 / 1000.0, kEndPauseMs = 900.0;
        const double span = double(textW - (widthDip - 48.f));
        const double cycle = kEndPauseMs + span / kPxPerMs + kEndPauseMs;
        const double t = std::fmod(std::max(0.0, ClockMs()), cycle);
        const double off = t < kEndPauseMs ? 0 : t < kEndPauseMs + span / kPxPerMs ? (t - kEndPauseMs) * kPxPerMs : span;
        c.Text(shown, D2D1::RectF(-float(off), 0.f, -float(off) + textW, kHeight), kFontPx, ink, DWRITE_FONT_WEIGHT_NORMAL, 0);
    }
    c.Unclip();
}

} // namespace atrium
