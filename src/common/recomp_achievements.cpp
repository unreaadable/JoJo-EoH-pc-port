// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/logging/log.h"
#include "common/recomp_achievements.h"

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <unordered_set>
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
    rl_ach_set_info(nullptr, "0.4.6");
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
    // The launcher says nothing about trophies that aren't on its list.
    const bool listed = id >= 0 && listed_ids.contains(static_cast<unsigned>(id));
    const bool launcher = active && listed && rl_ach_quiet_toasts();
    LOG_INFO(Lib_NpTrophy, "Trophy {}: notification shown by {}", id,
             launcher ? "RecompLauncher" : "the game");
    return launcher;
}

void Shutdown() {
    std::scoped_lock lock{mutex};
    if (active.exchange(false)) rl_ach_shutdown();
}

}
