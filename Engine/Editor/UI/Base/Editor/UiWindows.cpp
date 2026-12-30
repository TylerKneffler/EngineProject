#include "pch.h"
#include "Editor/UI/Base/Editor/UiWindows.h"

#include "Core/Input/NativeInputSnapshot.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <windowsx.h>

#pragma comment(lib, "dwmapi")
#pragma comment(lib, "shcore")

namespace Engine::Editor
{
namespace
{
constexpr const wchar_t* ClassName = L"EngineUiSurface";
// Hidden windows that wait for the next menu or tooltip: making one with its swap chain takes milliseconds.
constexpr size_t Spare = 3;

std::wstring Wide(const std::string& text)
{
    std::wstring wide(static_cast<size_t>(std::max(MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0), 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
    return wide;
}
}

UiWindows::UiWindows(HWND main, IUiRenderer& renderer, Receiver receiver)
    : m_main(main), m_renderer(renderer), m_receiver(std::move(receiver))
{
    WNDCLASSEXW description{ sizeof(description) };
    description.style = CS_DBLCLKS;
    description.lpfnWndProc = Procedure;
    description.hInstance = GetModuleHandleW(nullptr);
    description.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    description.lpszClassName = ClassName;
    RegisterClassExW(&description);     // fails when it exists from before, which is fine
}

UiWindows::~UiWindows()
{
    for (Entry& entry : m_entries) Destroy(entry);
}

void UiWindows::Destroy(Entry& entry)
{
    if (!entry.window) return;
    m_renderer.ForgetWindow(entry.window);
    SetWindowLongPtrW(entry.window, GWLP_USERDATA, 0);
    DestroyWindow(entry.window);
    entry.window = nullptr;
}

UiWindows::Entry* UiWindows::Create()
{
    // No activation, no taskbar button; the main window's owner relation keeps it above that window and hides it with it.
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, ClassName, L"", WS_POPUP, 0, 0, 16, 16, m_main, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (!window) return nullptr;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    DragAcceptFiles(window, TRUE);
    Entry entry;
    entry.window = window;
    m_entries.push_back(entry);
    m_border = CLR_INVALID;
    return &m_entries.back();
}

HWND UiWindows::Find(UiKit::Id surface) const
{
    for (const Entry& entry : m_entries) if (surface && entry.surface == surface) return entry.window;
    return nullptr;
}

bool UiWindows::IsOurs(HWND window) const
{
    return std::any_of(m_entries.begin(), m_entries.end(), [window](const Entry& entry) { return entry.window == window; });
}

void UiWindows::DescribeScreens(UiKit::Context::Frame& frame)
{
    frame.windowsLeave = true;
    POINT corner{};
    ClientToScreen(m_main, &corner);
    if (m_known) frame.moved = { static_cast<float>(corner.x - m_corner.x), static_cast<float>(corner.y - m_corner.y) };
    m_corner = corner;
    m_known = true;
    struct Search { POINT corner; float dpi; UiKit::Context::Frame* frame; } search{ corner, static_cast<float>(std::max(GetDpiForWindow(m_main), 1u)), &frame };
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL
    {
        const Search& search = *reinterpret_cast<Search*>(data);
        MONITORINFO info{ sizeof(info) };
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;
        search.frame->screens.push_back({ static_cast<float>(info.rcWork.left - search.corner.x), static_cast<float>(info.rcWork.top - search.corner.y),
            static_cast<float>(info.rcWork.right - search.corner.x), static_cast<float>(info.rcWork.bottom - search.corner.y) });
        UINT across = 0, down = 0;
        const bool known = SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &across, &down)) && across;
        search.frame->scales.push_back(known ? static_cast<float>(across) / search.dpi : 1.f);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
}

void UiWindows::Present(const std::vector<UiKit::Surface>& surfaces, const UiKit::FontAtlas& fonts, const UiKit::Color& border)
{
    if (surfaces.empty() && m_order.empty()) return;
    const auto used = [&](UiKit::Id id)
    { return std::any_of(surfaces.begin(), surfaces.end(), [id](const UiKit::Surface& surface) { return surface.id == id; }); };
    std::vector<HWND> finished;
    for (Entry& entry : m_entries)
        if (entry.surface && !used(entry.surface)) { entry.surface = 0; finished.push_back(entry.window); }

    std::vector<UiWindowTarget> targets;
    std::vector<UiKit::Id> order;
    std::vector<HWND> fresh;
    const COLORREF line = RGB(static_cast<int>(border.r * 255.f), static_cast<int>(border.g * 255.f), static_cast<int>(border.b * 255.f));
    for (const UiKit::Surface& surface : surfaces)
    {
        auto found = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry& entry) { return entry.surface == surface.id; });
        if (found == m_entries.end()) found = std::find_if(m_entries.begin(), m_entries.end(), [](const Entry& entry) { return !entry.surface; });
        Entry* entry = found != m_entries.end() ? &*found : Create();
        if (!entry) continue;
        entry->surface = surface.id;
        entry->kind = surface.kind;
        const LONG left = m_corner.x + std::lround(surface.rect.x0), top = m_corner.y + std::lround(surface.rect.y0);
        const RECT place{ left, top, left + std::max(std::lround(surface.rect.Width()), 1L), top + std::max(std::lround(surface.rect.Height()), 1L) };
        if (!EqualRect(&place, &entry->place))
        {
            SetWindowPos(entry->window, nullptr, place.left, place.top, place.right - place.left, place.bottom - place.top,
                SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
            entry->place = place;
        }
        if (entry->title != surface.title) SetWindowTextW(entry->window, Wide(entry->title = surface.title).c_str());
        if (!entry->shown || std::find(finished.begin(), finished.end(), entry->window) != finished.end()) fresh.push_back(entry->window);
        targets.push_back({ entry->window, surface.rect, &surface.lists });
        order.push_back(surface.id);
    }
    if (m_border != line)
    {
        // Windows 11 rounds them, with this border and a shadow; before that they are plain.
        constexpr DWORD cornerPreference = 33, borderColor = 34;
        const DWORD roundSmall = 3;
        for (const Entry& entry : m_entries)
        {
            DwmSetWindowAttribute(entry.window, cornerPreference, &roundSmall, sizeof(roundSmall));
            DwmSetWindowAttribute(entry.window, borderColor, &line, sizeof(line));
        }
        m_border = line;
    }

