# The dedicated server (Linux) and its command line client (Linux, Windows).
# Built from the top level:
#   cmake -S . -B build-server -DPOLYGAME_BUILD_GAME=OFF -DPOLYGAME_BUILD_SERVER=ON -DCMAKE_BUILD_TYPE=Release

add_executable(polygame_net_cli tools/net_cli.c common/find_quests.c)
target_link_libraries(polygame_net_cli PRIVATE polygame_net)
target_compile_options(polygame_net_cli PRIVATE ${POLYGAME_WARNINGS})

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_library(polygame_server_lib STATIC
        src/server.c
        src/lobby.c
        src/board.c
        src/verify.c
        src/sha256.c
        src/websocket.c
    )
    target_include_directories(polygame_server_lib PUBLIC src)
    target_link_libraries(polygame_server_lib PUBLIC polygame_net)
    target_compile_options(polygame_server_lib PRIVATE ${POLYGAME_WARNINGS})

    add_executable(polygame_server src/main.c common/find_quests.c)
    target_link_libraries(polygame_server PRIVATE polygame_server_lib)
    target_compile_options(polygame_server PRIVATE ${POLYGAME_WARNINGS})

    include(GNUInstallDirs)
    install(TARGETS polygame_server polygame_net_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES ${CMAKE_SOURCE_DIR}/assets/quests/quests.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/polygame)

    if(POLYGAME_BUILD_TESTS)
        add_executable(polygame_server_tests tests/test_server.c)
        target_link_libraries(polygame_server_tests PRIVATE polygame_server_lib)
        target_compile_options(polygame_server_tests PRIVATE ${POLYGAME_WARNINGS})
        add_test(NAME server COMMAND polygame_server_tests)

        # The game's network code against this server, without a window.
        find_package(Threads REQUIRED)
        add_executable(polygame_coop_tests tests/test_coop.c ${CMAKE_SOURCE_DIR}/src/game/coop.c)
        target_link_libraries(polygame_coop_tests PRIVATE polygame_server_lib Threads::Threads)
        target_compile_options(polygame_coop_tests PRIVATE ${POLYGAME_WARNINGS})
        add_test(NAME coop COMMAND polygame_coop_tests)
    endif()
endif()
