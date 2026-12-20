cmake_minimum_required(VERSION 3.25)
project(gd-arena-fix LANGUAGES C CXX ASM_MASM RC)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "gd-arena-fix requires the Windows x64 MSVC toolchain")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(GD_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/dist")
set(GD_TEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/tests")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/$<0:>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/$<0:>")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/symbols/$<0:>")

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
include(CTest)
include(FetchContent)

set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_LIBWEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libwebp
    URL https://codeload.github.com/webmproject/libwebp/zip/refs/tags/v1.5.0
    URL_HASH SHA256=7def360f5294e416cf05f1e9bfc12da54ecd6498a9df85d1a61f820e881cfd42
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(libwebp)

add_library(minhook STATIC
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde64.c
)
target_compile_options(minhook PRIVATE /W3)

add_library(gd-core OBJECT
    src/platform.cpp
    src/graphics.cpp
    src/notes.cpp
    src/shutters.cpp
    src/timing.cpp
    src/routing.cpp
    src/scene_timing.cpp
    src/animation_shim.asm
    src/inline_shim.asm
)
target_compile_options(gd-core PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/W4;/EHsc>")
# Preserve direct function addresses for the assembly bridges and unwind checks.
target_link_options(gd-core INTERFACE /INCREMENTAL:NO)
target_link_libraries(gd-core PUBLIC minhook webpdemux bcrypt user32 comctl32 gdi32 d3d9 d3d11 dxgi dxguid pdh windowsapp windowscodecs ole32 mfplat mfreadwrite mfuuid)

# spice2x loads the DLL through LoadLibrary; it exports no link-time API.
add_library(gd-arena-fix MODULE src/entry.cpp src/licenses.rc)
set_target_properties(gd-arena-fix PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/modules/$<0:>"
    RUNTIME_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/modules/$<0:>")
target_link_libraries(gd-arena-fix PRIVATE gd-core)
# The resource compiler resolves license paths independently of the build tree.
target_include_directories(gd-arena-fix PRIVATE "${CMAKE_SOURCE_DIR}" "${libwebp_SOURCE_DIR}")
set_property(SOURCE src/licenses.rc PROPERTY OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/LICENSE;${CMAKE_SOURCE_DIR}/third_party/minhook/LICENSE.txt;${libwebp_SOURCE_DIR}/COPYING;${libwebp_SOURCE_DIR}/PATENTS")

add_custom_target(default-ini ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${GD_OUTPUT_DIR}/modules"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_SOURCE_DIR}/gd-arena-fix.ini" "${GD_OUTPUT_DIR}/modules/gd-arena-fix.ini"
    VERBATIM
)
add_library(config-editor-model STATIC src/config_editor/model.cpp)
target_compile_definitions(config-editor-model PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(config-editor-model PRIVATE /W4 /EHsc /utf-8)
target_link_libraries(config-editor-model PUBLIC user32 shell32 advapi32 d3d9)
FetchContent_Declare(webview2
    URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg
    URL_HASH SHA256=ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(webview2)
FetchContent_Declare(nvapi
    URL https://codeload.github.com/NVIDIA/nvapi/zip/51e5aae4bc40c3ccd3fb7d4dfd94256e7bfc496e
    URL_HASH SHA256=7f3b786c35734df2572ef92f1346a5459c180446b32850026e0208a5eefa6cd5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(nvapi)
FetchContent_Declare(purism
    URL https://codeload.github.com/SakuraMotion/PurismCore/zip/1069334965522df5d0b791e97f01e26b19c45456
    URL_HASH SHA256=3ae29b52eabfcdb0c1847e114db6b370281dd0f18a7ed777015c098de12de60c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(PURISM_CORE_ABI v5 CACHE STRING "Cubism ABI for preview")
set(PURISM_CORE_GIT_HASH 1069334965522df5d0b791e97f01e26b19c45456)
FetchContent_MakeAvailable(purism)
set(studio_dir "${CMAKE_CURRENT_BINARY_DIR}/studio")
file(GLOB_RECURSE studio_assets CONFIGURE_DEPENDS src/config_editor/ui/*)
add_custom_command(OUTPUT "${studio_dir}/studio.rc" "${studio_dir}/studio_assets.inc"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/embed_editor.py" "${CMAKE_SOURCE_DIR}" "${studio_dir}" "${webview2_SOURCE_DIR}" "${nvapi_SOURCE_DIR}" "${purism_SOURCE_DIR}" "${libwebp_SOURCE_DIR}"
    DEPENDS "${purism_SOURCE_DIR}/LICENSE" "${libwebp_SOURCE_DIR}/COPYING" "${libwebp_SOURCE_DIR}/PATENTS"
    DEPENDS tools/embed_editor.py ${studio_assets} "${webview2_SOURCE_DIR}/LICENSE.txt" "${webview2_SOURCE_DIR}/NOTICE.txt" "${nvapi_SOURCE_DIR}/License.txt"
    VERBATIM)
add_executable(gd-arena-config WIN32 src/config_editor/editor.cpp src/config_editor/editor.rc "${studio_dir}/studio.rc" "${studio_dir}/studio_assets.inc")
set_target_properties(gd-arena-config PROPERTIES OUTPUT_NAME gd-arena)
target_compile_options(gd-arena-config PRIVATE /W4 /EHsc /utf-8)
target_include_directories(gd-arena-config PRIVATE "${CMAKE_SOURCE_DIR}" "${studio_dir}" "${webview2_SOURCE_DIR}/build/native/include")
target_link_libraries(gd-arena-config PRIVATE config-editor-model comdlg32 shell32 shlwapi ole32 version advapi32
    PurismCore webpdemux windowscodecs windowsapp crypt32 mfplat mfreadwrite mfuuid
    "${webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib")
target_link_options(gd-arena-config PRIVATE /MANIFEST:NO /INCREMENTAL:NO)
target_include_directories(gd-arena-config SYSTEM PRIVATE "${nvapi_SOURCE_DIR}")
target_link_libraries(gd-arena-config PRIVATE "${nvapi_SOURCE_DIR}/amd64/nvapi64.lib")
set_property(TARGET gd-arena-config APPEND PROPERTY LINK_DEPENDS "${CMAKE_SOURCE_DIR}/src/config_editor/editor.manifest")
set_property(SOURCE src/config_editor/editor.rc PROPERTY OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/LICENSE;${CMAKE_SOURCE_DIR}/src/config_editor/editor.manifest;${CMAKE_SOURCE_DIR}/assets/config-editor/guitar-wrench-v2.ico")
add_dependencies(gd-arena-fix default-ini gd-arena-config)

if(BUILD_TESTING)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${GD_TEST_DIR}/$<0:>")
    add_executable(gd-navigation-test tests/navigation_test.cpp)
    target_link_libraries(gd-navigation-test PRIVATE gd-core)
    add_test(NAME keyboard-navigation COMMAND gd-navigation-test)
    add_executable(gd-startup-test tests/startup_test.cpp)
    target_link_libraries(gd-startup-test PRIVATE gd-core)
    add_test(NAME fast-startup COMMAND gd-startup-test)
    add_executable(gd-character-test tests/character_test.cpp)
    target_link_libraries(gd-character-test PRIVATE gd-core)
    add_test(NAME character-models COMMAND gd-character-test)
    add_executable(gd-notes-test tests/notes_test.cpp)
    target_link_libraries(gd-notes-test PRIVATE gd-core)
    add_test(NAME custom-notes COMMAND gd-notes-test)
    add_executable(gd-shutters-test tests/shutters_test.cpp)
    target_link_libraries(gd-shutters-test PRIVATE gd-core)
    add_test(NAME custom-shutters COMMAND gd-shutters-test)
    add_executable(gd-background-test tests/background_test.cpp)
    target_link_libraries(gd-background-test PRIVATE gd-core)
    # Timing depends on the physical GPU and driver. Run manually on an idle desktop.
    add_executable(gd-graphics-benchmark EXCLUDE_FROM_ALL tests/graphics_benchmark.cpp)
    target_link_libraries(gd-graphics-benchmark PRIVATE gd-core)
    add_executable(gd-frame-profile-test tests/frame_profile_test.cpp)
    target_link_libraries(gd-frame-profile-test PRIVATE gd-core)
    add_test(NAME frame-profile COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/frame_profile_test.py"
        "$<TARGET_FILE:gd-frame-profile-test>")
    add_test(NAME backgrounds COMMAND gd-background-test "${CMAKE_SOURCE_DIR}/src/config_editor/ui/textures/result.png")
    configure_file(gd-arena-fix.ini "${GD_TEST_DIR}/gd-arena-fix.ini" COPYONLY)
    add_executable(gd-autoplay-clock-test tests/autoplay_clock_test.cpp)
    add_test(NAME autoplay-clock COMMAND gd-autoplay-clock-test)
    add_executable(gd-autoplay-integration-test tests/autoplay_integration_test.cpp)
    target_link_libraries(gd-autoplay-integration-test PRIVATE gd-core)
    add_test(NAME autoplay-integration COMMAND gd-autoplay-integration-test)

    add_executable(gd-config-editor-test tests/config_editor_test.cpp)
    target_compile_options(gd-config-editor-test PRIVATE /W4 /EHsc /utf-8)
    target_link_libraries(gd-config-editor-test PRIVATE config-editor-model)
    add_test(NAME config-editor COMMAND gd-config-editor-test)

    add_executable(gd-arena-fix-test tests/smoke.cpp tests/inline_fixture.asm tests/note_fixture.asm)
    target_link_libraries(gd-arena-fix-test PRIVATE gd-core)
    target_link_options(gd-arena-fix-test PRIVATE "/MAP:${GD_TEST_DIR}/gd-arena-fix-test.map")

    add_test(NAME config-default COMMAND gd-arena-fix-test --check-config 120 0 0)
    add_test(NAME config-high-refresh COMMAND gd-arena-fix-test --check-config 144 0 0)
    set_tests_properties(config-default PROPERTIES
        ENVIRONMENT "GDMOD_Refresh=;GDMOD_DisableLive2D=;GDMOD_DisableSideCompositing=")
    # The obsolete FPS key must not override the single Refresh setting.
    set_tests_properties(config-high-refresh PROPERTIES
        ENVIRONMENT "GDMOD_Refresh=144;GDMOD_FPS=60;GDMOD_Experimental=0;GDMOD_DisableLive2D=0;GDMOD_DisableSideCompositing=0;GDMOD_NativeRendering=0")
    add_test(NAME config-side-compositing COMMAND gd-arena-fix-test --check-config 144 1 1)
    set_tests_properties(config-side-compositing PROPERTIES
        ENVIRONMENT "GDMOD_Refresh=144;GDMOD_Experimental=0;GDMOD_DisableLive2D=1;GDMOD_DisableSideCompositing=1")
    add_test(NAME output-resolutions COMMAND gd-arena-fix-test --test-output-resolutions)
    set_tests_properties(output-resolutions PROPERTIES
        ENVIRONMENT "GDMOD_Width=;GDMOD_Height=;GDMOD_Refresh=")
    add_test(NAME animation-clock COMMAND gd-arena-fix-test --test-animation-clock)
    add_test(NAME method-lookup COMMAND gd-arena-fix-test --test-method-lookup)
    add_test(NAME timing COMMAND gd-arena-fix-test --test-timing)
    add_test(NAME note-clock COMMAND gd-arena-fix-test --test-note-clock)
    add_test(NAME note-config COMMAND gd-arena-fix-test --test-note-config)
    add_test(NAME note-rendering COMMAND gd-arena-fix-test --test-note-rendering)
    add_test(NAME dm-note-rendering COMMAND gd-arena-fix-test --test-dm-note-rendering)
    add_test(NAME inline-hook COMMAND gd-arena-fix-test --test-inline-hook)
    add_test(NAME hand-sync COMMAND gd-arena-fix-test --test-hand-sync)
    add_test(NAME guitar-sdk-opt-in COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/guitar_sdk.py"
        "$<TARGET_FILE:gd-arena-fix>")
    add_test(NAME game-profiles COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/profile_data.py")

    add_executable(gd-routing-test tests/routing_test.cpp)
    target_link_libraries(gd-routing-test PRIVATE gd-core)
    add_test(NAME output-config COMMAND gd-routing-test --test-parse)
    add_test(NAME output-policy COMMAND gd-routing-test --test-policy)
    add_test(NAME output-resolve COMMAND gd-routing-test --test-resolve)
    add_test(NAME output-input COMMAND gd-routing-test --test-input)
    add_test(NAME per-launch-log COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/launch_log.py"
        "$<TARGET_FILE:gd-routing-test>")
    set_tests_properties(output-config output-policy output-resolve output-input PROPERTIES
        WORKING_DIRECTORY "${GD_TEST_DIR}")
    set_tests_properties(config-default config-high-refresh config-side-compositing output-resolutions animation-clock method-lookup timing note-clock note-config note-rendering dm-note-rendering inline-hook
        PROPERTIES WORKING_DIRECTORY "${GD_TEST_DIR}")
endif()

add_custom_target(dist-zip
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/package.py"
        --dist-dir "${GD_OUTPUT_DIR}"
    DEPENDS gd-arena-fix
    VERBATIM
)
add_custom_target(format
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/format.py"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    VERBATIM
)
add_custom_target(format-check
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/format.py" --check
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    VERBATIM
)
