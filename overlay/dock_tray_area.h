#pragma once
// Dock "tray running area": surface background tray apps (WeChat, QQ, ...)
// as first-class Dock items using the native tray proxy introduced by PR #87.
// Header-only on purpose so no CMake source list has to change.
#include "core/dock/dock_model.h"
#include "platform/windows/control_center/system_controls.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/control_center/tray_icon_proxy.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <shellapi.h>
#include <shlobj_core.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace lume::shell::dock_tray {
using namespace lume::platform::windows;  // WidgetBitmap
namespace cc = lume::platform::windows::control_center;
namespace dock = lume::dock;

inline constexpr char kPrefix[] = "lume-tray:";
inline constexpr char kMore[] = "lume-tray:__more__";
inline constexpr int kDefaultMaxShown = 6;

inline bool IsTrayKey(const std::string& path) {
    return path.compare(0, sizeof(kPrefix) - 1, kPrefix) == 0;
}
inline bool IsMore(const std::string& path) { return path == kMore; }
inline std::string MakeKey(HWND hwnd, UINT id) {
    return std::string(kPrefix) + std::to_string(reinterpret_cast<std::uintptr_t>(hwnd)) + ":" + std::to_string(id);
}
inline std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(size > 0 ? size : 0), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}
inline std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

// ---------------------------------------------------------------------------
// High resolution icons
//
// The tray proxy renders the HICON supplied by each app at a fixed 48 px, but
// most tray apps only register a 16x16 / 32x32 image. Dock items are 58 logical
// px and are further magnified by DPI and hover scale, so that bitmap was being
// stretched past 100 px and looked blurry. For Dock-sized items, prefer the
// application's own large icon resource (up to 256 px); the proxy bitmap stays
// as a fallback so status-only tray apps still show something.
namespace detail {
inline constexpr int kDockIconPixels = 128;

inline std::wstring ExePathForWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    std::wstring path;
    wchar_t buf[32768]{};
    DWORD len = static_cast<DWORD>(std::size(buf));
    if (QueryFullProcessImageNameW(proc, 0, buf, &len) && len > 0) path.assign(buf, len);
    CloseHandle(proc);
    return path;
}

// Premultiplied BGRA with alpha recovered by black/white double render, the
// same technique as the tray proxy but at a Dock-sized resolution.
inline std::shared_ptr<const WidgetBitmap> BitmapFromHicon(HICON icon, int size) {
    if (!icon || size <= 0) return nullptr;
    HDC screen = GetDC(nullptr);
    if (!screen) return nullptr;
    HDC dc = CreateCompatibleDC(screen);
    if (!dc) { ReleaseDC(nullptr, screen); return nullptr; }

    auto render = [&](std::uint32_t fill, std::vector<std::uint32_t>& out) -> bool {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = size;
        bmi.bmiHeader.biHeight = -size;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) { if (dib) DeleteObject(dib); return false; }
        auto* px = static_cast<std::uint32_t*>(bits);
        const std::size_t count = static_cast<std::size_t>(size) * static_cast<std::size_t>(size);
        std::fill(px, px + count, fill);
        HGDIOBJ prev = SelectObject(dc, dib);
        const BOOL ok = DrawIconEx(dc, 0, 0, icon, size, size, 0, nullptr, DI_NORMAL);
        SelectObject(dc, prev);
        if (ok) out.assign(px, px + count);
        DeleteObject(dib);
        return ok != FALSE;
    };

    std::vector<std::uint32_t> onBlack, onWhite;
    const bool ok = render(0x00000000u, onBlack) && render(0x00FFFFFFu, onWhite);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    if (!ok || onBlack.size() != onWhite.size()) return nullptr;

    auto bmp = std::make_shared<WidgetBitmap>();
    bmp->width = static_cast<unsigned>(size);
    bmp->height = static_cast<unsigned>(size);
    bmp->pixels.resize(onBlack.size());
    bool anyOpaque = false;
    for (std::size_t i = 0; i < onBlack.size(); ++i) {
        const std::uint32_t bk = onBlack[i], wh = onWhite[i];
        const int b0 = static_cast<int>(bk & 0xFFu), g0 = static_cast<int>((bk >> 8) & 0xFFu), r0 = static_cast<int>((bk >> 16) & 0xFFu);
        const int b1 = static_cast<int>(wh & 0xFFu), g1 = static_cast<int>((wh >> 8) & 0xFFu), r1 = static_cast<int>((wh >> 16) & 0xFFu);
        const int a = (std::clamp(255 - (r1 - r0), 0, 255) +
                       std::clamp(255 - (g1 - g0), 0, 255) +
                       std::clamp(255 - (b1 - b0), 0, 255) + 1) / 3;
        if (a > 8) anyOpaque = true;
        const std::uint32_t pa = static_cast<std::uint32_t>(a);
        bmp->pixels[i] = (pa << 24) |
                         (static_cast<std::uint32_t>(std::min(r0, a)) << 16) |
                         (static_cast<std::uint32_t>(std::min(g0, a)) << 8) |
                         static_cast<std::uint32_t>(std::min(b0, a));
    }
    return anyOpaque ? bmp : nullptr;
}

