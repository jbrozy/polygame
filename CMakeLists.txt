cmake_minimum_required(VERSION 3.20)
project(polygame C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(EMSCRIPTEN)
    set(CMAKE_C_EXTENSIONS ON)    # JavaScript inside C (Raylib, src/net/net_websocket.c)
else()
    set(CMAKE_C_EXTENSIONS OFF)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(POLYGAME_BUILD_GAME  "Build the windowed game (downloads Raylib)" ON)
option(POLYGAME_BUILD_TESTS "Build the determinism tests" ON)
option(POLYGAME_BUILD_SERVER "Build the dedicated server and its command line client (server/)" OFF)

if(MSVC)
    set(POLYGAME_WARNINGS /W4 /permissive-)
else()
    set(POLYGAME_WARNINGS -Wall -Wextra -Wshadow -Wpedantic)
endif()

# --- Core: simulation, replays, game loop. No Raylib, no floats in the sim. ---
add_library(polygame_core STATIC
    src/core/fixed.c
    src/core/rng.c
    src/sim/sim.c
    src/sim/sim_spells.c
    src/sim/sim_mobs.c
    src/sim/sim_bosses.c
    src/sim/boss_moves.c
    src/sim/hazards.c
    src/sim/sim_sites.c
    src/sim/mobs.c
    src/sim/spells.c
    src/sim/stats.c
    src/sim/age.c
    src/sim/items.c
    src/sim/relics.c
    src/sim/materials.c
    src/sim/armor.c
    src/sim/accessories.c
    src/sim/crafting.c
    src/sim/sim_accessories.c
    src/sim/runes.c
    src/sim/character.c
    src/sim/spellcraft.c
    src/sim/aethran.c
    src/sim/altar.c
    src/sim/sim_craft.c
    src/sim/spell_pages.c
    src/sim/ladder.c
    src/sim/scars.c
    src/sim/elites.c
    src/sim/dread.c
    src/sim/camp_npc.c
    src/sim/village.c
    src/sim/economy.c
    src/sim/puzzle.c
    src/sim/sim_puzzles.c
    src/sim/quest_book.c
    src/sim/sim_quests.c
    src/sim/party.c
    src/world/world.c
    src/world/highlands.c
    src/world/rivers.c
    src/world/cascade.c
    src/world/sites.c
    src/world/village_plan.c
    src/world/settlements.c
    src/world/plots.c
    src/world/buildings.c
    src/world/building_parts.c
    src/world/houses.c
    src/world/castle.c
    src/world/bridges.c
    src/world/bridge_build.c
    src/world/dungeon.c
    src/world/scar.c
    src/replay/replay.c
    src/game/game.c
    src/game/quest_file.c
)
target_include_directories(polygame_core PUBLIC src)
target_compile_options(polygame_core PRIVATE ${POLYGAME_WARNINGS})

# Playing over a server: shared by the game, the server and its tools.
if(POLYGAME_BUILD_GAME OR POLYGAME_BUILD_SERVER)
    add_library(polygame_net STATIC
        src/net/net_protocol.c
        src/net/net_client.c
        src/net/sim_fingerprint.c
    )
    target_link_libraries(polygame_net PUBLIC polygame_core)
    target_compile_options(polygame_net PRIVATE ${POLYGAME_WARNINGS})
    if(WIN32)
        target_link_libraries(polygame_net PUBLIC ws2_32)
    elseif(EMSCRIPTEN)
        target_sources(polygame_net PRIVATE src/net/net_websocket.c)
    endif()

    # GCC and Clang: signed overflow wraps as it does with MSVC, so players on
    # Windows and a server on Linux play the same game.
    if(NOT MSVC)
        target_compile_options(polygame_core PRIVATE -fwrapv)
    endif()
endif()

# --- Game executable ---
if(POLYGAME_BUILD_GAME)
    include(FetchContent)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES    OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(raylib
        GIT_REPOSITORY https://github.com/raysan5/raylib.git
        GIT_TAG        6.2
        GIT_SHALLOW    TRUE
    )
    if(EMSCRIPTEN)
        set(PLATFORM Web CACHE STRING "" FORCE)
        set(OPENGL_VERSION "ES 3.0" CACHE STRING "" FORCE)
    endif()
    FetchContent_MakeAvailable(raylib)

    if(EMSCRIPTEN)
        set(POLYGAME_JOBS src/platform/jobs_inline.c)
    else()
        set(POLYGAME_JOBS src/platform/jobs.c)
    endif()

    add_executable(polygame
        src/main.c
        src/platform/platform_input.c
        src/platform/legacy_book.c
        src/render/render.c
        src/ui/ui.c
        src/ui/altar_ui.c
        src/ui/grimoire.c
        src/ui/quest_ui.c
        src/ui/spell_offer.c
        src/ui/popup.c
        src/ui/hud_notices.c
        src/render/puzzle_render.c
        src/ui/npc_ui.c
        src/ui/craft_ui.c
        src/ui/village_ui.c
        src/ui/spell_preview.c
        src/render/altar_render.c
        src/render/npc_render.c
        src/render/workbench.c
        src/render/villager_render.c
        src/render/villager_props.c
        src/render/body_pose.c
        src/render/figure_render.c
        src/render/person_render.c
        src/render/person_look.c
        src/render/figure_paint.c
        src/render/ground_bank.c src/render/fine_props.c
        src/ui/ui_art.c
        src/ui/menu.c
        src/ui/coop_ui.c
        src/game/coop.c
        src/platform/settings.c
        ${POLYGAME_JOBS}
        src/render/sky.c
        src/render/daylight.c
        src/render/shader.c
        src/render/mage_render.c
        src/render/mage_gear.c
        src/render/intro.c
        src/render/intro_fx.c
        src/render/tome.c
        src/render/vfx.c
        src/render/boss_fx.c
        src/render/spell_fx.c
        src/render/hazard_render.c
        src/render/feel.c
        src/render/explore_map.c
        src/render/mob_render.c
        src/render/dread_render.c
        src/render/ladder_render.c
        src/render/scar_render.c
        src/render/elite_render.c
        src/render/snake_pose.c
        src/render/world_render.c
        src/render/voxel.c
        src/render/cascade_render.c
        src/render/decor.c
        src/render/far_render.c
        src/render/decor_pieces.c
        src/render/glades.c
        src/render/site_render.c
        src/render/building_render.c
        src/render/block_mesh.c
        src/render/dungeon_render.c
        src/render/mesh_build.c
        src/render/stream_bench.c
        src/render/view_bench.c
        src/render/frame_clock.c
        src/render/cull.c
        src/render/static_mesh.c
        src/render/postfx.c
        src/audio/audio.c
        src/audio/mage_voice.c
    )
    find_package(Threads REQUIRED)
    target_link_libraries(polygame PRIVATE polygame_core polygame_net raylib Threads::Threads)
    target_compile_options(polygame PRIVATE ${POLYGAME_WARNINGS})
    if(NOT MSVC)
        target_link_libraries(polygame PRIVATE m)
    endif()

    if(EMSCRIPTEN)
        include(web/web.cmake)
        return()   # the previews and the asset copy below are for the desktop
    endif()

    # Checks the altar panel (spell circle) without playing: tools/altar_preview.c
    add_executable(altar_preview tools/altar_preview.c src/ui/ui.c src/ui/ui_art.c src/ui/altar_ui.c src/ui/spell_preview.c)
    target_link_libraries(altar_preview PRIVATE polygame_core raylib)
    target_include_directories(altar_preview PRIVATE src)
    if(NOT MSVC)
        target_link_libraries(altar_preview PRIVATE m)
    endif()

    # Checks villages and towns without playing: tools/settlement_preview.c
    add_executable(settlement_preview tools/settlement_preview.c src/render/world_render.c src/render/daylight.c src/render/cascade_render.c
        src/render/decor.c src/render/far_render.c src/render/decor_pieces.c src/render/glades.c src/render/site_render.c src/render/building_render.c src/render/block_mesh.c
        src/render/dungeon_render.c src/render/mesh_build.c src/render/voxel.c src/render/ground_bank.c src/render/fine_props.c src/render/cull.c src/render/static_mesh.c src/render/vfx.c src/render/spell_fx.c src/render/boss_fx.c src/render/scar_render.c src/render/shader.c ${POLYGAME_JOBS})
    target_link_libraries(settlement_preview PRIVATE polygame_core raylib Threads::Threads)
    target_include_directories(settlement_preview PRIVATE src)
    if(NOT MSVC)
        target_link_libraries(settlement_preview PRIVATE m)
    endif()

    # Pictures of the bridges of a seed: tools/bridge_preview.c
    add_executable(bridge_preview tools/bridge_preview.c src/render/world_render.c src/render/daylight.c src/render/cascade_render.c
        src/render/decor.c src/render/far_render.c src/render/decor_pieces.c src/render/glades.c src/render/site_render.c src/render/building_render.c src/render/block_mesh.c
        src/render/dungeon_render.c src/render/mesh_build.c src/render/voxel.c src/render/ground_bank.c src/render/fine_props.c src/render/cull.c src/render/static_mesh.c src/render/vfx.c src/render/spell_fx.c src/render/boss_fx.c src/render/scar_render.c src/render/shader.c ${POLYGAME_JOBS})
    target_link_libraries(bridge_preview PRIVATE polygame_core raylib Threads::Threads)
    target_include_directories(bridge_preview PRIVATE src)
    if(NOT MSVC)
        target_link_libraries(bridge_preview PRIVATE m)
    endif()

    # Draws one building alone: tools/building_preview.c
    add_executable(building_preview tools/building_preview.c src/render/block_mesh.c)
    target_link_libraries(building_preview PRIVATE polygame_core raylib)
    target_include_directories(building_preview PRIVATE src)
    if(NOT MSVC)
        target_link_libraries(building_preview PRIVATE m)
    endif()

    # The mage in every set, relic, rarity and accessory: tools/outfit_preview.c
    add_executable(outfit_preview tools/outfit_preview.c src/render/body_pose.c src/render/mage_render.c src/render/mage_gear.c src/render/voxel.c src/render/fine_props.c src/render/static_mesh.c src/render/cull.c ${POLYGAME_JOBS})
    target_link_libraries(outfit_preview PRIVATE polygame_core raylib Threads::Threads)
    target_include_directories(outfit_preview PRIVATE src)
    if(NOT MSVC)
        target_link_libraries(outfit_preview PRIVATE m)
    endif()

    # Villagers and settlers, their clothes and their clips: tools/people_preview.c
    add_executable(people_preview tools/people_preview.c src/render/person_render.c src/render/person_look.c src/render/body_pose.c src/render/figure_render.c src/render/figure_paint.c src/render/voxel.c src/render/fine_props.c src/render/static_mesh.c src/render/cull.c src/render/shader.c ${POLYGAME_JOBS})
    target_link_libraries(people_preview PRIVATE polygame_core raylib Threads::Threads)
    target_include_directories(people_preview PRIVATE src)
    if(NOT MSVC)
        target_link_libraries(people_preview PRIVATE m)
    endif()

    # Models are loaded from <exe dir>/assets, so copy them there on every build.
    if(EXISTS ${CMAKE_SOURCE_DIR}/assets)
        add_custom_command(TARGET polygame POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:polygame>/assets
            COMMENT "Copying assets next to the executable")
        # The quest file is edited far more often than the code, and the step
        # above only runs when the game is linked again.
        add_custom_target(polygame_quests ALL
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    ${CMAKE_SOURCE_DIR}/assets/quests $<TARGET_FILE_DIR:polygame>/assets/quests
            COMMENT "Copying the quest file next to the executable")
        add_dependencies(polygame_quests polygame)
    endif()
endif()

# --- Tests ---
if(POLYGAME_BUILD_TESTS)
    enable_testing()
    add_executable(polygame_tests tests/test_main.c)
    target_link_libraries(polygame_tests PRIVATE polygame_core)
    if(NOT MSVC)
        target_link_libraries(polygame_tests PRIVATE m)
    endif()
    add_test(NAME determinism COMMAND polygame_tests)

    add_executable(polygame_quest_tests tests/test_quests.c)
    target_link_libraries(polygame_quest_tests PRIVATE polygame_core)
    target_compile_definitions(polygame_quest_tests PRIVATE PG_QUEST_FILE="${CMAKE_SOURCE_DIR}/assets/quests/quests.txt")
    if(NOT MSVC)
        target_link_libraries(polygame_quest_tests PRIVATE m)
    endif()
    add_test(NAME quests COMMAND polygame_quest_tests)

    add_executable(polygame_party_tests tests/test_party.c)
    target_link_libraries(polygame_party_tests PRIVATE polygame_core)
    if(NOT MSVC)
        target_link_libraries(polygame_party_tests PRIVATE m)
    endif()
    add_test(NAME party COMMAND polygame_party_tests)

    add_executable(polygame_crafting_tests tests/test_crafting.c)
    target_link_libraries(polygame_crafting_tests PRIVATE polygame_core)
    if(NOT MSVC)
        target_link_libraries(polygame_crafting_tests PRIVATE m)
    endif()
    add_test(NAME crafting COMMAND polygame_crafting_tests)

    add_executable(polygame_dread_tests tests/test_dread.c)
    target_link_libraries(polygame_dread_tests PRIVATE polygame_core)
    if(NOT MSVC)
        target_link_libraries(polygame_dread_tests PRIVATE m)
    endif()
    add_test(NAME dread COMMAND polygame_dread_tests)

    add_executable(polygame_boss_tests tests/test_bosses.c)
    target_link_libraries(polygame_boss_tests PRIVATE polygame_core)
    if(NOT MSVC)
        target_link_libraries(polygame_boss_tests PRIVATE m)
    endif()
    add_test(NAME bosses COMMAND polygame_boss_tests)
endif()

# --- Dedicated server (server/README.md) ---
if(POLYGAME_BUILD_SERVER)
    add_subdirectory(server)
endif()
