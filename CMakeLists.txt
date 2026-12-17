# -----------------------------------------------------------------------------
# Media Organizer (C++17 port of the Media-Organizer Python scripts)
# Build: cmake -S . -B build          (Visual Studio generator auto-selected)
#        cmake --build build --config Debug
# -----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.21)
project(MediaOrganizer
        VERSION 0.20.0
        DESCRIPTION "Windows media library organizer (Win32 + GDI+ GUI)"
        LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT MSVC)
    message(WARNING "This project targets MSVC/Windows (Win32 + GDI + WinHTTP). "
                    "On other platforms the core/ tree can be ported - see specs/.")
endif()

add_compile_definitions(
    UNICODE _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
    WINVER=0x0A00 _WIN32_WINNT=0x0A00
)

if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive- /EHsc /MP /Zc:__cplusplus)
    # sqlite3.c is a vendored amalgamation - silence third-party warnings.
    add_compile_definitions($<$<COMPILE_LANGUAGE:C>:_CRT_SECURE_NO_WARNINGS>)
endif()

# -----------------------------------------------------------------------------
# Vendored third-party code
# -----------------------------------------------------------------------------
set(SQLITE3_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite3)
set(SQLITE3_SOURCES ${SQLITE3_DIR}/sqlite3.c ${SQLITE3_DIR}/sqlite3.h)