inline std::shared_ptr<const WidgetBitmap> ExtractExeIcon(const std::wstring& exe) {
    if (exe.empty()) return nullptr;
    // NB: rpcndr.h #defines `small` as `char`, so never use it as an identifier.
    HICON largeIcon = nullptr, smallIcon = nullptr;
    std::shared_ptr<const WidgetBitmap> bmp;
    // Ask the shell for a 256 px icon; modern apps (WeChat 4.x, QQ, ...) ship one.
    if (SUCCEEDED(SHDefExtractIconW(exe.c_str(), 0, 0, &largeIcon, &smallIcon,
                                   MAKELONG(kDockIconPixels * 2, 32)))) {
        if (largeIcon) bmp = BitmapFromHicon(largeIcon, kDockIconPixels);
    }
    if (smallIcon) DestroyIcon(smallIcon);
    if (largeIcon) DestroyIcon(largeIcon);
    if (!bmp) {
        largeIcon = nullptr;
        if (ExtractIconExW(exe.c_str(), 0, &largeIcon, nullptr, 1) > 0 && largeIcon)
            bmp = BitmapFromHicon(largeIcon, kDockIconPixels);
        if (largeIcon) DestroyIcon(largeIcon);
    }
    return bmp;
}

// Cached by executable path: SHDefExtractIconW can be slow and spawns shell work.
inline std::shared_ptr<const WidgetBitmap> HighResIcon(HWND hwnd) {
    const auto exe = ExePathForWindow(hwnd);
    if (exe.empty()) return nullptr;
    static std::mutex mutex;
    static std::map<std::wstring, std::shared_ptr<const WidgetBitmap>> cache;
    std::lock_guard<std::mutex> lock(mutex);
    const auto it = cache.find(exe);
    if (it != cache.end()) return it->second;
    auto bmp = ExtractExeIcon(exe);
    cache.emplace(exe, bmp);
    return bmp;
}

// ---------------------------------------------------------------------------
// Fallback for tray apps that started before Lume (or never refreshed their
// icon): the WM_COPYDATA proxy only sees NIM_ADD / NIM_MODIFY while Lume is
// running. Such apps still have a hidden main window plus a hidden tray/message
// host window in the same process, so enumerate those windows instead.
struct BackgroundApp {
    HWND window = nullptr;
    DWORD pid = 0;
    std::wstring title;
};

