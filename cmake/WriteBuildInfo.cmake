# cmake/WriteBuildInfo.cmake
#
# Runs as a build step (the `mo_build_art` target in CMakeLists.txt), not at
# configure time. It writes two generated files into the build tree:
#
#   mo_build_stamp.h  the date and time this compile started
#   app_art.cpp       assets/app.png as a byte array the About box draws
#
# The stamp is rewritten on **every** build, so the About box shows when the exe
# was compiled even if the only thing that changed was the artwork - and since
# app_art.cpp is re-written only when the PNG's bytes differ, an unchanged PNG
# costs nothing.
#
# Invoke: cmake -DOUT_DIR=<build>/generated -DASSET=<src>/assets/app.png
#             -DVERSION=<project version> -P cmake/WriteBuildInfo.cmake

if(NOT DEFINED OUT_DIR OR NOT DEFINED ASSET)
    message(FATAL_ERROR "WriteBuildInfo.cmake needs -DOUT_DIR and -DASSET")
endif()

file(MAKE_DIRECTORY "${OUT_DIR}")

# ---- the stamp: this build's start time, local, to the second ----------------
# No UTC keyword on purpose: string(TIMESTAMP) reads the local clock without it,
# and a build time printed in UTC is a minute nobody can line up with their own
# watch. LOCALTIME is not a keyword - asking for it is an error.
#
# Printed in 12-hour form with seconds, so two builds minutes apart - or one either
# side of the minute turning - are told apart. string(TIMESTAMP) has no %p (an
# unknown specifier comes back as literal text rather than an error), so AM/PM is
# decided from the 24-hour hour; %I gives the 12-hour hour, whose leading zero is
# dropped so the line reads "11:34:16 PM" and not "011:34:16 PM" / "09:05:00 AM".
string(TIMESTAMP MO_DATE "%Y-%m-%d")
string(TIMESTAMP MO_HOUR24 "%H")
string(TIMESTAMP MO_HOUR12 "%I")
string(TIMESTAMP MO_MINSEC "%M:%S")
string(REGEX REPLACE "^0" "" MO_HOUR12 "${MO_HOUR12}")
if (MO_HOUR24 MATCHES "^(1[2-9]|2[0-3])$")
    set(MO_AMPM "PM")
else()
    set(MO_AMPM "AM")
endif()
set(MO_STAMP "${MO_DATE} ${MO_HOUR12}:${MO_MINSEC} ${MO_AMPM}")
file(WRITE "${OUT_DIR}/mo_build_stamp.h"
"#pragma once
// Generated on every build by cmake/WriteBuildInfo.cmake - do not edit, and do
// not commit. It is rewritten each time the project compiles, which is what makes
// the About box's build line say when *this* exe was built (see src/core/BuildInfo.cpp).
#define MO_BUILD_DATETIME L\"${MO_STAMP}\"
")

# ---- the version: from the project() line, so one place names it -----------
file(WRITE "${OUT_DIR}/mo_version.h"
"#pragma once
// Generated at configure time from the project() VERSION in CMakeLists.txt.
#define MO_VERSION_STRING L\"${VERSION}\"
")

# ---- the artwork: assets/app.png as bytes, embedded in the exe -------------
if(NOT EXISTS "${ASSET}")
    message(FATAL_ERROR "artwork asset not found: ${ASSET} (run assets\\make_app_png.ps1)")
endif()

# The bytes, sixteen to a line. The whole file on one line (which is what a single
# REGEX REPLACE gives) is 50 KB of source in one line, and MSVC compiles that to an
# empty object - the link then reports the array as an unresolved external with
# nothing to say about why. Short lines, and the byte count is printed next to the
# array so a mismatch is visible in the generated file.
file(READ "${ASSET}" MO_BYTES HEX)
string(LENGTH "${MO_BYTES}" MO_HEX_LEN)
math(EXPR MO_BYTE_COUNT "${MO_HEX_LEN} / 2")

set(MO_BYTES_CSV "")
set(MO_POS 0)
while(MO_POS LESS MO_HEX_LEN)
    string(SUBSTRING "${MO_BYTES}" ${MO_POS} 32 MO_CHUNK)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," MO_CHUNK_CSV "${MO_CHUNK}")
    string(APPEND MO_BYTES_CSV "    ${MO_CHUNK_CSV}\n")
    math(EXPR MO_POS "${MO_POS} + 32")
endwhile()

set(MO_ART_SRC
"#include \"gui/AppArt.h\"
// Generated from assets/app.png by cmake/WriteBuildInfo.cmake - do not edit, and
// do not commit. The picture the About box scales to 128x128 and the window and
// taskbar icon are made from these bytes, so the exe carries its own artwork:
// no file beside it, no resource script, and a changed PNG is re-embedded on the
// next build (that is what makes the step compare before writing).
namespace mo {

// extern on the definition: a namespace-scope const has internal linkage in C++,
// so without it this array belongs to this file only and gui/AppArt.cpp's
// \\\"extern const unsigned char kAppPng[]\\\" is left unresolved at link time.
extern const unsigned char kAppPng[] = {
${MO_BYTES_CSV}};
extern const size_t kAppPngSize = ${MO_BYTE_COUNT};

} // namespace mo
")

# Only write when the bytes changed: a rebuild with an unchanged PNG should not
# recompile this file.
set(MO_ART_PATH "${OUT_DIR}/app_art.cpp")
set(MO_ART_OLD "")
if(EXISTS "${MO_ART_PATH}")
    file(READ "${MO_ART_PATH}" MO_ART_OLD)
endif()
if(NOT MO_ART_OLD STREQUAL MO_ART_SRC)
    file(WRITE "${MO_ART_PATH}" "${MO_ART_SRC}")
endif()
