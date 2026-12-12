#pragma once
// Dock "tray running area": surface background tray apps (WeChat, QQ, ...)
// as first-class Dock items using the native tray proxy introduced by PR #87.
// Header-only on purpose so no CMake source list has to change.
#include "core/dock/dock_model.h"
#include "platform/windows/control_center/system_controls.h"
#include "platform/windows/control_center/tray_icon_proxy.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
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
};

class Area final {
public:
    void Refresh() {
        cc::EnsureTrayProxyStarted();
        const auto live = cc::SnapshotTrayProxyItems();
        std::vector<Entry> next;
        std::set<std::string> seen;
        for (const auto& icon : live) {
            if (!icon.hwnd || !IsWindow(icon.hwnd)) continue;
            const auto key = MakeKey(icon.hwnd, icon.uID);
            if (!seen.insert(key).second) continue;
            std::string name = Utf8(icon.name);
            if (name.empty()) name = "后台应用";
            next.push_back({key, std::move(name), icon});
        }
        entries_ = std::move(next);
    }

    // Visible Dock items (Kind::Running). Called after dock::DockItemsFor.
    // When merging is on, infrequently used icons collapse into one "more" item.
    std::vector<dock::Item> Items(bool showRunning) const {
        std::vector<dock::Item> out;
        if (!showRunning) return out;
        std::vector<const Entry*> common, rare;
        for (const auto& entry : entries_) {
            if (rules_.hidden.count(entry.key)) continue;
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
                if (entry.native.icon && !rules_.hidden.count(entry.key)) return entry.native.icon;
            return {};
        }
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        return it == entries_.end() ? std::shared_ptr<const WidgetBitmap>{} : it->native.icon;
    }
    std::string Name(const std::string& key) const {
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        return it == entries_.end() ? std::string{} : it->name;
    }
    bool Contains(const std::string& key) const {
        return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
    }
    // Forwards the click to the tray app's owner window, exactly as a click
    // on the native tray icon would. Returns false for the "more" item.
    bool Click(const std::string& key, bool rightClick, POINT screen) {
        if (IsMore(key)) return false;
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        if (it == entries_.end()) return false;
        rules_.usage[key] += 1;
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
    Rules rules_;
    std::vector<Entry> entries_;
};
}  // namespace lume::shell::dock_tray
