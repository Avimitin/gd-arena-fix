cmake_minimum_required(VERSION 3.25)
project(gd-arena-fix LANGUAGES C CXX ASM_MASM RC)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "gd-arena-fix requires the Windows x64 MSVC toolchain")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(GD_OUTPUT_DIR "${CMAKE_SOURCE_DIR}/dist" CACHE PATH "DLL, INI and test output directory")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/$<0:>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/$<0:>")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${GD_OUTPUT_DIR}/$<0:>")

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
include(CTest)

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
    src/timing.cpp
    src/routing_config.cpp
    src/routing_bootstrap.cpp
    src/routing_monitor.cpp
    src/routing_input.cpp
    src/routing_present.cpp
    src/routing_exclusive.cpp
    src/timers.cpp
    src/scene_timing.cpp
    src/result_timing.cpp
    src/effect_timing.cpp
    src/song_timing.cpp
    src/service_timing.cpp
    src/system_timing.cpp
    src/tutorial_timing.cpp
    src/drum_tutorial_timing.cpp
    src/summary_timing.cpp
    src/minigame_timing.cpp
    src/arena_timing.cpp
    src/options_timing.cpp
    src/inline_hook.cpp
    src/note_diagnostics.cpp
    src/selection_diagnostics.cpp
    src/animations.cpp
    src/animation_shim.asm
    src/inline_shim.asm
)
target_compile_options(gd-core PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/W4;/EHsc>")
# Preserve direct function addresses for the assembly bridges and unwind checks.
target_link_options(gd-core INTERFACE /INCREMENTAL:NO)
target_link_libraries(gd-core PUBLIC minhook bcrypt user32 d3d9)

# spice2x loads the DLL through LoadLibrary; it exports no link-time API.
add_library(gd-arena-fix MODULE src/entry.cpp src/licenses.rc)
target_link_libraries(gd-arena-fix PRIVATE gd-core)
# The resource compiler resolves license paths independently of the build tree.
target_include_directories(gd-arena-fix PRIVATE "${CMAKE_SOURCE_DIR}")
set_property(SOURCE src/licenses.rc PROPERTY OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/LICENSE;${CMAKE_SOURCE_DIR}/third_party/minhook/LICENSE.txt")

add_custom_target(default-ini ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${GD_OUTPUT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_SOURCE_DIR}/gd-arena-fix.ini" "${GD_OUTPUT_DIR}/gd-arena-fix.ini"
    VERBATIM
)
add_library(config-editor-model STATIC src/config_editor/model.cpp)
target_compile_definitions(config-editor-model PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_compile_options(config-editor-model PRIVATE /W4 /EHsc /utf-8)
target_link_libraries(config-editor-model PUBLIC user32)
add_executable(gd-arena-config WIN32 src/config_editor/editor.cpp src/config_editor/editor.rc)
target_compile_options(gd-arena-config PRIVATE /W4 /EHsc /utf-8)
target_include_directories(gd-arena-config PRIVATE "${CMAKE_SOURCE_DIR}")
target_link_libraries(gd-arena-config PRIVATE config-editor-model comctl32 comdlg32 shell32 gdi32 gdiplus)
target_link_options(gd-arena-config PRIVATE /MANIFEST:NO)
set_property(TARGET gd-arena-config APPEND PROPERTY LINK_DEPENDS "${CMAKE_SOURCE_DIR}/src/config_editor/editor.manifest")
set_property(SOURCE src/config_editor/editor.rc PROPERTY OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/LICENSE;${CMAKE_SOURCE_DIR}/src/config_editor/editor.manifest;${CMAKE_SOURCE_DIR}/assets/config-editor/guitar-wrench-v2.ico")
add_dependencies(gd-arena-fix default-ini gd-arena-config)

if(BUILD_TESTING)
    add_executable(gd-config-editor-test tests/config_editor_test.cpp)
    target_compile_options(gd-config-editor-test PRIVATE /W4 /EHsc /utf-8)
    target_link_libraries(gd-config-editor-test PRIVATE config-editor-model)
    add_test(NAME config-editor COMMAND gd-config-editor-test)

    add_executable(gd-arena-fix-test tests/smoke.cpp tests/inline_fixture.asm tests/note_fixture.asm)
    target_link_libraries(gd-arena-fix-test PRIVATE gd-core)
    target_link_options(gd-arena-fix-test PRIVATE "/MAP:${GD_OUTPUT_DIR}/gd-arena-fix-test.map")
    add_dependencies(gd-arena-fix-test default-ini)

    # The packaged INI ships the game's own rendering values: 60 Hz with the
    # legacy side disables off. 144 Hz custom settings stay covered by the two
    # env-override tests below (both set GDMOD_Refresh=144).
    add_test(NAME config-default COMMAND gd-arena-fix-test --check-config 60 0 0)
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
    add_test(NAME game-profiles COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/profile_data.py")

    add_executable(gd-routing-test tests/routing_test.cpp)
    target_link_libraries(gd-routing-test PRIVATE gd-core)
    add_dependencies(gd-routing-test default-ini)
    add_test(NAME output-config COMMAND gd-routing-test --test-parse)
    add_test(NAME output-policy COMMAND gd-routing-test --test-policy)
    add_test(NAME output-resolve COMMAND gd-routing-test --test-resolve)
    add_test(NAME output-input COMMAND gd-routing-test --test-input)
    set_tests_properties(output-config output-policy output-resolve output-input PROPERTIES
        WORKING_DIRECTORY "${GD_OUTPUT_DIR}")
    set_tests_properties(config-default config-high-refresh config-side-compositing output-resolutions animation-clock method-lookup timing note-clock note-config note-rendering dm-note-rendering inline-hook
        PROPERTIES WORKING_DIRECTORY "${GD_OUTPUT_DIR}")
endif()

add_custom_target(dist-zip
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/package.py"
        --dist-dir "${GD_OUTPUT_DIR}" --output-dir "${CMAKE_SOURCE_DIR}/artifacts"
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