inline std::wstring Lower(const std::wstring& text) {
    std::wstring out = text;
    for (auto& ch : out) if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    return out;
}
inline bool ContainsAny(const std::wstring& text, const std::vector<std::wstring>& needles) {
    for (const auto& needle : needles) if (text.find(needle) != std::wstring::npos) return true;
    return false;
}
inline std::string LowerUtf8(std::string text) {
    for (auto& ch : text) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    return text;
}
// Tray tooltips carry live status ("微信 (3)", "QQ - 2 条消息"). Strip the
// suffix so a tooltip can also be matched against a Dock item's display name.
inline std::string PlainName(const std::string& text) {
    std::string out = LowerUtf8(text);
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '(' || out[i] == '[' || (out[i] == '-' && i + 1 < out.size() && out[i + 1] == ' ')) {
            out.resize(i);
            break;
        }
    }
    const auto full = out.find("\xEF\xBC\x88");  // U+FF08 full-width '('
    if (full != std::string::npos) out.resize(full);
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\r' || out.back() == '\n')) out.pop_back();
    return out;
}
inline std::string ExeStem(const std::wstring& exe) {
    const auto slash = exe.find_last_of(L"\\/");
    return LowerUtf8(Utf8(slash == std::wstring::npos ? exe : exe.substr(slash + 1)));
}
// Identities of the apps already represented by a normal Dock icon. A tray
// entry is suppressed when it belongs to one of them, so opening WeChat from
// the tray area never adds a second WeChat icon to the running area.
struct Claims {
    std::set<std::string> exes, stems, names;
    std::set<DWORD> pids;
};
inline Claims ClaimsFrom(const std::vector<dock::Item>& dockItems) {
    Claims claims;
    auto addPath = [&](const std::string& path) {
        if (path.empty()) return;
        claims.exes.insert(dock_sources::PathKey(path));
        const auto slash = path.find_last_of("\\/");
        claims.stems.insert(LowerUtf8(slash == std::string::npos ? path : path.substr(slash + 1)));
    };
    auto addWindow = [&](std::uint64_t handle) {
        if (!handle) return;
        const HWND window = reinterpret_cast<HWND>(handle);
        if (!IsWindow(window)) return;
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid) claims.pids.insert(pid);
    };
    for (const auto& item : dockItems) {
        // Only a *running* normal icon claims the app. A pinned shortcut whose
        // program is closed must not hide the tray icon that lets it be reopened.
        const bool live = item.kind == dock::Kind::Running || item.kind == dock::Kind::Window ||
                          ((item.kind == dock::Kind::Pinned || item.kind == dock::Kind::Lume ||
                            item.kind == dock::Kind::Collection) && item.running);
        if (!live) continue;
        addPath(item.path);
        addPath(item.target);
        addPath(item.runningProgram);
        if (!item.name.empty()) {
            const auto plain = PlainName(item.name);
            if (plain.size() >= 2) claims.names.insert(plain);
        }
        addWindow(item.window);
        if (!item.animationWindows.empty()) addWindow(item.animationWindows.front());
    }
    return claims;
}

struct EnumState {
    struct Raw { HWND hwnd; DWORD pid; std::wstring cls, title; bool visible; LONG_PTR ex; };
    std::vector<Raw>* rows;
};
inline BOOL CALLBACK CollectWindows(HWND hwnd, LPARAM param) {
    auto* rows = reinterpret_cast<EnumState*>(param)->rows;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    wchar_t title[512]{}, cls[256]{};
    const int len = GetWindowTextW(hwnd, title, 512);
    GetClassNameW(hwnd, cls, 256);
    rows->push_back({hwnd, pid, cls, len > 0 ? std::wstring(title, static_cast<std::size_t>(len)) : std::wstring{},
                     IsWindowVisible(hwnd) != FALSE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE)});
    return TRUE;
}