    m_renderer.RenderWindows(targets, fonts);

    if (order != m_order || !fresh.empty())
    {
        // Directly above the main window, the front one first: never over another program that covers the editor.
        for (auto id = order.rbegin(); id != order.rend(); ++id)
        {
            const HWND window = Find(*id);
            HWND above = GetWindow(m_main, GW_HWNDPREV);
            if (above == window) above = GetWindow(window, GW_HWNDPREV);
            if (!above || (GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) above = HWND_TOP;
            SetWindowPos(window, above, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        }
        m_order = std::move(order);
    }
    for (Entry& entry : m_entries)
    {
        if (!entry.surface && entry.shown) ShowWindow(entry.window, SW_HIDE);
        entry.shown = entry.surface != 0;
    }
    size_t spare = 0;
    for (size_t index = m_entries.size(); index-- > 0;)
        if (!m_entries[index].surface && ++spare > Spare)
        {
            Destroy(m_entries[index]);
            m_entries.erase(m_entries.begin() + static_cast<ptrdiff_t>(index));
        }
}

LRESULT CALLBACK UiWindows::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<UiWindows*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Handle(window, message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT UiWindows::Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    const auto entry = std::find_if(m_entries.begin(), m_entries.end(), [window](const Entry& candidate) { return candidate.window == window; });
    if (entry == m_entries.end()) return DefWindowProcW(window, message, wParam, lParam);
    if (message == WM_NCHITTEST) return entry->kind == UiKit::Surface::Kind::Tooltip ? HTTRANSPARENT : HTCLIENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;      // the main window takes the focus itself, on the press
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_CLOSE) return 0;
    if (message >= WM_POINTERUPDATE && message <= WM_POINTERLEAVE)
    {
        // Windows makes mouse messages of these, which come back here: only the pen's pressure is needed.
        ::Engine::Core::AccumulatePointerMessage(window, message, wParam);
        m_receiver(window, message, wParam, lParam);
        return DefWindowProcW(window, message, wParam, lParam);
    }
    if (message == WM_MOUSEMOVE || (message >= WM_LBUTTONDOWN && message <= WM_MBUTTONDBLCLK) ||
        (message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK))
    {
        POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        MapWindowPoints(window, m_main, &point, 1);
        return m_receiver(window, message, wParam, MAKELPARAM(point.x, point.y));
    }
    if (message == WM_DROPFILES)
    {
        if (auto* files = static_cast<DROPFILES*>(GlobalLock(reinterpret_cast<HGLOBAL>(wParam))))
        {
            MapWindowPoints(window, m_main, &files->pt, 1);
            GlobalUnlock(reinterpret_cast<HGLOBAL>(wParam));
        }
        return m_receiver(window, message, wParam, lParam);
    }
    if (message == WM_MOUSELEAVE || message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL || message == WM_SETCURSOR ||
        (message >= WM_KEYFIRST && message <= WM_KEYLAST))
        return m_receiver(window, message, wParam, lParam);
    return DefWindowProcW(window, message, wParam, lParam);
}
}
