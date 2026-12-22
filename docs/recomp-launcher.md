# RecompLauncher and Recomp Achievements

Select the decrypted CUSA04909 folder containing `eboot.bin` and `sce_sys/param.sfo` in Easy Setup. The European version (CUSA04909) is recommended for now. CUSA02631 and CUSA03027 are accepted for testing. The game starts directly and stores its settings, saves and controller layout under the launcher's managed data directory. The standalone launcher also exposes the gamepad layout under Controls.

Windows uses SDL, XInput and the existing Windows fallbacks. Linux uses SDL gamepads. Button assignments, stick swapping and axis inversion are available in the launcher's Controls settings and in `pad_bindings.json`. Each button entry names the physical button sent to the corresponding game action. The layout also applies to keyboard-generated controller buttons. The `icons` entry in the same file picks the button icons shown in the game: `Auto` follows the connected controller, `PlayStation` and `Xbox` always use that set. The Xbox icons are drawn by `scripts/make-xbox-icons.py` and are placed over the game's own when it loads them; the game files are not changed.

Keyboard and mouse keys are set under Keyboard & Mouse in the launcher's Controls settings, up to three per action, and stored in `keyboard_bindings.json`. Keys are saved by their position, so they stay in place on any keyboard layout. Only the actions in that file replace the defaults from `input_config/default.ini`; controller bindings are not affected. Changes apply the next time the game starts. If the gamepad layout is also changed, it is applied after the keyboard keys.

The runtime reads trophy names and descriptions from the player's own game data and reports native unlocks through the Recomp Achievements SDK. Previously unlocked trophies are sent as earlier unlocks. Platinum is omitted so completing the list can count as Mastered. Bronze, silver and gold are assigned 5, 10 and 25 points. Applied memory patches mark subsequent unlocks as Casual. Save mounts are reported to the SDK. Native trophy notifications are suppressed when the launcher requests its own notifications.

The integration needs a RecompLauncher session to report achievements. The SDK also supports local diagnostics with `RL_ACH_TEST=1` and an optional `RL_ACH_TEST_LOG` path. A catalog entry and any list curation still require review by the RecompLauncher team. No leaderboard or presence is advertised because the emulator does not have a reliable game-specific source for those values.

PKG archives are not supported as setup inputs. Select an already decrypted game folder. The release contains no game data or user credentials. Steam is required for the existing online features. Multiplayer and Linux gameplay require hardware verification.

The Recomp Achievements SDK is included at `third_party/recomp-achievements` from upstream commit `3b95f14d195a56e24cc12608d52b408398bd561a`. Its license and the cJSON and rcheevos notices are in `LICENSES/`. The SDK is used under its GPL option.

The Linux workflow builds on Ubuntu 24.04 and packages the same portable directory as a tarball and an AppImage. A working Vulkan 1.3 driver and glibc 2.39 or newer are required for those builds. Linux builds need the Steamworks headers and `libsteam_api.so` in `third_party/steamworks/`. The workflow obtains these from the pinned Valve Source SDK revision listed in the workflow.
