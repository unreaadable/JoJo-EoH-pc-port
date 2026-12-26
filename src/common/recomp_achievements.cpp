// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/logging/log.h"
#include "common/recomp_achievements.h"

#include <atomic>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include <pugixml.hpp>
#include <rl_achievements.h>

namespace RecompAchievements {
namespace {

std::mutex mutex;
std::atomic<bool> active{false};
std::string current_collection;
unsigned current_user{};
std::unordered_set<unsigned> listed_ids;
bool casual{};
bool save_loaded{};

// RecompLauncher's list for this game (docs/recomp-achievements-list.json) unlocks by event name.
// The platinum and the online trophies aren't on it.
bool IsListed(int id) {
    return id >= 1 && (id < 40 || id > 42);
}

std::string EventName(unsigned id) {
    return "trophy_" + std::to_string(id);
}

// Where RecompLauncher keeps the achievement lists it has loaded.
std::filesystem::path ListsFolder() {
    std::filesystem::path data;
#ifdef _WIN32
    if (const wchar_t* roaming = _wgetenv(L"APPDATA"); roaming && *roaming) data = roaming;
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        data = xdg;
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        data = std::filesystem::path{home} / ".local" / "share";
    }
#endif
    if (data.empty()) return {};
    return data / "com.recomplauncher.app" / "achievements" / "lists";
}

// The launcher asks every game to hide its notifications, even when it has no list for the game
// and will show none itself. It doesn't tell the game which it is, so look at the list it loaded.
// A new list isn't public until its review is done: until then only its maker has one.
bool LauncherHasList(unsigned id) {
    const auto folder = ListsFolder();
    if (folder.empty()) return false;
    const std::string event = EventName(id);
    std::error_code ec;
    for (std::filesystem::directory_iterator it{folder, ec}, end; !ec && it != end;
         it.increment(ec)) {
        const auto name = it->path().filename().u8string();
        if (!name.starts_with(u8"jojo") || !name.ends_with(u8".json")) continue;
        std::ifstream file{it->path(), std::ios::binary};
        const auto list = nlohmann::json::parse(file, nullptr, false);
        if (!list.is_object()) continue;
        const auto achievements = list.find("achievements");
        if (achievements == list.end() || !achievements->is_array()) continue;
        for (const auto& item : *achievements) {
            if (!item.is_object()) continue;
            const auto found = item.find("event");
            if (found != item.end() && found->is_string() &&
                found->get_ref<const std::string&>() == event) {
                return true;
            }
        }
    }
    return false;
}

}

void RegisterTrophies(const std::string& collection, unsigned user,
                      const std::filesystem::path& definitions,
                      const std::vector<std::pair<int, std::uint64_t>>& unlocked) {
    std::scoped_lock lock{mutex};
    if (active || (!std::getenv("RL_SESSION") && !std::getenv("RL_ACH_TEST"))) return;
    pugi::xml_document doc;
    if (!doc.load_file(definitions.native().c_str())) return;
    for (const auto& node : doc.child("trophyconf").children("trophy")) {
        const int id = node.attribute("id").as_int(-1);
        if (IsListed(id)) listed_ids.insert(static_cast<unsigned>(id));
    }
    if (listed_ids.empty()) return;
    current_collection = collection;
    current_user = user;
    rl_ach_set_info(nullptr, "0.4.8");
    rl_ach_init("", nullptr, nullptr);
    for (const auto& [id, timestamp] : unlocked) {
        if (id >= 0 && listed_ids.contains(static_cast<unsigned>(id))) {
            rl_ach_event_earlier(EventName(static_cast<unsigned>(id)).c_str());
        }
    }
    if (casual) rl_ach_casual("cheats");
    if (save_loaded) rl_ach_save_loaded();
    active = true;
}

void Unlock(const std::string& collection, unsigned user, unsigned id) {
    if (!active) return;
    std::scoped_lock lock{mutex};
    if (active && collection == current_collection && user == current_user && listed_ids.contains(id)) {
        rl_ach_event(EventName(id).c_str());
    }
}

void Frame() {
    if (!active) return;
    std::scoped_lock lock{mutex};
    if (active) rl_ach_frame();
}

void SaveLoaded() {
    std::scoped_lock lock{mutex};
    save_loaded = true;
    if (active) rl_ach_save_loaded();
}

void MarkCasual() {
    std::scoped_lock lock{mutex};
    if (casual) return;
    casual = true;
    if (active) rl_ach_casual("cheats");
}

bool LauncherShowsToast(int id) {
    if (!active) return false;
    std::scoped_lock lock{mutex};
    // The launcher says nothing about trophies that aren't on its list, or without a list.
    const bool listed = id >= 0 && listed_ids.contains(static_cast<unsigned>(id));
    const bool launcher = active && listed && rl_ach_quiet_toasts() &&
                          LauncherHasList(static_cast<unsigned>(id));
    LOG_INFO(Lib_NpTrophy, "Trophy {}: notification shown by {}", id,
             launcher ? "RecompLauncher" : "the game");
    return launcher;
}

void Shutdown() {
    std::scoped_lock lock{mutex};
    if (active.exchange(false)) rl_ach_shutdown();
}

}
