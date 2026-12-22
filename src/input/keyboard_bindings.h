// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <map>
#include <string>
#include <vector>
#include "common/types.h"

namespace Input {

// Reads keyboard_bindings.json, written by RecompLauncher: action name -> SDL keycodes and mouse
// IDs. An action with an empty list is unbound. Actions that aren't in the file are not returned.
std::map<std::string, std::vector<u32>> LoadKeyboardBindings();

}
