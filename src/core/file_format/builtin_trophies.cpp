// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <system_error>
#include <vector>
#include <fmt/format.h>
#include <pugixml.hpp>

#include "common/logging/log.h"
#include "core/file_format/builtin_trophies.h"

namespace {

struct BuiltinTrophy {
    char grade;
    const char* name;
    const char* detail;
};

// In the order of the game's own trophy numbers, starting at 0.
constexpr std::array<BuiltinTrophy, 46> TROPHIES{{
    {'P', "JoJo's Bizarre Adventure",
     "Get every other trophy."},
    {'S', "You're an experienced fighter...",
     "Get an S Rank in 5 Story Mode battles."},
    {'G', "Battle Genius",
     "Get an S Rank in every Story Mode battle."},
    {'B', "Gimme a break. That sounds absolutely insane...",
     "Finish Chapter 1 of Story Mode."},
    {'B', "You're Jean Pierre the turtle guy, right?",
     "Finish Chapter 2 of Story Mode."},
    {'B', "T-Terrifying! The young Jotaro's terrifying!",
     "Finish Chapter 3 of Story Mode."},
    {'B', "I'm Jonathan Joestar!",
     "Finish Chapter 4 of Story Mode."},
    {'B', "Who's this mangy old fart?",
     "Finish Chapter 5 of Story Mode."},
    {'B', "This man is my father!",
     "Finish Chapter 6 of Story Mode."},
    {'B', "My friends...the Corpse...I've lost everything...",
     "Finish Chapter 7 of Story Mode."},
    {'B', "I may be able to find a clue as to who I am!",
     "Finish Chapter 8 of Story Mode."},
    {'B', "Bow before my reality!",
     "Finish Chapter 9 of Story Mode."},
    {'B', "That's all I have to say...",
     "Finish Chapter 10 of Story Mode."},
    {'B', "He will bring salvation to the human race!",
     "Finish Chapter 11 of Story Mode."},
    {'G', "Sorry for not paying attention...",
     "Finish Story Mode."},
    {'S', "It's been a difficult road. We couldn't have come this far without some luck...",
     "Finish 5 missions."},
    {'B', "I can get anything I want!",
     "Collect 50 Kameyu Stickers."},
    {'B', "Heh heh heh...no need to hold back!",
     "Win 10 Revenge battles."},
    {'B', "I-I can't speak...or breathe...!",
     "Win a game of Cheating Poker."},
    {'B', "I'm gonna pound you into shape!",
     "Play your first Free Battle."},
    {'S', "Fight club!",
     "Finish 5 Free Battles."},
    {'B', "Let's go, JoJo!",
     "Use a Dual Combo 10 times."},
    {'S', "You must be eliminated!",
     "Use a Dual Combo Finish 5 times."},
    {'B', "You and me. Two Hamons!",
     "Use a Dual Heat Attack 10 times."},
    {'B', "Time to get desperate!",
     "Use a Flash Burst 10 times."},
    {'B', "Now you've got some fire in your eyes!",
     "Use a Flash Cancel 5 times."},
    {'S', "Weak, WEAK!",
     "Use a Guard Break 5 times."},
    {'B', "I believe you just shivered.",
     "Use a Style Action 25 times in battle."},
    {'B', "You can attack that quickly, from so far away...?",
     "Use an EX Skill 10 times."},
    {'B', "A Goddess was born in this world!",
     "Recover health in the Dimensional Wall 5 times."},
    {'B', "Time to find out who this guy really is!",
     "Throw 10 stage objects."},
    {'B', "Let's put the final nail in the coffin.",
     "Defeat 5 opponents with a Dual Heat Attack."},
    {'S', "The winner is...me! By a mile!",
     "Defeat every opponent in one battle with a Dual Heat Attack."},
    {'B', "Just who am I...?",
     "Earn your first JoJolity."},
    {'B', "I happen to be very familiar with video games...",
     "Meet 50 JoJolity conditions."},
    {'S', "You've played this game a ton, haven't you?!",
     "Meet 100 JoJolity conditions."},
    {'B', "I'll just share this terrible omen with you...",
     "Trigger your first Dramatic Finish."},
    {'S', "Tacos",
     "Trigger every Dramatic Finish."},
    {'B', "Di Molto! Great!",
     "Land a combo of 40 hits or more."},
    {'B', "That's good! That's the BEST!",
     "Land a combo of 60 hits or more."},
    {'B', "Only adventurers exist here!",
     "Play your first online battle."},
    {'B', "You came prepared for this, right?",
     "Play your first online battle with 4 players."},
    {'S', "Hmm...so piercing... You look much fiercer now...",
     "Play 5 online battles."},
    {'B', "Drink some tea...and let's have a little chat...",
     "Buy 50 shop items."},
    {'S', "Th-there are so many in this age...",
     "Buy 150 shop items."},
    {'B', "Your memories are mine!",
     "Complete the JoJo Glossary."},
}};

} // namespace

