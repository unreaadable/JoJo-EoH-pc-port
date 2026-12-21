cmake_minimum_required(VERSION 3.16)
project(rl_achievements C)

# RetroAchievements (casual) inside the game, next to Recomp Achievements. Off unless you turn it on.
option(RL_ACH_RETROACHIEVEMENTS "Build the RetroAchievements part (rl_retroachievements.h)" OFF)

set(RC third_party/rcheevos/src)
file(GLOB RC_SRC ${RC}/runtime/*.c ${RC}/util/*.c)

add_library(rl_achievements STATIC src/rl_achievements.c src/rl_ra.c src/rl_ra_http.c third_party/cjson/cJSON.c ${RC_SRC})
target_include_directories(rl_achievements
  PUBLIC include
  PRIVATE third_party/rcheevos/include third_party/rcheevos/src third_party/cjson)
target_compile_definitions(rl_achievements PRIVATE RC_DISABLE_LUA)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(rl_achievements PUBLIC Threads::Threads m)
endif()

if(RL_ACH_RETROACHIEVEMENTS)
  file(GLOB RC_CLIENT_SRC ${RC}/client/*.c ${RC}/api/*.c)
  target_sources(rl_achievements PRIVATE ${RC_CLIENT_SRC}
    ${RC}/hash/rc_hash.c ${RC}/hash/rc_hash_rom.c ${RC}/hash/rc_hash_disc.c ${RC}/hash/rc_cdreader.c)
  # Hashing for ROMs and discs; no 3DS decryption or zipped-file hashing.
  target_compile_definitions(rl_achievements PRIVATE RL_ACH_WITH_RA RC_CLIENT_SUPPORTS_HASH RC_HASH_NO_ENCRYPTED RC_HASH_NO_ZIP)
  if(WIN32)
    target_link_libraries(rl_achievements PUBLIC winhttp)
    if(MINGW)
      # rcheevos uses clock_gettime when MinGW's headers offer it; it lives in winpthread.
      target_link_libraries(rl_achievements PUBLIC pthread)
    endif()
  else()
    target_link_libraries(rl_achievements PUBLIC ${CMAKE_DL_LIBS})
  endif()
endif()

# What a game's build needs: the library, its two headers and the license.
install(TARGETS rl_achievements ARCHIVE DESTINATION lib)
install(FILES include/rl_achievements.h include/rl_retroachievements.h DESTINATION include)
install(FILES ../LICENSE ../README.md DESTINATION .)

