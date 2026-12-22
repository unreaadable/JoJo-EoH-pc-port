// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <string>

// The names, grades and descriptions in the game's trophy file are encrypted with a console key the
// port doesn't have. When they can't be read, this writes a readable list in their place, so that
// trophies can unlock. A list that can be read is left alone.
// trophy_dir is the folder the trophy file was extracted to. Returns false if there's no usable list.
bool EnsureReadableTrophies(const std::filesystem::path& trophy_dir, const std::string& np_comm_id);

// The same check for a player's own trophy progress file.
bool IsReadableTrophyFile(const std::filesystem::path& path);
