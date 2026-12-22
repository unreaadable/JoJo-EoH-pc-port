// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace RecompAchievements {

void RegisterTrophies(const std::string& collection, unsigned user,
                      const std::filesystem::path& definitions,
                      const std::vector<std::pair<int, std::uint64_t>>& unlocked);
void Unlock(const std::string& collection, unsigned user, unsigned id);
void Frame();
void SaveLoaded();
void MarkCasual();
// Whether RecompLauncher shows the notification for this trophy, so the game shouldn't.
bool LauncherShowsToast(int id);
void Shutdown();

}
