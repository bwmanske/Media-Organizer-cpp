#include "core/BuildInfo.h"

// Generated into the build tree on every compile (mo_build_art target).
#include "mo_build_stamp.h"
#include "mo_version.h"

namespace mo {

namespace BuildInfo {

const wchar_t* version() { return MO_VERSION_STRING; }

const wchar_t* buildDateTime() { return MO_BUILD_DATETIME; }

std::wstring title() {
    return std::wstring(L"Media Organizer ") + MO_VERSION_STRING;
}

} // namespace BuildInfo

} // namespace mo
