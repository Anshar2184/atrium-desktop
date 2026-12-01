#include "shell/lyrics.h"

#include "clock.h"
#include "log.h"

#include <winhttp.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <thread>

namespace json = winrt::Windows::Data::Json;

namespace atrium {

namespace {

// A GET over WinHTTP; direct: not through the system's proxy. The body, empty on failure.
std::string GetBody(const std::wstring& url, const std::atomic_bool& quit, bool direct)
{
    if (quit.load())
        return {};
    URL_COMPONENTS u{sizeof(u)};
    wchar_t host[256] = {}, path[2048] = {}, extra[256] = {};
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 2048;
    u.lpszExtraInfo = extra;
    u.dwExtraInfoLength = 256;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u))
        return {};
    HINTERNET session =
        WinHttpOpen(L"Atrium", direct ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        return {};
    WinHttpSetTimeouts(session, 4000, 4000, 4000, 4000);
    HINTERNET connect = WinHttpConnect(session, host, u.nPort, 0);
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", (std::wstring(path) + extra).c_str(), nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) :
                                  nullptr;
    std::string body;
    DWORD status = 0, size = sizeof(status);
    if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                            WINHTTP_NO_HEADER_INDEX) &&
        status == 200) {
        for (;;) {
            if (quit.load())
                break;
            DWORD n = 0;
            if (!WinHttpQueryDataAvailable(request, &n) || n == 0)
                break;
            std::string chunk(n, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request, chunk.data(), n, &read) || read == 0)
                break;
            body.append(chunk.data(), read);
            if (body.size() > 2 * 1024 * 1024)
                break;
        }
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return quit.load() ? std::string{} : body;
}

// The lyric of a track (its LRC text) from NetEase's own API, by its id.
std::wstring FetchLrc(const std::wstring& id)
{
    // Directly first; then through the system's proxy (a network that only reaches out through it).
    const std::wstring url = L"https://music.163.com/api/song/lyric?id=" + id + L"&lv=-1&kv=-1&tv=-1";
    std::atomic_bool quit{false};
    std::string body = GetBody(url, quit, true);
    if (body.empty())
        body = GetBody(url, quit, false);
    if (body.empty())
        return {};
    try {
        const json::JsonValue v = json::JsonValue::Parse(winrt::to_hstring(body)); // the API answers UTF-8
        if (v.ValueType() == json::JsonValueType::Object) {
            json::JsonObject o = v.GetObjectW();
            if (o.HasKey(L"lrc")) {
                json::JsonObject lrc = o.GetNamedObject(L"lrc");
                if (lrc.HasKey(L"lyric"))
                    return std::wstring(lrc.GetNamedString(L"lyric").c_str());
            }
        }
    } catch (...) {
    }
    return {};
}

bool TimeTag(const wchar_t*& s, int64_t& us)
{
    // [mm:ss], [mm:ss.xx] or [mm:ss.xxx]
    const wchar_t* p = s;
    if (*p != L'[')
        return false;
    ++p;
    int64_t m = 0, sec = 0, frac = 0;
    int fracDigits = 0;
    bool ok = false;
    while (std::iswdigit(*p))
        m = m * 10 + (*p++ - L'0'), ok = true;
    if (!ok || *p != L':')
        return false;
    ++p;
    ok = false;
    while (std::iswdigit(*p))
        sec = sec * 10 + (*p++ - L'0'), ok = true;
    if (!ok || sec >= 60)
        return false;
    if (*p == L'.' || *p == L':') {
        ++p;
        while (std::iswdigit(*p) && fracDigits < 3)
            frac = frac * 10 + (*p++ - L'0'), ++fracDigits;
    }
    if (*p != L']')
        return false;
    ++p;
    while (fracDigits < 3)
        frac *= 10, ++fracDigits;
    us = (m * 60 + sec) * 1'000'000 + frac * 1000;
    s = p;
    return true;
}

void Trim(std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a]))
        ++a;
    while (b > a && std::iswspace(s[b - 1]))
        --b;
    s = s.substr(a, b - a);
}

std::shared_ptr<const LyricDoc> ParseLrc(const std::wstring& lrc)
{
    auto doc = std::make_shared<LyricDoc>();
    size_t at = 0;
    while (at <= lrc.size()) {
        const size_t end = lrc.find(L'\n', at);
        std::wstring line = lrc.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at);
        // Inline karaoke tags the API sometimes leaves in the text.
        for (size_t t = line.find(L'<'); t != std::wstring::npos; t = line.find(L'<', t)) {
            const size_t close = line.find(L'>', t);
            if (close == std::wstring::npos)
                break;
            line.erase(t, close - t + 1);
        }
        const wchar_t* s = line.c_str();
        int64_t us = 0;
        bool any = false;
        while (TimeTag(s, us))
            any = true;
        std::wstring text = s;
        Trim(text);
        if (any && !text.empty())
            doc->lines.push_back({us, std::move(text)});
        if (end == std::wstring::npos)
            break;
        at = end + 1;
    }
    std::ranges::sort(doc->lines, {}, &LyricLine::timeUs);
    return doc->lines.empty() ? nullptr : doc;
}

} // namespace

int LyricDoc::LineAt(int64_t positionUs) const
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

std::shared_ptr<const LyricDoc> LyricCache::Get(const std::wstring& trackId)
{
    {
        std::lock_guard g(lock_);
        if (auto it = cache_.find(trackId); it != cache_.end())
            return it->second;
        if (auto it = askedMs_.find(trackId); it != askedMs_.end() && ClockMs() < it->second)
            return nullptr; // asked and not found a little while ago
        if (!inFlight_.insert(trackId).second)
            return nullptr; // a fetch is out for it already
    }
    // Off the caller's thread (the media worker's, which also follows the sound): the bars do not
    // wait for the network. Done, the next read of the snapshot carries it (or, none, the ask is
    // tried again after a while).
    std::thread([this, trackId] {
        winrt::init_apartment(winrt::apartment_type::multi_threaded); // the Json parser's, its own apartment
        std::wstring id;
        for (wchar_t c : trackId)
            if (std::iswdigit(c))
                id.push_back(c);
        std::shared_ptr<const LyricDoc> doc = id.empty() ? nullptr : ParseLrc(FetchLrc(id));
        if (!doc)
            Log(L"lyrics: none for track %s", id.empty() ? trackId.c_str() : id.c_str());
        std::lock_guard g(lock_);
        cache_[trackId] = doc;
        if (cache_.size() > 48)
            cache_.erase(cache_.begin()); // keep the recent ones only
        askedMs_[trackId] = uint64_t(ClockMs() + 10 * 60 * 1000.0);
        if (askedMs_.size() > 128)
            askedMs_.erase(askedMs_.begin());
        inFlight_.erase(trackId);
    }).detach();
    return nullptr;
}

LyricCache& Lyrics()
{
    static LyricCache cache;
    return cache;
}

} // namespace atrium
