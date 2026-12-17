#pragma once
// The settings pages behind File > Settings. Each page is a table of rows naming
// the configuration keys it owns - see gui/SettingsDialog.h for how a row is
// laid out, validated and stored - so adding a setting means adding a row here
// and nothing else.
//
// The pages together cover every setting the old Settings tab held. Which keys
// belong to which page is a judgement about what someone is trying to do at the
// time: a path, a name-matching rule, what a job is allowed to move, an encode
// setting, and so on.
#include <string>
#include <vector>

#include "gui/SettingsForm.h"

namespace mo {

// `which` is the page's name: "paths", "connections", "encoding", "names",
// "limits", "quarantine", "plex" or "probe". An unknown name is an empty page,
// which the caller shows as a log line rather than an empty window.
std::vector<SettingItem> settingsPage(const std::wstring& which);

// The name a page's window and menu entry show: "paths" -> "Library paths".
std::wstring settingsPageTitle(const std::wstring& which);

// True when the page's OK has to write config_local.json as well as config.json -
// the Connections page, which is the only one holding keys.
bool pageWritesSecrets(const std::wstring& which);

} // namespace mo
