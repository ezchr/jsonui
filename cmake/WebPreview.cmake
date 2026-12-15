if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "JSONUI_BUILD_WEB_PREVIEW requires an Emscripten toolchain")
endif()
add_executable(jsonui-preview tools/preview/main.cpp tools/preview/Document.cpp)
target_link_libraries(jsonui-preview PRIVATE jsonui::jsonui)
target_compile_options(jsonui PRIVATE -fexceptions)
target_compile_options(jsonui-preview PRIVATE -fexceptions)
target_link_options(jsonui-preview PRIVATE
    -fexceptions -sMODULARIZE=1 -sEXPORT_ES6=1 -sALLOW_MEMORY_GROWTH=1
    -sFORCE_FILESYSTEM=1
    -sINITIAL_MEMORY=67108864 -sMAXIMUM_MEMORY=1073741824
    -sSTACK_SIZE=8388608 -sSTACK_OVERFLOW_CHECK=2
    # Emscripten >= 4.0.7 no longer exports heap views by default. The JS
    # CPU renderer reads its RGBA framebuffer through HEAPU8 after each render.
    "-sEXPORTED_RUNTIME_METHODS=['FS','ccall','stringToUTF8','HEAPU8']" "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']"
    "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/examples/demo@/demo")
target_compile_definitions(jsonui PRIVATE JSONUI_WEB_FONT_DIR="/fonts")
set_target_properties(jsonui-preview PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/site")
# Refresh web sources even if only JS/CSS changed and the executable does not relink.
add_custom_target(jsonui-preview-web-assets
    COMMAND ${CMAKE_COMMAND} -E rm -f "${CMAKE_BINARY_DIR}/site/vanilla-ui.zip" "${CMAKE_BINARY_DIR}/site/preview-config.js"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/preview/web" "${CMAKE_BINARY_DIR}/site"
    VERBATIM)
add_dependencies(jsonui-preview jsonui-preview-web-assets)