inline std::vector<BackgroundApp> BackgroundApps(const std::set<DWORD>& skipPids) {
    std::vector<EnumState::Raw> rows;
    EnumState state{&rows};
    EnumWindows(CollectWindows, reinterpret_cast<LPARAM>(&state));

    static const std::vector<std::wstring> hostMarks = {
        L"tray", L"notifyicon", L"hostwindow", L"messagewindow", L"trayicon", L"systray"};
    static const std::vector<std::wstring> skipClassMarks = {
        L"ime", L"msctfime", L"gdi+", L"hook", L"xaml", L"corewindow", L"static",
        L"desktopwindow", L"progman", L"workerw", L"shell_traywnd", L"systemtray_main",
        L"monitor", L"control", L"cache", L"service", L"background", L"helper",
        L"tooltip", L"dispatch", L"preview", L"dock", L"lume", L"electron_systempreferences"};
    // Short words like "ime" would match ordinary titles ("Time", "Runtime"),
    // so titles get a deliberately conservative blacklist.
    static const std::vector<std::wstring> skipTitleMarks = {
        L"gdi+", L"lume", L"preview", L"default ime", L"notification", L"tray"};
    std::set<DWORD> hostPids;
    for (const auto& row : rows) {
        if (row.visible || !row.pid || row.pid == static_cast<DWORD>(GetCurrentProcessId())) continue;
        const auto cls = Lower(row.cls), title = Lower(row.title);
        if (ContainsAny(cls, hostMarks) || ContainsAny(title, hostMarks)) hostPids.insert(row.pid);
    }

    std::vector<BackgroundApp> found;
    std::set<DWORD> done;
    for (const auto& row : rows) {
        if (row.visible || row.title.empty() || row.title.size() > 256) continue;
        if (!row.pid || row.pid == static_cast<DWORD>(GetCurrentProcessId())) continue;
        if (skipPids.count(row.pid) || !hostPids.count(row.pid) || done.count(row.pid)) continue;
        if ((row.ex & WS_EX_TOOLWINDOW) && !(row.ex & WS_EX_APPWINDOW)) continue;
        if (GetWindow(row.hwnd, GW_OWNER) && !(row.ex & WS_EX_APPWINDOW)) continue;
        const auto cls = Lower(row.cls), title = Lower(row.title);
        if (ContainsAny(cls, skipClassMarks) || ContainsAny(title, skipTitleMarks)) continue;
        // The tray host window itself is a message-only window, never a main window.
        if (ContainsAny(cls, hostMarks) || ContainsAny(title, hostMarks)) continue;
        // System components live under %windir%; keep only real applications.
        const auto exe = Lower(ExePathForWindow(row.hwnd));
        if (exe.size() > 12 && (exe.compare(0, 10, L"c:\\windows") == 0 ||
                               exe.find(L"\\windows\\system32") != std::wstring::npos)) continue;
        done.insert(row.pid);
        found.push_back({row.hwnd, row.pid, row.title});
    }
    return found;
}

// Apps that hide their window instead of closing it (Electron/Qt "close to
// tray"). Show the hidden main window and fight the foreground lock.
inline bool RestoreWindow(HWND window) {
    if (!window || !IsWindow(window)) return false;
    ShowWindow(window, SW_RESTORE);
    ShowWindowAsync(window, SW_SHOW);
    BringWindowToTop(window);
    SetForegroundWindow(window);
    if (GetForegroundWindow() != window) {
        const DWORD foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
        const DWORD self = GetCurrentThreadId();
        if (foregroundThread && foregroundThread != self) {
            AttachThreadInput(self, foregroundThread, TRUE);
            ShowWindow(window, SW_SHOW);
            BringWindowToTop(window);
            SetForegroundWindow(window);
            AttachThreadInput(self, foregroundThread, FALSE);
        }
    }
    return true;
}
}  // namespace detail

struct Rules {
    bool mergeRare = true;
    bool expanded = false;
    int maxShown = kDefaultMaxShown;
    std::set<std::string> hidden;
    std::set<std::string> favorites;
    std::map<std::string, int> usage;
};

inline void LoadRules(const std::string& text, Rules& rules) {
    try {
        const auto json = nlohmann::json::parse(text);
        if (!json.is_object()) return;
        if (json.contains("mergeRare") && json.at("mergeRare").is_boolean()) rules.mergeRare = json.at("mergeRare").get<bool>();
        if (json.contains("maxShown") && json.at("maxShown").is_number_integer())
            rules.maxShown = std::clamp(json.at("maxShown").get<int>(), 1, 24);
        auto strings = [&](const char* key, std::set<std::string>& out) {
            if (!json.contains(key) || !json.at(key).is_array()) return;
            for (const auto& value : json.at(key)) if (value.is_string()) out.insert(value.get<std::string>());
        };
        strings("hidden", rules.hidden);
        strings("favorites", rules.favorites);
        if (json.contains("usage") && json.at("usage").is_object())
            for (auto it = json.at("usage").begin(); it != json.at("usage").end(); ++it)
                if (it.value().is_number_integer()) rules.usage[it.key()] = it.value().get<int>();
    } catch (...) {}
}
inline std::string SaveRules(const Rules& rules) {
    try {
        return nlohmann::json{{"version", 1}, {"mergeRare", rules.mergeRare}, {"maxShown", rules.maxShown},
            {"hidden", rules.hidden}, {"favorites", rules.favorites}, {"usage", rules.usage}}.dump();
    } catch (...) { return "{}"; }
}

