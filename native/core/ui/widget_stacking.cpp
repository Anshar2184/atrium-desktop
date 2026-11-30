#include "ui/widget_stacking.h"

#include <dwmapi.h>

#include <algorithm>
#include <cstddef>

namespace atrium {

namespace {

constexpr UINT kFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
constexpr UINT kHelperFlags = kFlags | SWP_NOSENDCHANGING;

bool RectsIntersect(const RECT& a, const RECT& b, LONG& ow, LONG& oh)
{
    ow = std::min(a.right, b.right) - std::max(a.left, b.left);
    oh = std::min(a.bottom, b.bottom) - std::max(a.top, b.top);
    return ow > 0 && oh > 0;
}

bool IsRealDesktopHost(const StackWindow& w, const RECT& monitorRect)
{
    LONG ow = 0, oh = 0;
    return w.visible && !w.cloaked && !w.topmost && (w.cls == L"Progman" || (w.cls == L"WorkerW" && w.hasDefView)) &&
           RectsIntersect(w.rect, monitorRect, ow, oh);
}

bool IsTopmostAnchor(const StackWindow& w) { return w.visible && !w.cloaked && w.topmost && !w.widget && w.cls != L"Progman" && w.cls != L"WorkerW"; }

bool IsAboveDesktopAnchor(const StackWindow& w)
{
    return w.visible && !w.cloaked && !w.iconic && !w.toolwindow && !w.widget && !w.ours && !w.topmost && w.cls != L"Progman" && w.cls != L"WorkerW";
}

bool IsAppOnMonitor(const StackWindow& w, const RECT& monitorRect)
{
    if (!w.visible || w.cloaked || w.iconic || w.topmost || w.toolwindow || w.owned || w.clickThrough || w.ours || w.widget)
        return false;
    if (w.cls == L"Progman" || w.cls == L"WorkerW" || w.cls == L"Shell_TrayWnd" || w.cls == L"Shell_SecondaryTrayWnd" || w.cls == L"Windows.UI.Core.CoreWindow")
        return false;
    LONG ow = 0, oh = 0;
    return RectsIntersect(w.rect, monitorRect, ow, oh) && (w.hasCaption || (ow >= 64 && oh >= 64) || w.hasTitle || w.appWindow);
}

void AnalyzeHostsAndAnchors(const std::vector<StackWindow>& windows, const RECT& monitorRect, HWND fgRoot, WidgetStackPlan& plan, size_t& desktopIdx,
                            size_t& sentinelIdx, bool& fgIsHost)
{
    size_t defViewIdx = windows.size(), fallbackIdx = windows.size();
    for (size_t i = 0; i < windows.size(); ++i) {
        const StackWindow& w = windows[i];
        if (sentinelIdx == windows.size() && w.sentinel)
            sentinelIdx = i;
        if (IsTopmostAnchor(w))
            plan.topmostAnchors.push_back(w.hwnd);
        if (!IsRealDesktopHost(w, monitorRect))
            continue;
        if (fgRoot && w.hwnd == fgRoot)
            fgIsHost = true;
        if (w.hasDefView && defViewIdx == windows.size())
            defViewIdx = i;
        else if (fallbackIdx == windows.size())
            fallbackIdx = i;
    }
    desktopIdx = defViewIdx < windows.size() ? defViewIdx : fallbackIdx;
    if (desktopIdx < windows.size()) {
        plan.desktopHost = windows[desktopIdx].hwnd;
        plan.desktopClass = windows[desktopIdx].cls;
    }
    std::ranges::reverse(plan.topmostAnchors);
}

struct AppScanResult {
    HWND lowestAbove = nullptr, lowestOverall = nullptr, aboveDesktop = nullptr;
    std::wstring lowestAboveClass, lowestOverallClass;
    size_t lowestOverallIdx = 0;
    bool fgIsAppOnMonitor = false;
};

AppScanResult ScanAppsAndDesktopAnchor(const std::vector<StackWindow>& windows, const RECT& monitorRect, HWND fgRoot, size_t desktopIdx)
{
    AppScanResult res;
    res.lowestOverallIdx = windows.size();
    for (size_t i = 0; i < windows.size(); ++i) {
        const StackWindow& w = windows[i];
        if (i < desktopIdx && IsAboveDesktopAnchor(w))
            res.aboveDesktop = w.hwnd;
        if (!IsAppOnMonitor(w, monitorRect))
            continue;
        if (i < desktopIdx) {
            res.lowestAbove = w.hwnd;
            res.lowestAboveClass = w.cls;
        }
        res.lowestOverall = w.hwnd;
        res.lowestOverallClass = w.cls;
        res.lowestOverallIdx = i;
        if (fgRoot && w.hwnd == fgRoot)
            res.fgIsAppOnMonitor = true;
    }
    return res;
}

HWND ResolveTopmostFloorAfter(const std::vector<HWND>& anchors, HWND topmostFloorHwnd)
{
    for (HWND anchor : anchors) {
        if (!topmostFloorHwnd) {
            if (IsWindow(anchor))
                return anchor;
            continue;
        }
        if (!(GetWindowLongPtrW(topmostFloorHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST))
            SetWindowPos(topmostFloorHwnd, HWND_TOPMOST, 0, 0, 0, 0, kHelperFlags);
        if (SetWindowPos(topmostFloorHwnd, anchor, 0, 0, 0, 0, kHelperFlags) && (GetWindowLongPtrW(topmostFloorHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST))
            return anchor;
    }
    return nullptr;
}

void ApplyTopmostFloor(const std::vector<HWND>& widgetHwnds, const WidgetStackPlan& plan, HWND topmostFloorHwnd, DWORD& swpErr)
{
    if (widgetHwnds.empty())
        return;
    HWND resolvedAfter = ResolveTopmostFloorAfter(plan.topmostAnchors, topmostFloorHwnd);
    if (resolvedAfter) {
        for (HWND hw : widgetHwnds) {
            bool ok = SetWindowPos(hw, resolvedAfter, 0, 0, 0, 0, kFlags) != FALSE;
            if (ok && !(GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
                SetWindowPos(hw, HWND_TOPMOST, 0, 0, 0, 0, kFlags);
                ok = SetWindowPos(hw, resolvedAfter, 0, 0, 0, 0, kFlags) != FALSE;
            }
            if (ok)
                resolvedAfter = hw;
            else
                swpErr = GetLastError();
        }
        return;
    }
    HWND after = HWND_TOPMOST;
    for (HWND hw : widgetHwnds) {
        if (!SetWindowPos(hw, after, 0, 0, 0, 0, kFlags))
            swpErr = GetLastError();
        after = hw;
    }
}

void PlaceNonTopmostWidget(HWND hw, HWND& after, const WidgetStackPlan& plan, DWORD& swpErr)
{
    if (after == HWND_TOP) {
        const bool isTopmost = (GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        const bool placed = SetWindowPos(hw, isTopmost ? HWND_NOTOPMOST : HWND_TOP, 0, 0, 0, 0, kFlags) != FALSE;
        if (placed && !(GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
            after = hw;
            return;
        }
        DWORD err = placed ? 0 : GetLastError();
        if (GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST) {
            const bool cleared = SetWindowPos(hw, HWND_NOTOPMOST, 0, 0, 0, 0, kFlags) != FALSE;
            if (cleared && !(GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
                after = hw;
                return;
            }
            if (!cleared)
                err = GetLastError();
        }
        swpErr = err;
        return;
    }
    const bool placed = SetWindowPos(hw, after, 0, 0, 0, 0, kFlags) != FALSE;
    if (placed && !(GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        after = hw;
        return;
    }
    const DWORD err = placed ? 0 : GetLastError();
    if (GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST)
        SetWindowPos(hw, HWND_NOTOPMOST, 0, 0, 0, 0, kFlags);
    if (plan.lowestApp && after != plan.lowestApp && SetWindowPos(hw, plan.lowestApp, 0, 0, 0, 0, kFlags) &&
        !(GetWindowLongPtrW(hw, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        after = hw;
        return;
    }
    if (!plan.desktopRaised && after != HWND_BOTTOM && SetWindowPos(hw, HWND_BOTTOM, 0, 0, 0, 0, kFlags) && err == ERROR_ACCESS_DENIED) {
        after = hw;
        return;
    }
    swpErr = err;
}

void ApplyNonTopmostOrder(const std::vector<HWND>& widgetHwnds, const WidgetStackPlan& plan, HWND topmostFloorHwnd, DWORD& swpErr)
{
    if (topmostFloorHwnd && (GetWindowLongPtrW(topmostFloorHwnd, GWL_EXSTYLE) & WS_EX_TOPMOST))
        SetWindowPos(topmostFloorHwnd, HWND_BOTTOM, 0, 0, 0, 0, kHelperFlags);
    HWND after = plan.after;
    for (HWND hw : widgetHwnds)
        PlaceNonTopmostWidget(hw, after, plan, swpErr);
}

} // namespace

WidgetStackPlan ComputeWidgetStackPlan(const std::vector<StackWindow>& windows, const RECT& monitorRect, HWND fgRoot, bool fgIsOurs, bool wasShowDesktop)
{
    WidgetStackPlan plan;
    size_t desktopIdx = windows.size(), sentinelIdx = windows.size();
    bool fgIsHost = false;
    AnalyzeHostsAndAnchors(windows, monitorRect, fgRoot, plan, desktopIdx, sentinelIdx, fgIsHost);
    const AppScanResult scan = ScanAppsAndDesktopAnchor(windows, monitorRect, fgRoot, desktopIdx);
    plan.lowestApp = scan.lowestAbove ? scan.lowestAbove : scan.lowestOverall;
    plan.lowestClass = scan.lowestAbove ? scan.lowestAboveClass : scan.lowestOverallClass;

    const bool hasSentinel = sentinelIdx < windows.size();
    const bool raisedBySentinel = plan.desktopHost && hasSentinel && desktopIdx < sentinelIdx;
    const bool raisedByApp =
        plan.desktopHost && !hasSentinel && scan.lowestOverall && desktopIdx < scan.lowestOverallIdx && (fgIsHost || (wasShowDesktop && fgIsOurs));
    plan.desktopRaised = raisedBySentinel || raisedByApp;
    plan.showDesktop = plan.desktopRaised && !scan.lowestAbove && !scan.fgIsAppOnMonitor;
    plan.topmostFloor = plan.showDesktop;

    if (plan.topmostFloor)
        plan.after = HWND_TOP;
    else if (scan.lowestAbove)
        plan.after = scan.lowestAbove;
    else if (scan.lowestOverall && (scan.fgIsAppOnMonitor || !plan.desktopHost || desktopIdx > scan.lowestOverallIdx))
        plan.after = scan.lowestOverall;
    else if (plan.desktopHost)
        plan.after = scan.aboveDesktop ? scan.aboveDesktop : HWND_TOP;
    else
        plan.after = HWND_BOTTOM;
    return plan;
}

std::wstring WindowClassOf(HWND h)
{
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    return cls;
}

std::vector<StackWindow> CollectStackSnapshot(const std::vector<HWND>& widgetHwnds, HWND sentinelHwnd)
{
    const DWORD ownPid = GetCurrentProcessId();
    std::vector<StackWindow> windows;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        StackWindow sw;
        sw.hwnd = h;
        sw.cls = WindowClassOf(h);
        sw.visible = IsWindowVisible(h) != FALSE;
        sw.sentinel = sentinelHwnd && h == sentinelHwnd;
        if (sw.visible) {
            BOOL cloaked = FALSE;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE), ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
            wchar_t title[2] = {};
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            sw.cloaked = cloaked != FALSE;
            sw.iconic = IsIconic(h) != FALSE;
            sw.topmost = (ex & WS_EX_TOPMOST) != 0;
            sw.toolwindow = (ex & WS_EX_TOOLWINDOW) != 0;
            sw.appWindow = (ex & WS_EX_APPWINDOW) != 0;
            sw.owned = GetWindow(h, GW_OWNER) != nullptr && !sw.appWindow;
            sw.clickThrough = (ex & (WS_EX_TRANSPARENT | WS_EX_LAYERED)) == (WS_EX_TRANSPARENT | WS_EX_LAYERED);
            sw.hasCaption = (style & WS_CAPTION) != 0;
            sw.hasTitle = InternalGetWindowText(h, title, 2) > 0;
            sw.hasDefView = (sw.cls == L"Progman" || sw.cls == L"WorkerW") && FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr;
            sw.ours = pid == ownPid;
            sw.widget = std::ranges::find(widgetHwnds, h) != widgetHwnds.end();
            GetWindowRect(h, &sw.rect);
        }
        windows.push_back(std::move(sw));
    }
    return windows;
}

void ApplyWidgetZOrder(const std::vector<HWND>& widgetHwnds, const WidgetStackPlan& plan, HWND topmostFloorHwnd, DWORD& swpErr, bool* restoredVisibility)
{
    bool restored = false;
    for (HWND hw : widgetHwnds) {
        if (IsIconic(hw)) {
            ShowWindow(hw, SW_SHOWNOACTIVATE);
            restored = true;
        }
    }
    if (plan.topmostFloor)
        ApplyTopmostFloor(widgetHwnds, plan, topmostFloorHwnd, swpErr);
    else
        ApplyNonTopmostOrder(widgetHwnds, plan, topmostFloorHwnd, swpErr);
    for (HWND hw : widgetHwnds) {
        if (!IsWindowVisible(hw)) {
            SetWindowPos(hw, nullptr, 0, 0, 0, 0, kFlags | SWP_NOZORDER | SWP_SHOWWINDOW);
            restored = true;
        }
    }
    if (restoredVisibility)
        *restoredVisibility = restored;
}

} // namespace atrium