bool IsReadableTrophyFile(const std::filesystem::path& path) {
    pugi::xml_document doc;
    return doc.load_file(path.native().c_str()) && doc.child("trophyconf").child("trophy");
}

bool EnsureReadableTrophies(const std::filesystem::path& trophy_dir,
                            const std::string& np_comm_id) {
    const auto xml_dir = trophy_dir / "Xml";
    const auto conf = xml_dir / "TROPCONF.XML";
    const auto main = xml_dir / "TROP.XML";
    if (IsReadableTrophyFile(conf) && IsReadableTrophyFile(main)) {
        return true;
    }

    // The icons aren't encrypted: they show whether this is the set of 46 the list was made for.
    std::error_code ec;
    const auto icon = [&](std::size_t id) {
        return trophy_dir / "Icons" / fmt::format("TROP{:03d}.PNG", id);
    };
    if (!std::filesystem::exists(icon(TROPHIES.size() - 1), ec) ||
        std::filesystem::exists(icon(TROPHIES.size()), ec)) {
        LOG_ERROR(Loader, "The trophy list of {} can't be read, and there's no built-in one for it",
                  np_comm_id);
        return false;
    }

    pugi::xml_document doc;
    auto root = doc.append_child("trophyconf");
    root.append_attribute("version") = "1.1";
    root.append_child("npcommid").text() = np_comm_id.c_str();
    root.append_child("title-name").text() = "JoJo's Bizarre Adventure: Eyes of Heaven";
    root.append_child("title-detail").text() = "JoJo's Bizarre Adventure: Eyes of Heaven trophies";
    for (std::size_t id = 0; id < TROPHIES.size(); ++id) {
        const auto& trophy = TROPHIES[id];
        const char grade[]{trophy.grade, '\0'};
        auto node = root.append_child("trophy");
        node.append_attribute("id") = fmt::format("{:03d}", id).c_str();
        node.append_attribute("hidden") = "no";
        node.append_attribute("ttype") = grade;
        node.append_attribute("pid") = trophy.grade == 'P' ? "-1" : "000";
        node.append_child("name").text() = trophy.name;
        node.append_child("detail").text() = trophy.detail;
    }

    // Unreadable translations would be picked over the main list, so they go.
    std::vector<std::filesystem::path> unreadable;
    for (const auto& entry : std::filesystem::directory_iterator(xml_dir, ec)) {
        if (entry.path().extension() == ".XML" && !IsReadableTrophyFile(entry.path())) {
            unreadable.push_back(entry.path());
        }
    }
    for (const auto& path : unreadable) {
        std::filesystem::remove(path, ec);
    }
    std::filesystem::create_directories(xml_dir, ec);
    if (!doc.save_file(main.native().c_str()) || !doc.save_file(conf.native().c_str())) {
        LOG_ERROR(Loader, "Failed to write the built-in trophy list to {}", xml_dir.string());
        return false;
    }
    LOG_INFO(Loader, "Using the built-in trophy list for {}", np_comm_id);
    return true;
}