# -----------------------------------------------------------------------------
# Generated on every build: the build date/time the About box prints, and the
# application artwork (assets/app.png) as bytes inside the executable.
#
# A custom target with no OUTPUT, so MSBuild runs the step on *every* build:
# the stamp is this compile's start time, not cmake's configure time, and a
# build where nothing but the PNG changed still produces both a fresh stamp and
# the new picture. The script re-writes app_art.cpp only when the PNG's bytes
# differ, so an unchanged PNG does not cost a recompile.
# -----------------------------------------------------------------------------
set(MO_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
add_custom_target(mo_build_art ALL
    COMMAND ${CMAKE_COMMAND}
            -DOUT_DIR=${MO_GENERATED_DIR}
            -DASSET=${CMAKE_CURRENT_SOURCE_DIR}/assets/app.png
            -DVERSION=${PROJECT_VERSION}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteBuildInfo.cmake
    BYPRODUCTS ${MO_GENERATED_DIR}/mo_build_stamp.h
               ${MO_GENERATED_DIR}/mo_version.h
               ${MO_GENERATED_DIR}/app_art.cpp
    COMMENT "Writing this build's date and re-embedding assets/app.png"
)

# -----------------------------------------------------------------------------
# Core library: configuration, inventory DB, ffprobe, hashing, parsing,
# metadata clients, file operations and the job pipeline. No GUI here so the
# logic stays testable (and portable, see specs/).
# -----------------------------------------------------------------------------
add_library(mo_core STATIC
    src/core/common.cpp
    src/core/BuildInfo.cpp
    src/core/Config.cpp
    src/core/Logger.cpp
    src/core/Database.cpp
    src/core/PathSafety.cpp
    src/core/PathIdentity.cpp
    src/core/TextMatch.cpp
    src/core/Hashing.cpp
    src/core/Ffprobe.cpp
    src/core/NameParse.cpp
    src/core/Http.cpp
    src/core/LlmClient.cpp
    src/core/TvdbClient.cpp
    src/core/TmdbClient.cpp
    src/core/FileOps.cpp
    src/core/Reports.cpp
    src/core/Jobs.cpp
    src/core/Quarantine.cpp
    src/core/StaleRows.cpp
    src/core/PlanActions.cpp
    src/core/PlexCompare.cpp
    src/core/RunTool.cpp
    src/core/SplitFiles.cpp
    src/core/SplitEncode.cpp
    # The two headless halves of the settings UI: what a page's rows are, and how
    # a field's text becomes a Config value. They name no window, so the suite
    # checks the eight pages and their fields directly (tests/test_settings_pages.cpp).
    src/gui/SettingsForm.cpp
    src/gui/SettingsPages.cpp
    ${SQLITE3_SOURCES}
)
target_include_directories(mo_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${MO_GENERATED_DIR}   # mo_build_stamp.h / mo_version.h, regenerated each build
)
# The stamp header is rewritten before core compiles, so BuildInfo.cpp sees this
# build's time, not the last configure's.
add_dependencies(mo_core mo_build_art)
set_source_files_properties(${SQLITE3_SOURCES} PROPERTIES
    LANGUAGE C
    COMPILE_DEFINITIONS "SQLITE_THREADSAFE=1;SQLITE_OMIT_LOAD_EXTENSION;SQLITE_DEFAULT_MEMSTATUS=0"
)
if(MSVC)
    set_source_files_properties(${SQLITE3_SOURCES} PROPERTIES COMPILE_OPTIONS "/wd4018;/wd4244;/wd4267;/wd4334;/wd4100;/wd4189;/wd4701")
endif()
# PathIdentity asks the OS for a mapped drive's share (mpr), a numeric host's
# name (ws2_32) and this machine's DNS suffixes (iphlpapi).
target_link_libraries(mo_core PUBLIC winhttp ole32 shell32 advapi32 ws2_32 iphlpapi mpr)

# -----------------------------------------------------------------------------
# GUI application (Win32 + GDI+). Console-attached CLI mode via --cli.
# -----------------------------------------------------------------------------
option(MO_BUILD_GUI "Build the Win32 + GDI+ application" ON)
if(MO_BUILD_GUI)
add_executable(MediaOrganizer WIN32
    src/main.cpp
    src/gui/Widgets.cpp
    src/gui/MainWindow.cpp
    src/gui/DrivesDialog.cpp
    src/gui/JobRunner.cpp
    src/gui/AppArt.cpp
    src/gui/AppMenu.cpp
    src/gui/AboutDialog.cpp
    src/gui/SettingsDialog.cpp
    src/gui/FolderPick.cpp
    ${MO_GENERATED_DIR}/app_art.cpp   # assets/app.png, re-embedded on every build
)
add_dependencies(MediaOrganizer mo_build_art)
target_link_libraries(MediaOrganizer PRIVATE
    mo_core
    gdiplus user32 gdi32 dwmapi comdlg32 comctl32
)
target_include_directories(MediaOrganizer PRIVATE src)
endif()

# -----------------------------------------------------------------------------
# Tests (CTest). Headless; exercises the core logic, plus the layout arithmetic
# the custom widgets depend on (test_logview.cpp checks what the activity log
# draws without drawing any of it).
# -----------------------------------------------------------------------------
enable_testing()
add_executable(mo_tests
    tests/test_main.cpp
    tests/test_util.cpp
    tests/test_textmatch.cpp
    tests/test_nameparse.cpp
    tests/test_path.cpp
    tests/test_identity.cpp
    tests/test_hash.cpp
    tests/test_db.cpp
    tests/test_fileops.cpp
    tests/test_scoring.cpp
tests/test_ffprobe.cpp
tests/test_plex.cpp
    tests/test_config.cpp
    tests/test_quarantine.cpp
    tests/test_stale_rows.cpp
    tests/test_plan.cpp
    tests/test_tvdb.cpp
    tests/test_logview.cpp
    tests/test_progress.cpp
    tests/test_settings_pages.cpp
    tests/test_grid_scroll.cpp
    tests/test_split_files.cpp
    tests/test_split_encode.cpp
)
target_link_libraries(mo_tests PRIVATE mo_core)
target_include_directories(mo_tests PRIVATE src)
add_test(NAME unit_tests COMMAND mo_tests)

# -----------------------------------------------------------------------------
# Manual network probe: exercises TVDB / TMDB / LLM against the live endpoints.
# Deliberately not registered with CTest - it needs real keys and internet
# access, and it is the regression test for the silent HTTP status failures the
# unit tests cannot see (see docs/tests.md).
# -----------------------------------------------------------------------------
option(MO_BUILD_PROBE "Build the manual live-endpoint network probe" ON)
if(MO_BUILD_PROBE)
    add_executable(mo_probe_network tests/probe_network.cpp)
    target_link_libraries(mo_probe_network PRIVATE mo_core)
    target_include_directories(mo_probe_network PRIVATE src)
endif()