struct Entry {
    std::string key, name;
    cc::TrayOverflowItem native;
    HWND window = nullptr;  // hidden main window, set for the enumeration fallback
    // Process identity used to deduplicate against normal Dock running icons.
    std::string exeKey, exeStem, plainName;
    DWORD pid = 0;
};

class Area final {
public:
    void Refresh() {
        cc::EnsureTrayProxyStarted();
        const auto live = cc::SnapshotTrayProxyItems();
        std::vector<Entry> next;
        std::set<std::string> seen;
        std::set<DWORD> trayPids;
        auto identify = [](Entry& entry, HWND window) {
            GetWindowThreadProcessId(window, &entry.pid);
            const auto exe = detail::ExePathForWindow(window);
            if (!exe.empty()) {
                entry.exeKey = dock_sources::PathKey(Utf8(exe));
                entry.exeStem = detail::ExeStem(exe);
            }
            entry.plainName = detail::PlainName(entry.name);
        };
        for (const auto& icon : live) {
            if (!icon.hwnd || !IsWindow(icon.hwnd)) continue;
            const auto key = MakeKey(icon.hwnd, icon.uID);
            if (!seen.insert(key).second) continue;
            Entry entry{};
            entry.key = key;
            entry.name = Utf8(icon.name);
            if (entry.name.empty()) entry.name = "后台应用";
            entry.native = icon;
            identify(entry, icon.hwnd);
            next.push_back(std::move(entry));
            DWORD pid = 0;
            GetWindowThreadProcessId(icon.hwnd, &pid);
            if (pid) trayPids.insert(pid);
        }
        // Tray apps that started before Lume never report NIM_ADD to the proxy.
        // Their hidden main window is still there, so surface it as a fallback.
        for (const auto& app : detail::BackgroundApps(trayPids)) {
            const auto key = std::string(kPrefix) + "bg:" +
                             std::to_string(reinterpret_cast<std::uintptr_t>(app.window));
            if (!seen.insert(key).second) continue;
            Entry entry{};
            entry.key = key;
            entry.name = Utf8(app.title);
            if (entry.name.empty()) entry.name = "后台应用";
            entry.window = app.window;
            identify(entry, app.window);
            next.push_back(std::move(entry));
        }
        entries_ = std::move(next);
    }

    // Visible Dock items (Kind::Running). Called after dock::DockItemsFor.
    // When merging is on, infrequently used icons collapse into one "more" item.
    // A tray entry whose app already has a normal (pinned/running/window) Dock
    // icon is skipped: the app is open, so there must be only one icon for it.
    std::vector<dock::Item> Items(bool showRunning, const std::vector<dock::Item>& dockItems) const {
        std::vector<dock::Item> out;
        if (!showRunning) return out;
        claims_ = detail::ClaimsFrom(dockItems);
        std::vector<const Entry*> common, rare;
        for (const auto& entry : entries_) {
            if (rules_.hidden.count(entry.key) || Duplicated(entry)) continue;
            const auto used = rules_.usage.find(entry.key);
            const bool frequent = rules_.favorites.count(entry.key) != 0 ||
                                  (used != rules_.usage.end() && used->second > 0);
            if (frequent) common.push_back(&entry);
            else rare.push_back(&entry);
        }
        std::stable_sort(common.begin(), common.end(), [&](const Entry* a, const Entry* b) {
            const auto ua = rules_.usage.find(a->key), ub = rules_.usage.find(b->key);
            const int va = ua == rules_.usage.end() ? 0 : ua->second, vb = ub == rules_.usage.end() ? 0 : ub->second;
            return va > vb;
        });
        const int limit = std::max(1, rules_.maxShown);
        std::vector<const Entry*> visible;
        for (const Entry* entry : common)
            if (static_cast<int>(visible.size()) < limit) visible.push_back(entry);
            else rare.push_back(entry);
        if (!rules_.mergeRare || rules_.expanded) {
            for (const Entry* entry : rare) visible.push_back(entry);
        }
        for (const Entry* entry : visible) {
            dock::Item item{};
            item.kind = dock::Kind::Running;
            item.path = entry->key;
            item.name = entry->name;
            item.running = true;
            out.push_back(std::move(item));
        }
        if (rules_.mergeRare && !rules_.expanded && !rare.empty()) {
            dock::Item item{};
            item.kind = dock::Kind::Running;
            item.path = kMore;
            item.name = "更多 (" + std::to_string(rare.size()) + ")";
            item.running = true;
            out.push_back(std::move(item));
        }
        return out;
    }

