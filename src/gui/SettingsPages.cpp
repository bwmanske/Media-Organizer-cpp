#include "gui/SettingsPages.h"

#include "core/SplitEncode.h"   // checkEncoderFolder, the question the encode job asks

namespace mo {

namespace {

// Row builders. A page reads as a list of settings, so each builder is one line
// per setting and the label is the only prose: the kind of control follows from
// the member it is given.
SettingItem text(const wchar_t* label, std::wstring Config::* member,
                 const wchar_t* note = nullptr) {
    SettingItem it;
    it.kind = SettingItem::kText;
    it.label = label;
    it.text = member;
    if (note) it.note = note;
    return it;
}

SettingItem path(const wchar_t* label, std::wstring Config::* member,
                 const wchar_t* pickTitle, bool file = false) {
    SettingItem it;
    it.kind = SettingItem::kPath;
    it.label = label;
    it.text = member;
    it.picker = file ? SettingItem::kPickFile : SettingItem::kPickFolder;
    it.pickerTitle = pickTitle;
    return it;
}

// A row whose value is a folder the program has to be able to open: the same row,
// plus the check that decides its red badge.
SettingItem folderRow(const wchar_t* label, std::wstring Config::* member,
                      const wchar_t* pickTitle) {
    SettingItem it = path(label, member, pickTitle);
    it.check = [member](const Config& cfg) { return checkFolderPath(cfg.*member); };
    return it;
}

// The encoder's folder (0.18). A folder and not the executable: the file is always
// named HandBrakeCLI.exe, so the folder is the part worth typing, and it is the part
// that can be checked here - in the same words the encode job will use, because both
// ask core/SplitEncode.h the same question.
SettingItem encoderFolderRow() {
    SettingItem it = path(L"HandBrakeCLI folder", &Config::splitHandBrakeDir,
                          L"Pick the folder that holds HandBrakeCLI.exe");
    it.check = [](const Config& cfg) {
        const EncoderCheck enc = checkEncoderFolder(cfg.splitHandBrakeDir);
        FieldCheck f;
        f.badge = enc.badge;
        f.detail = enc.detail;
        return f;
    };
    return it;
}

SettingItem list(const wchar_t* label, std::vector<std::wstring> Config::* member,
                 const wchar_t* pickTitle) {
    SettingItem it;
    it.kind = SettingItem::kList;
    it.label = label;
    it.list = member;
    it.picker = SettingItem::kPickList;
    it.pickerTitle = pickTitle;
    // Every list editor in these dialogs holds folders - drive roots, split-encode
    // folders - so a row whose list has an entry that cannot be opened is badged for
    // the count, and the list editor names which one.
    it.check = [member](const Config& cfg) { return checkFolderList(cfg.*member); };
    return it;
}

// A list that is typed rather than picked - the no-dialogue titles are names, not
// folders, so there is nothing for a list editor to offer. Typed as a
// semicolon-separated line, the same spelling as the config file.
SettingItem textList(const wchar_t* label,
                     std::vector<std::wstring> Config::* member) {
    SettingItem it;
    it.kind = SettingItem::kList;
    it.label = label;
    it.list = member;
    return it;
}

// The data folder. The field shows where the program actually writes - the
// resolved path - while the setting stays empty when that is the default
// "<home>\data", so the folder keeps following the home instead of being pinned
// to one absolute path. Same rule the Settings tab used.
SettingItem dataFolderRow() {
    SettingItem it;
    it.kind = SettingItem::kPath;
    it.label = L"Data folder";
    it.picker = SettingItem::kPickFolder;
    it.pickerTitle = L"Pick the folder for the database, logs and reports";
    it.getCustom = [](const Config& cfg) { return cfg.dataDir; };
    it.setCustom = [](Config& cfg, const std::wstring& typedIn) {
        std::wstring typed = typedIn;
        while (!typed.empty() && (typed.back() == L'\\' || typed.back() == L'/'))
            typed.pop_back();
        const std::wstring def = cfg.homeDir + L"\\data";
        const bool isDefault = typed.empty() || iequals(typed, def);
        cfg.dataDirSetting = isDefault ? L"" : typed;
    };
    // Checked at the path the field shows - the resolved one - because that is the
    // folder the reports and the database go into.
    it.check = [](const Config& cfg) { return checkFolderPath(cfg.dataDir); };
    return it;
}

SettingItem number(const wchar_t* label, int Config::* member, double lo, double hi,
                   double step = 1.0) {
    SettingItem it;
    it.kind = SettingItem::kInt;
    it.label = label;
    it.number = member;
    it.lo = lo;
    it.hi = hi;
    it.step = step;
    return it;
}

SettingItem real(const wchar_t* label, double Config::* member, double lo, double hi,
                 double step, int decimals) {
    SettingItem it;
    it.kind = SettingItem::kDouble;
    it.label = label;
    it.real = member;
    it.lo = lo;
    it.hi = hi;
    it.step = step;
    it.decimals = decimals;
    return it;
}

SettingItem check(const wchar_t* label, bool Config::* member) {
    SettingItem it;
    it.kind = SettingItem::kCheck;
    it.label = label;
    it.flag = member;
    return it;
}

SettingItem heading(const wchar_t* label) {
    SettingItem it;
    it.kind = SettingItem::kHeading;
    it.label = label;
    return it;
}

SettingItem note(const wchar_t* text) {
    SettingItem it;
    it.kind = SettingItem::kNote;
    it.label = text;
    return it;
}

// --------------------------------------------------------------- the pages

// Where the library is: the roots that are read, the roots that are written, and
// the two path limits that decide how far a name may be shortened.
std::vector<SettingItem> pathsPage() {
    return {
        list(L"Source drives", &Config::sourceDrives,
             L"Source drive roots - the folders the scan reads"),
        list(L"Plex drives", &Config::plexDrives,
             L"Plex library roots - scanned, marked curated, never filed"),
        folderRow(L"TV destination", &Config::tvDestinationRoot,
                  L"Pick the folder TV episodes are filed under"),
        folderRow(L"Movies destination", &Config::movieDestinationRoot,
                  L"Pick the folder movies are filed under"),
        folderRow(L"Quarantine folder", &Config::quarantineDir,
                  L"Pick the folder quarantined files are moved to"),
        dataFolderRow(),
        note(L"The database itself is opened when the program starts: a new data folder "
             L"takes the reports and logs at once, and the database and job logs after a "
             L"restart. Nothing is copied for you."),
        number(L"Max path length", &Config::maxPathLength, 0, 32767),
        number(L"Max name length", &Config::maxNameLength, 0, 255),
    };
}

// Everything that reaches outside the machine: the language model, TheTVDB and
// TMDB. The three test buttons are here because a wrong key is worth finding out
// here rather than in the middle of a run.
std::vector<SettingItem> connectionsPage() {
    std::vector<SettingItem> items{
        heading(L"Language model"),
    };
    {
        SettingItem key = text(L"API key", &Config::llmApiKey);
        key.action = L"llm";
        key.actionLabel = L"Test LLM";
        items.push_back(text(L"Base URL", &Config::llmBaseUrl));
        items.push_back(text(L"Model", &Config::llmModel));
        items.push_back(key);
        items.push_back(check(L"Use the LLM when the name parser is unsure",
                              &Config::useLlmFallback));
    }
    {
        SettingItem key = text(L"API key", &Config::tvdbApiKey);
        key.action = L"tvdb";
        key.actionLabel = L"Test TVDB";
        items.push_back(heading(L"TheTVDB"));
        items.push_back(key);
        items.push_back(text(L"PIN", &Config::tvdbPin));
    }
    {
        SettingItem key = text(L"API key", &Config::tmdbApiKey);
        key.action = L"tmdb";
        key.actionLabel = L"Test TMDB";
        items.push_back(heading(L"TMDB"));
        items.push_back(key);
    }
    items.push_back(note(L"An API key set in TVDB_API_KEY, TVDB_PIN, TMDB_API_KEY or "
                         L"OPENROUTER_API_KEY wins over what is typed here."));
    return items;
}

// Encoding one file into several: the encoder itself, the seam search, the encode
// pass, and the switches that decide when a file is split at all.
std::vector<SettingItem> encodingPage() {
    return {
        heading(L"The encoder"),
        encoderFolderRow(),
        text(L"TV Encode preset", &Config::splitPreset),
        text(L"Movie Encode preset", &Config::splitMoviePreset),
        note(L"An empty folder looks for HandBrakeCLI on PATH and in the usual install "
             L"folders; a named folder is the folder HandBrakeCLI.exe lives in, not the "
             L"file. Both presets are names in your own HandBrake GUI preset list. The "
             L"movie preset is stored for now: every encode still uses the TV one until "
             L"the encode pass tells the two kinds apart."),
        list(L"Split-encode folders", &Config::splitRoots,
             L"Folders holding one-file-several-episodes releases"),
        folderRow(L"Split-encode output", &Config::splitOutputRoot,
                  L"Pick where the per-episode outputs go"),
        note(L"Empty output folder writes \"<folder> - Output\" beside each folder "
             L"itself."),

        heading(L"Finding the seam between episodes"),
        real(L"Black seam (s)", &Config::splitBlackSeconds, 0.05, 5.0, 0.05, 2),
        number(L"Black pixels %", &Config::splitBlackPixelPercent, 1, 100),
        number(L"Scan window (s)", &Config::splitScanWindowSeconds, 30, 1800, 30),
        number(L"Scan max (s)", &Config::splitScanTimeoutSeconds, 60, 14400, 60),
        number(L"Max parts", &Config::splitMaxParts, 2, 8),

        heading(L"The encode"),
        number(L"Encode max (s)", &Config::splitEncodeTimeoutSeconds, 60, 86400, 600),
        number(L"Retry passes", &Config::splitEncodePasses, 1, 10),

        heading(L"Split-file switches"),
        check(L"Leave multi-episode files to the Split Files tab",
              &Config::splitRecognizeMulti),
        check(L"Search for black fades between episodes", &Config::splitDetectCuts),
        check(L"Steer the seam with TVDB runtimes", &Config::splitUseTvdbRuntimes),
        check(L"Plan a cut even when no seam is found", &Config::splitAllowEstimatedCuts),
        check(L"Encode files whose cut was estimated", &Config::splitEncodeFlagged),
    };
}

// How a file name becomes a series, a season and an episode.
std::vector<SettingItem> namesPage() {
    return {
        check(L"Split 'Show - Episode' titles", &Config::matchSplitTitles),
        check(L"Use folder name as series", &Config::matchFolderSeries),
        number(L"Series folder levels", &Config::matchFolderLevels, 0, 5),
        check(L"Query raw title first", &Config::matchRawTitleFirst),
        check(L"Duplicates key = series", &Config::dupesUseSeriesName),
        check(L"Season from season folders", &Config::parseFolderSeasons),
        check(L"Movie folders mean movies", &Config::parseMovieFolders),
        check(L"Loose season folder names", &Config::looseSeasonDirs),
        check(L"Retry unmatched TV rows", &Config::tvRetryUnmatched),
    };
}

// What an organizing run is allowed to do on its own.
std::vector<SettingItem> limitsPage() {
    return {
        check(L"Remove empty source dirs", &Config::removeEmptySourceDirs),
        check(L"Organize partial seasons", &Config::organizePartialSeasons),
        check(L"Canonical share paths", &Config::normalizePaths),
        check(L"Review plan before applying", &Config::reviewPlannedChanges),
        check(L"Forget rows for missing sources", &Config::pruneMissingSourceRows),
        number(L"Max share moved %", &Config::quarantineMaxSharePercent, 0, 100, 5),
        note(L"0 for the share cap means no cap. Dry run and the plan tabs are on the "
             L"main window, not here."),
    };
}

// What the quarantine job may move, and the language rule inside it.
std::vector<SettingItem> quarantinePage() {
    return {
        heading(L"Rules that find a file unwatchable"),
        check(L"Unusable files", &Config::quarantineUnusable),
        check(L"Unrecognized formats", &Config::quarantineUnrecognized),
        check(L"Unparseable names", &Config::quarantineUnparseable),
        check(L"Low-confidence parses", &Config::quarantineLowConfidence),
        check(L"Re-probe a file before moving it", &Config::verifyProbeBeforeQuarantine),

        heading(L"Audio language rule"),
        check(L"Quarantine the wrong audio language", &Config::quarantineWrongAudioLanguage),
        check(L"A preferred-language subtitle counts", &Config::languageAcceptPreferredSubs),
        check(L"Flag audio with no language tag", &Config::languageFlagUnknownAudio),
        check(L"Untagged subtitles count as missing",
              &Config::languageUnknownSubsAreMissing),
        check(L"Fold matroska language spellings together",
              &Config::languageMatchAliasTags),
        check(L"Exempt titles with nothing to say", &Config::languageExemptNoDialogue),
        number(L"Silent before (year)", &Config::languageSilentYearBefore, 0, 9999, 1),
        textList(L"No-dialogue titles", &Config::languageNoDialogueTitles),
        note(L"Semicolon-separated titles, matched case-insensitively as substrings; "
             L"\"*\" works as a wildcard (\"koyaanisq*\")."),
    };
}

// The already-curated Plex library: what the scan records for it, and which copy
// of a title the comparison calls better.
std::vector<SettingItem> plexPage() {
    return {
        note(L"Plex drives are listed under File > Settings > Library paths."),
        heading(L"What a scan records for Plex files"),
        check(L"Mark Plex rows curated", &Config::plexMarkCurated),
        check(L"Hash Plex files", &Config::plexHashFiles),
        check(L"Re-probe rows with no codec detail", &Config::plexBackfillProbe),
        heading(L"Comparing the two copies"),
        check(L"Re-probe during the comparison", &Config::plexCompareProbe),
        check(L"Let other jobs touch Plex rows", &Config::plexAllowJobs),
        heading(L"What counts as the better copy"),
        check(L"Codec profile", &Config::plexRuleCodec),
        check(L"Height", &Config::plexRuleHeight),
        check(L"Audio language", &Config::plexRuleAudio),
        check(L"Subtitles", &Config::plexRuleSubs),
        check(L"Ask TMDB whether a title is animation", &Config::plexRuleAnime),
        number(L"Movie height (px)", &Config::plexMovieHeight, 0, 4321, 60),
        number(L"TV height (px)", &Config::plexTvHeight, 0, 4321, 60),
    };
}

// The probe allowance: what one ffprobe call may take, worked out from the size of
// the file and the speed the source answers at.
std::vector<SettingItem> probePage() {
    return {
        number(L"Probe min (s)", &Config::probeTimeoutSeconds, 5, 86400, 30),
        number(L"Local MB/s", &Config::probeLocalMBPerSecond, 1, 10000, 10),
        number(L"Share MB/s", &Config::probeShareMBPerSecond, 1, 10000, 10),
        number(L"Probe margin %", &Config::probeMarginPercent, 0, 1000, 5),
        number(L"Spin-up (s)", &Config::probeSpinUpSeconds, 0, 3600, 5),
        note(L"A file's allowance is its size at the speed its source answers at, plus "
             L"the margin and the spin-up, never less than the minimum. A file that "
             L"cannot be read inside its allowance is left alone and named in the log."),
    };
}

} // namespace

std::vector<SettingItem> settingsPage(const std::wstring& which) {
    if (which == L"paths")       return pathsPage();
    if (which == L"connections") return connectionsPage();
    if (which == L"encoding")    return encodingPage();
    if (which == L"names")       return namesPage();
    if (which == L"limits")      return limitsPage();
    if (which == L"quarantine")  return quarantinePage();
    if (which == L"plex")        return plexPage();
    if (which == L"probe")       return probePage();
    return {};
}

bool pageWritesSecrets(const std::wstring& which) {
    return which == L"connections";
}

std::wstring settingsPageTitle(const std::wstring& which) {
    if (which == L"paths")       return L"Library paths";
    if (which == L"connections") return L"Connections";
    if (which == L"encoding")    return L"Encoding";
    if (which == L"names")       return L"Name matching";
    if (which == L"limits")      return L"Job limits";
    if (which == L"quarantine")  return L"Quarantine rules";
    if (which == L"plex")        return L"Plex library";
    if (which == L"probe")       return L"Probe and scanning";
    return L"Settings";
}

} // namespace mo
