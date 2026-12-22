// SPDX-License-Identifier: GPL-2.0-or-later

#include "input/keyboard_bindings.h"

#include <cctype>
#include <fstream>
#include <unordered_map>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <nlohmann/json.hpp>
#include "common/logging/log.h"
#include "common/path_util.h"
#include "input/input_handler.h"

namespace Input {
namespace {

// The launcher names keys by position on a US keyboard, not by what the layout types.
const std::unordered_map<std::string, std::vector<SDL_Scancode>> scancodes = {
    {"return", {SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER}},
    {"escape", {SDL_SCANCODE_ESCAPE}},
    {"space", {SDL_SCANCODE_SPACE}},
    {"tab", {SDL_SCANCODE_TAB}},
    {"backspace", {SDL_SCANCODE_BACKSPACE}},
    {"shift", {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT}},
    {"ctrl", {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL}},
    {"alt", {SDL_SCANCODE_LALT, SDL_SCANCODE_RALT}},
    {"up", {SDL_SCANCODE_UP}},
    {"down", {SDL_SCANCODE_DOWN}},
    {"left", {SDL_SCANCODE_LEFT}},
    {"right", {SDL_SCANCODE_RIGHT}},
    {"pageup", {SDL_SCANCODE_PAGEUP}},
    {"pagedown", {SDL_SCANCODE_PAGEDOWN}},
    {"home", {SDL_SCANCODE_HOME}},
    {"end", {SDL_SCANCODE_END}},
    {"insert", {SDL_SCANCODE_INSERT}},
    {"delete", {SDL_SCANCODE_DELETE}},
    {"capslock", {SDL_SCANCODE_CAPSLOCK}},
    {"scrolllock", {SDL_SCANCODE_SCROLLLOCK}},
    {"numlock", {SDL_SCANCODE_NUMLOCKCLEAR}},
    {"printscreen", {SDL_SCANCODE_PRINTSCREEN}},
    {"pause", {SDL_SCANCODE_PAUSE}},
    {"contextmenu", {SDL_SCANCODE_APPLICATION}},
    {"minus", {SDL_SCANCODE_MINUS}},
    {"equal", {SDL_SCANCODE_EQUALS}},
    {"bracketleft", {SDL_SCANCODE_LEFTBRACKET}},
    {"bracketright", {SDL_SCANCODE_RIGHTBRACKET}},
    {"backslash", {SDL_SCANCODE_BACKSLASH, SDL_SCANCODE_NONUSHASH}},
    {"semicolon", {SDL_SCANCODE_SEMICOLON}},
    {"quote", {SDL_SCANCODE_APOSTROPHE}},
    {"backquote", {SDL_SCANCODE_GRAVE}},
    {"comma", {SDL_SCANCODE_COMMA}},
    {"period", {SDL_SCANCODE_PERIOD}},
    {"slash", {SDL_SCANCODE_SLASH}},
    {"intlbackslash", {SDL_SCANCODE_NONUSBACKSLASH}},
    {"intlro", {SDL_SCANCODE_INTERNATIONAL1}},
    {"intlyen", {SDL_SCANCODE_INTERNATIONAL3}},
    {"numpad0", {SDL_SCANCODE_KP_0}},
    {"numpaddecimal", {SDL_SCANCODE_KP_PERIOD}},
    {"numpadcomma", {SDL_SCANCODE_KP_COMMA, SDL_SCANCODE_INTERNATIONAL6}},
    {"numpadadd", {SDL_SCANCODE_KP_PLUS}},
    {"numpadsubtract", {SDL_SCANCODE_KP_MINUS}},
    {"numpadmultiply", {SDL_SCANCODE_KP_MULTIPLY}},
    {"numpaddivide", {SDL_SCANCODE_KP_DIVIDE}},
    {"numpadequal", {SDL_SCANCODE_KP_EQUALS}},
    {"numpadenter", {SDL_SCANCODE_KP_ENTER}},
};

const std::unordered_map<std::string, u32> mouse_inputs = {
    {"mouseleft", SDL_BUTTON_LEFT},      {"mouseright", SDL_BUTTON_RIGHT},
    {"mousemiddle", SDL_BUTTON_MIDDLE},  {"mouse4", SDL_BUTTON_X1},
    {"mouse5", SDL_BUTTON_X2},           {"wheelup", SDL_MOUSE_WHEEL_UP},
    {"wheeldown", SDL_MOUSE_WHEEL_DOWN},
};

std::vector<SDL_Scancode> FindScancodes(const std::string& name) {
    if (const auto it = scancodes.find(name); it != scancodes.end()) {
        return it->second;
    }
    const auto offset = [](SDL_Scancode first, int n) {
        return std::vector{static_cast<SDL_Scancode>(first + n)};
    };
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z') {
        return offset(SDL_SCANCODE_A, name[0] - 'a');
    }
    // Zero comes after nine in SDL's tables.
    if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') {
        return offset(SDL_SCANCODE_1, (name[0] - '0' + 9) % 10);
    }
    if (name.size() == 7 && name.starts_with("numpad") && name[6] >= '1' && name[6] <= '9') {
        return offset(SDL_SCANCODE_KP_1, name[6] - '1');
    }
    if (name.size() >= 2 && name.size() <= 3 && name[0] == 'f' &&
        name.find_first_not_of("0123456789", 1) == std::string::npos) {
        const int n = std::stoi(name.substr(1));
        if (n >= 1 && n <= 12) {
            return offset(SDL_SCANCODE_F1, n - 1);
        }
        if (n >= 13 && n <= 24) {
            return offset(SDL_SCANCODE_F13, n - 13);
        }
    }
    return {};
}

std::vector<u32> FindInputs(std::string_view key) {
    std::string name;
    for (const unsigned char c : key) {
        if (std::isalnum(c)) {
            name += static_cast<char>(std::tolower(c));
        }
    }
    if (const auto it = mouse_inputs.find(name); it != mouse_inputs.end()) {
        return {it->second};
    }
    std::vector<u32> result;
    for (const auto scancode : FindScancodes(name)) {
        const auto keycode = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, true);
        if (keycode != SDLK_UNKNOWN) {
            result.push_back(keycode);
        }
    }
    return result;
}

} // namespace

std::map<std::string, std::vector<u32>> LoadKeyboardBindings() {
    std::map<std::string, std::vector<u32>> result;
    std::ifstream file(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                       "keyboard_bindings.json");
    if (!file) {
        return result;
    }
    const auto json = nlohmann::json::parse(file, nullptr, false);
    if (!json.is_object() || !json.contains("keys") || !json["keys"].is_object()) {
        LOG_WARNING(Input, "keyboard_bindings.json has no keys to read, using the defaults");
        return result;
    }
    for (const auto& [action, value] : json["keys"].items()) {
        if (!value.is_string()) {
            continue;
        }
        const auto text = value.get<std::string>();
        std::vector<u32> inputs;
        bool named = false;
        for (size_t start = 0; start <= text.size();) {
            const size_t end = std::min(text.find('|', start), text.size());
            const auto key = std::string_view(text).substr(start, end - start);
            start = end + 1;
            if (key.find_first_not_of(' ') == std::string_view::npos) {
                continue;
            }
            named = true;
            const auto found = FindInputs(key);
            if (found.empty()) {
                LOG_WARNING(Input, "Unknown key \"{}\" for {}", key, action);
            }
            inputs.insert(inputs.end(), found.begin(), found.end());
        }
        // Keep the default when none of the keys is known, rather than leaving it unbound.
        if (!named || !inputs.empty()) {
            result[action] = std::move(inputs);
        }
    }
    return result;
}

} // namespace Input
