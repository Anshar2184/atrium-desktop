// The top lyric strip (see lyric_strip.h). A glassless Surface: it paints its own translucent pill,
// so it needs no bar's glass host and survives the dock sliding away for a full-screen app.
#include "lyric_strip.h"

#include "clock.h"
#include "ui/popup_theme.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace atrium {

namespace {

// Height of the pill (DIP) and the lyric type size; its width hugs the current line.
constexpr float kHeight = 30.f;
constexpr float kFontPx = 18.f;
constexpr size_t kMaxChars = 12;
constexpr float kPadDip = 12.f; // breathing room at each end of the pill

D2D1_COLOR_F PillColor() { return D2D1::ColorF(0.95f, 0.96f, 0.98f, 0.68f); }
D2D1_COLOR_F PillInk() { return D2D1::ColorF(0.10f, 0.12f, 0.16f, 1.f); }

// A pill centred on the primary display's top edge (physical px), as wide as the current line.
RECT TopRect(float widthDip)
{
    MONITORINFO mi{sizeof(mi)};
    const HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(monitor, &mi))
        return RECT{};
    const RECT& work = mi.rcWork;
    const float scale = PopupScale(work);
    const long h = std::lround(kHeight * scale);
    const long w = std::lround(widthDip * scale);
    const long cx = (work.left + work.right) / 2;
    return RECT{cx - w / 2, work.top, cx - w / 2 + w, work.top + h};
}

// Rough glyph width in em: CJK occupies one em, ASCII roughly half. Enough to size the pill.
float EmOf(const std::wstring& s)
{
    float em = 0.f;
    for (const wchar_t ch : s)
        em += ch >= L'\x80' ? 1.f : 0.56f;
    return em;
}

} // namespace

LyricStrip::LyricStrip(HINSTANCE instance) : surface_(instance, L"Atrium Lyric Strip", false, 0.f, false, true)
{
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
}

LyricStrip::~LyricStrip() { surface_.Hide(false); }

float LyricStrip::DesiredWidthDip() const
{
    constexpr float kIdleEm = 2.f; // a small pill while no line is available
    float em = kIdleEm;
    if (lyrics_ && !lyrics_->lines.empty()) {
        const int idx = lyrics_->LineAt(lyrics_->PositionUs(ClockMs()));
        if (idx >= 0) {
            const std::wstring& text = lyrics_->lines[size_t(idx)].text;
            if (!text.empty())
                em = EmOf(text.size() > kMaxChars ? text.substr(0, kMaxChars) : text);
        }
    }
    return em * kFontPx + 2.f * kPadDip;
}

bool LyricStrip::Message(UINT m, WPARAM w, LPARAM, LRESULT&)
{
    if (m != WM_TIMER || w != kTickTimer)
        return false;
    const float want = DesiredWidthDip();
    RECT now = TopRect(want);
    const RECT cur = surface_.Rect();
    // A line change (or a moved/resized monitor) re-places the pill; otherwise only repaint.
    if (std::fabs(want - widthDip_) > 0.5f || now.left != cur.left || now.top != cur.top || now.right != cur.right || now.bottom != cur.bottom) {
        widthDip_ = want;
        surface_.Move(now);
    }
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
    widthDip_ = DesiredWidthDip();
    surface_.Show(TopRect(widthDip_), false, POINT{}, false);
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

    // A rounded pill, like the dock's plate.
    c.Fill(D2D1::RectF(0.f, 0.f, widthDip, kHeight), kHeight / 2.f, PillColor());

    if (!lyrics_ || lyrics_->lines.empty())
        return;
    const int idx = lyrics_->LineAt(lyrics_->PositionUs(ClockMs()));
    if (idx < 0)
        return;
    const std::wstring& text = lyrics_->lines[size_t(idx)].text;
    if (text.empty())
        return;

    const float inset = kPadDip;
    const D2D1_RECT_F box = D2D1::RectF(inset, 0.f, widthDip - inset, kHeight);
    c.Clip(box);
    const float textW = c.TextWidth(text, kFontPx, DWRITE_FONT_WEIGHT_NORMAL);

    if (text.size() <= kMaxChars || textW <= box.right - box.left || !playing_) {
        // Short line (or paused): fit the whole line centred in the pill.
        c.Text(text, box, kFontPx, PillInk(), DWRITE_FONT_WEIGHT_NORMAL, 1);
    } else {
        // Longer than twelve characters: scroll the full line through the pill, a breath at each end.
        constexpr double kPxPerMs = 22.0 / 1000.0, kEndPauseMs = 900.0;
        const double span = double(textW - (box.right - box.left));
        const double cycle = kEndPauseMs + span / kPxPerMs + kEndPauseMs;
        const double t = std::fmod(std::max(0.0, ClockMs()), cycle);
        const double off = t < kEndPauseMs ? 0 : t < kEndPauseMs + span / kPxPerMs ? (t - kEndPauseMs) * kPxPerMs : span;
        c.Text(text, D2D1::RectF(box.left - float(off), 0.f, box.left - float(off) + textW, kHeight), kFontPx, PillInk(), DWRITE_FONT_WEIGHT_NORMAL, 0);
    }
    c.Unclip();
}

} // namespace atrium