    std::shared_ptr<const WidgetBitmap> Icon(const std::string& key) const {
        if (IsMore(key)) {
            for (const auto& entry : entries_)
                if (!rules_.hidden.count(entry.key) && !Duplicated(entry)) {
                    if (const auto hi = detail::HighResIcon(IconWindow(entry))) return hi;
                    if (entry.native.icon) return entry.native.icon;
                }
            return {};
        }
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        if (it == entries_.end()) return {};
        if (const auto hi = detail::HighResIcon(IconWindow(*it))) return hi;
        return it->native.icon;
    }
    std::string Name(const std::string& key) const {
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        return it == entries_.end() ? std::string{} : it->name;
    }
    bool Contains(const std::string& key) const {
        return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
    }
    // Tray items forward the click to the app's owner window exactly as a
    // native tray click would; enumeration fallbacks show their hidden window.
    // Returns false for the "more" item.
    bool Click(const std::string& key, bool rightClick, POINT screen) {
        if (IsMore(key)) return false;
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        if (it == entries_.end()) return false;
        rules_.usage[key] += 1;
        if (it->window) return detail::RestoreWindow(it->window);
        return cc::DispatchTrayItemClick(it->native, rightClick, screen);
    }
    void ToggleExpanded() { rules_.expanded = !rules_.expanded; }
    bool Expanded() const { return rules_.expanded; }
    void Hide(const std::string& key) { rules_.hidden.insert(key); }
    void Unhide(const std::string& key) { rules_.hidden.erase(key); }
    void UnhideAll() { rules_.hidden.clear(); }
    void ToggleFavorite(const std::string& key) {
        if (!rules_.favorites.erase(key)) rules_.favorites.insert(key);
    }
    bool Favorite(const std::string& key) const { return rules_.favorites.count(key) != 0; }
    void ToggleMerge() { rules_.mergeRare = !rules_.mergeRare; rules_.expanded = false; }
    bool Merge() const { return rules_.mergeRare; }
    const std::set<std::string>& Hidden() const { return rules_.hidden; }
    std::vector<std::string> HiddenNames() const {
        std::vector<std::string> out;
        for (const auto& key : rules_.hidden) out.push_back(Name(key).empty() ? key : Name(key));
        return out;
    }
    const Rules& Prefs() const { return rules_; }
    Rules& Prefs() { return rules_; }
    void SetRules(Rules rules) { rules_ = std::move(rules); }
private:
    bool Duplicated(const Entry& entry) const {
        if (!entry.exeKey.empty() && claims_.exes.count(entry.exeKey)) return true;
        if (!entry.exeStem.empty() && claims_.stems.count(entry.exeStem)) return true;
        if (entry.pid && claims_.pids.count(entry.pid)) return true;
        return entry.plainName.size() >= 2u && claims_.names.count(entry.plainName) != 0;
    }
    static HWND IconWindow(const Entry& entry) {
        return entry.window ? entry.window : entry.native.hwnd;
    }
    Rules rules_;
    std::vector<Entry> entries_;
    mutable detail::Claims claims_;
};
}  // namespace lume::shell::dock_tray
