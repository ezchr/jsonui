if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "JSONUI_BUILD_WEB_PREVIEW requires an Emscripten toolchain")
endif()
set(JSONUI_CONDUIT_SOURCE_DIR "" CACHE PATH "Local Conduit checkout")
if(NOT TARGET conduit::conduit)
    set(CONDUIT_VULKAN OFF CACHE BOOL "" FORCE)
    set(CONDUIT_D3D11 OFF CACHE BOOL "" FORCE)
    set(CONDUIT_D3D12 OFF CACHE BOOL "" FORCE)
    set(CONDUIT_METAL OFF CACHE BOOL "" FORCE)
    set(CONDUIT_WEBGPU OFF CACHE BOOL "" FORCE)
    set(CONDUIT_GLES ON CACHE BOOL "" FORCE)
    set(CONDUIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(CONDUIT_INSTALL OFF CACHE BOOL "" FORCE)
    set(CONDUIT_STREAMLINE OFF CACHE BOOL "" FORCE)
    if(JSONUI_CONDUIT_SOURCE_DIR)
        add_subdirectory("${JSONUI_CONDUIT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/conduit" EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        set(JSONUI_CONDUIT_REF main CACHE STRING "Conduit revision for the preview")
        FetchContent_Declare(conduit
            GIT_REPOSITORY https://github.com/theperlinproject/conduit.git
            GIT_TAG ${JSONUI_CONDUIT_REF})
        FetchContent_MakeAvailable(conduit)
    endif()
endif()
add_executable(jsonui-preview tools/preview/main.cpp backends/conduit/Presenter.cpp)
target_include_directories(jsonui-preview PRIVATE backends/conduit)
target_link_libraries(jsonui-preview PRIVATE jsonui::jsonui conduit::conduit)
target_compile_options(jsonui PRIVATE -fexceptions)
target_compile_options(jsonui-preview PRIVATE -fexceptions)
target_link_options(jsonui-preview PRIVATE
    -fexceptions -sMODULARIZE=1 -sEXPORT_ES6=1 -sALLOW_MEMORY_GROWTH=1
    -sFORCE_FILESYSTEM=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    -sINITIAL_MEMORY=67108864 -sMAXIMUM_MEMORY=1073741824
    "-sEXPORTED_RUNTIME_METHODS=['FS','ccall','HEAPU8']" "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']"
    "--preload-file" "${CMAKE_CURRENT_SOURCE_DIR}/examples/demo@/demo")
set_target_properties(jsonui-preview PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/site")
add_custom_target(jsonui-preview-web
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/preview/web" "${CMAKE_BINARY_DIR}/site"
    VERBATIM)
add_dependencies(jsonui-preview jsonui-preview-web)
