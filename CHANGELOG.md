# Changelog

## 0.5.0

- Added a 60 FPS option for CUSA04909, in RecompLauncher and in the launcher. It is off by default and only plays offline, because online both games have to run at the same speed. In story cutscenes the characters still move at 30. The PC has to hold 60: when it falls below, the game slows down, so go back to 30 if fights feel slow. The work behind it is by screambl00dyg0re, from the Heaven's Requiem port: https://github.com/screambl00dyg0re/eoh-pc-releases

## 0.4.8

- Fixed sticks and triggers doing nothing on some controllers while the buttons worked. It happened when the usual way of reading the controller failed, mostly with Steam open, because Steam holds the controller for its own layout. The port then read it another way, but only the buttons reached the game.
- Added a play mode setting to RecompLauncher: online when Steam is open, or always offline.
- Corrected where to find the log of the standalone version.

## 0.4.7

- Fixed trophies unlocking without any notification for players using RecompLauncher. The launcher asks the game to hide its own, even while the achievement list isn't public yet, so nobody but the list's maker saw one. The game now shows its own notification until the launcher has the list.

## 0.4.6 (testing)

- Trophies are now reported to RecompLauncher by name (`trophy_1` to `trophy_45`), the way its site expects for this game. With 0.4.5 they would never have unlocked there. Trophies inside the game are unchanged.

## 0.4.5 (testing)

- Fixed character voices cutting out in battles and coming back late, most of all in team attacks. A sound asks for each of its pieces under a number, and the port gave out the same numbers again right away. A sound that had just ended could then take the piece of another one, which stayed silent until its number came up again.
- Fixed sound cutting out or arriving late in battles on Windows. While two of the game's threads waited, or while files loaded, they could keep the processor busy and stop everything else, sound included, for tens of milliseconds. They now give way, and the sound comes first, as on the console.
- Sound effects now start at even intervals and play about 8 ms sooner.
- Fixed a frame being lost every half second on Windows when playing without a controller.
- Trophies now unlock. The game's trophy file is encrypted and the port couldn't read it, so no trophy was ever saved, shown or reported. The port now has its own list of the 46 trophies, in English. Trophies earned before this version were not recorded.
- The standalone launcher's Trophy Viewer now shows the trophies.
- Prepared the achievement list for RecompLauncher. Achievements appear there once the list is added on its site.

## 0.4.3 (testing)

- The standalone launcher now says when the game files are missing, shows where they go and opens that folder. Before, it just closed.
- New standalone installs no longer show a message about old saves that don't exist.
- Added "HOW TO PLAY.txt" to the downloads.
- Added a game language setting to both launchers. The European version has English, French, Spanish and Italian.
- The standalone launcher now also follows the connected controller for the button icons. DualSense, DualShock 4 and DualShock 3 get PlayStation icons, other controllers get Xbox icons. You can still choose them yourself.

## 0.4.2 (testing)

- Fixed the game sometimes closing or staying on "Now Loading" at startup. The game could miss the end of a file that finished loading at the wrong moment, a signal between its threads could get lost, and Windows could overwrite data on its stack. Starting takes a few seconds longer on Windows because of the last fix.
- Shaders are now really saved to disk, so effects you have already seen load ready the next time you play. The launcher's option did nothing before. A changed graphics card or driver starts the saved shaders over.
- Added Xbox button icons for the game's menus, prompts and battles. RecompLauncher follows the connected controller, and both launchers have a setting to choose.
- Each sound stream now keeps a short reserve and follows the sound device's clock, so small delays no longer cut sound effects. The log shows when a stream still runs out of sound.

## 0.4.1 (testing)

- CUSA02631 and CUSA03027 are accepted in Easy Setup and in `game_data/`. They are for testing: nobody has tried them yet, so the European version (CUSA04909) is recommended for now.

## 0.4.0

- Fixed numpad, Enter and symbol keys not working after being rebound in the launcher. Saved bindings are converted automatically.
- Fixed the default keyboard binding for Options/Start.
- Added mouse button and mouse wheel rebinding to the launcher.
- Added keyboard and mouse bindings to the RecompLauncher settings.
- Reworked Steam multiplayer: invites, room joining and data sync between players, by kourosh0503 (Huboui/JoJo-EoH-pc-port pull request 4). Both players need this version. A full match still needs testing.
- A join now ends with an error after 20 seconds when the host doesn't answer, and a slot opens again when a player leaves.

## 0.3.1

- Added portable Linux packaging and fixed Linux compilation of Steamworks and HTTP integration.
- Made the HTTP header comparison portable on Windows as well.
- Linux gameplay still requires hardware verification.

## 0.3.0

- Added Recomp Achievements integration for native trophies, including existing unlocks and save-load reporting.
- Added gamepad button layouts, stick swapping and inversion in the standalone and RecompLauncher settings.
- Added a Linux build and portable packaging workflow.
- RecompLauncher uses its managed data folder for saves, settings, logs and caches. Existing standalone installations retain their usual data location.
- Added Easy Setup and graphics settings for RecompLauncher, with direct game startup.
