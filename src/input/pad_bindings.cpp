// SPDX-License-Identifier: GPL-2.0-or-later

#include "input/pad_bindings.h"

#include <array>
#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include "common/path_util.h"

namespace Input {
namespace {

using Button = Libraries::Pad::OrbisPadButtonDataOffset;
struct ButtonName {
    const char* name;
    Button button;
};

constexpr std::array buttons{
    ButtonName{"cross", Button::Cross}, ButtonName{"circle", Button::Circle},
    ButtonName{"square", Button::Square}, ButtonName{"triangle", Button::Triangle},
    ButtonName{"l1", Button::L1}, ButtonName{"r1", Button::R1},
    ButtonName{"l2", Button::L2}, ButtonName{"r2", Button::R2},
    ButtonName{"l3", Button::L3}, ButtonName{"r3", Button::R3},
    ButtonName{"options", Button::Options}, ButtonName{"touchpad", Button::TouchPad},
    ButtonName{"up", Button::Up}, ButtonName{"down", Button::Down},
    ButtonName{"left", Button::Left}, ButtonName{"right", Button::Right},
};

std::string Normalize(std::string value) {
    std::string result;
    for (unsigned char c : value) {
        if (std::isalnum(c)) result += static_cast<char>(std::tolower(c));
    }
    if (result == "a") return "cross";
    if (result == "b") return "circle";
    if (result == "x") return "square";
    if (result == "y") return "triangle";
    if (result == "lb") return "l1";
    if (result == "rb") return "r1";
    if (result == "lt") return "l2";
    if (result == "rt") return "r2";
    if (result == "leftstick" || result == "ls") return "l3";
    if (result == "rightstick" || result == "rs") return "r3";
    if (result == "start" || result == "menu") return "options";
    if (result == "back" || result == "view") return "touchpad";
    if (result.starts_with("dpad")) return result.substr(4);
    return result;
}

struct Bindings {
    std::array<Button, buttons.size()> sources{};
    bool enabled{};
    bool swap_sticks{};
    bool invert_left_x{}, invert_left_y{}, invert_right_x{}, invert_right_y{};

    Bindings() {
        for (size_t i = 0; i < buttons.size(); ++i) sources[i] = buttons[i].button;
        const auto path = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "pad_bindings.json";
        std::ifstream file(path);
        if (!file) return;
        const auto json = nlohmann::json::parse(file, nullptr, false);
        if (!json.is_object()) return;
        enabled = true;
        if (json.contains("buttons") && json["buttons"].is_object()) {
            const auto& values = json["buttons"];
            for (size_t i = 0; i < buttons.size(); ++i) {
                if (!values.contains(buttons[i].name) || !values[buttons[i].name].is_string()) continue;
                const auto name = Normalize(values[buttons[i].name].get<std::string>());
                for (const auto& entry : buttons) {
                    if (name == entry.name) sources[i] = entry.button;
                }
            }
        }
        if (json.contains("sticks") && json["sticks"].is_object()) {
            const auto& sticks = json["sticks"];
            auto flag = [&](const char* key) {
                return sticks.contains(key) && sticks[key].is_boolean() && sticks[key].get<bool>();
            };
            swap_sticks = flag("swap");
            invert_left_x = flag("invert_left_x");
            invert_left_y = flag("invert_left_y");
            invert_right_x = flag("invert_right_x");
            invert_right_y = flag("invert_right_y");
        }
    }
};

}

State ApplyPadBindings(const State& state) {
    static const Bindings bindings;
    if (!bindings.enabled) return state;
    State result = state;
    const auto original = std::to_underlying(state.buttonsState);
    auto mapped = original;
    for (const auto& entry : buttons) mapped &= ~std::to_underlying(entry.button);
    for (size_t i = 0; i < buttons.size(); ++i) {
        if (original & std::to_underlying(bindings.sources[i])) mapped |= std::to_underlying(buttons[i].button);
    }
    result.buttonsState = static_cast<Button>(mapped);
    auto trigger = [&](Button source) -> int {
        if (source == Button::L2) return state.axes[std::to_underlying(Axis::TriggerLeft)];
        if (source == Button::R2) return state.axes[std::to_underlying(Axis::TriggerRight)];
        return (original & std::to_underlying(source)) ? 255 : 0;
    };
    result.axes[std::to_underlying(Axis::TriggerLeft)] = trigger(bindings.sources[6]);
    result.axes[std::to_underlying(Axis::TriggerRight)] = trigger(bindings.sources[7]);
    if (bindings.swap_sticks) {
        std::swap(result.axes[0], result.axes[2]);
        std::swap(result.axes[1], result.axes[3]);
    }
    auto invert = [](int value) { return value == 128 ? 128 : 255 - value; };
    if (bindings.invert_left_x) result.axes[0] = invert(result.axes[0]);
    if (bindings.invert_left_y) result.axes[1] = invert(result.axes[1]);
    if (bindings.invert_right_x) result.axes[2] = invert(result.axes[2]);
    if (bindings.invert_right_y) result.axes[3] = invert(result.axes[3]);
    return result;
}

}
