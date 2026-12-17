#pragma once
// What this build is: the version from CMakeLists.txt, and the moment the compile
// that produced this executable started. Both come from generated headers - see
// cmake/WriteBuildInfo.cmake - because neither is something to maintain by hand,
// and the build time in particular has to be the compile, not the configure: a
// rebuilt exe (even one where only the artwork changed) says when it was built.
#include <string>

namespace mo {

namespace BuildInfo {

// "0.19.1"
const wchar_t* version();
// "2026-12-17 14:32", local time, to the minute.
const wchar_t* buildDateTime();
// "Media Organizer 0.19.1" - the window title and the About box's first line.
std::wstring title();

} // namespace BuildInfo

} // namespace mo
