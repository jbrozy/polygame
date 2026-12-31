# The browser version of the game. web/release.sh does all of this:
#   emcmake cmake -S . -B build-web -DPOLYGAME_BUILD_TESTS=OFF -DPOLYGAME_WEB_ASSETS=DIR
#   cmake --build build-web        -> build-web/index.html, .js, .wasm, .data
set(POLYGAME_WEB_ASSETS ${CMAKE_SOURCE_DIR}/assets CACHE PATH "What goes into the browser version as /assets")

target_sources(polygame PRIVATE src/platform/web.c)
set_target_properties(polygame PROPERTIES OUTPUT_NAME index SUFFIX .html
    LINK_DEPENDS "${CMAKE_SOURCE_DIR}/web/shell.html")
target_link_options(polygame PRIVATE
    --shell-file ${CMAKE_SOURCE_DIR}/web/shell.html
    --preload-file ${POLYGAME_WEB_ASSETS}@/assets
    -lidbfs.js
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=256MB
    -sSTACK_SIZE=4MB
    -sFORCE_FILESYSTEM=1
    -sENVIRONMENT=web)
