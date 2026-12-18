#include "core/Config.h"

#include <nlohmann/json.hpp>
#include <shlobj.h>   // SHGetFolderPathW, for the roaming application-data folder

#include <algorithm>
#include <filesystem>
#include <fstream>

#include "core/PathSafety.h"   // baseNameOf / dirNameOf, for the legacy encoder path

namespace mo {

using nlohmann::json;

// A directory written for the settings file is tidied the same way everywhere:
// whitespace and a trailing separator removed (a volume root keeps its separator,
// "C:\", because without it the drive means its current directory).
static bool isVolumeRoot(const std::wstring& s) {
    return s.size() == 3 && s[1] == L':' && (s[2] == L'\\' || s[2] == L'/');
}

static std::wstring cleanDir(std::wstring s) {
    s = trimWs(s);
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/') && !isVolumeRoot(s))
        s.pop_back();
    return s;
}

// Join a folder and a name without ever doubling the separator, so a data folder
// written as "C:\mo-data\" or "C:\mo-data" gives the same database path.
static std::wstring joinDir(const std::wstring& dir, const std::wstring& rel) {
    std::wstring d = dir;
    while (!d.empty() && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    return d + L"\\" + rel;
}

static json wideToJson(const std::wstring& s) { return json(utf8FromWide(s)); }

static std::wstring jsonToWide(const json& j) {
    if (j.is_string()) return wideFromUtf8(j.get<std::string>());
    return {};
}

static std::wstring getStr(const json& j, const char* key, const std::wstring& def) {
    if (j.contains(key) && j.at(key).is_string()) return jsonToWide(j.at(key));
    return def;
}

static bool getBool(const json& j, const char* key, bool def) {
    if (j.contains(key) && j.at(key).is_boolean()) return j.at(key).get<bool>();
    return def;
}

static double getNum(const json& j, const char* key, double def) {
    if (j.contains(key) && j.at(key).is_number()) return j.at(key).get<double>();
    return def;
}

static std::vector<std::wstring> getStrArray(const json& j, const char* key,
                                             const std::vector<std::wstring>& def) {
    if (j.contains(key) && j.at(key).is_array()) {
        std::vector<std::wstring> out;
        for (const auto& e : j.at(key))
            if (e.is_string()) out.push_back(jsonToWide(e));
        return out;
    }
    return def;
}

static std::set<std::wstring> getStrSet(const json& j, const char* key,
                                        const std::set<std::wstring>& def) {
    if (j.contains(key) && j.at(key).is_array()) {
        std::set<std::wstring> out;
        for (const auto& e : j.at(key))
            if (e.is_string()) out.insert(jsonToWide(e));
        return out;
    }
    return def;
}

static json toJsonArray(const std::vector<std::wstring>& v) {
    json arr = json::array();
    for (const auto& s : v) arr.push_back(wideToJson(s));
    return arr;
}

static json toJsonArray(const std::set<std::wstring>& v) {
    json arr = json::array();
    for (const auto& s : v) arr.push_back(wideToJson(s));
    return arr;
}

std::wstring getEnvironmentSecret(const wchar_t* name) {
    wchar_t buf[1024];
    const DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    if (n == 0 || n >= 1024) return {};
    return trimWs(std::wstring(buf, n));
}

ConfigManager::ConfigManager(std::wstring rootDir) : rootDir_(cleanDir(std::move(rootDir))) {}

std::wstring ConfigManager::configPath() const { return joinDir(rootDir_, L"config.json"); }
std::wstring ConfigManager::secretsPath() const { return joinDir(rootDir_, L"config_local.json"); }

static bool readJsonFile(const std::wstring& path, json& out, std::wstring* err) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return true; // absent = defaults
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        if (err) *err = L"Cannot open " + path;
        return false;
    }
    // Editors love to add a UTF-8 byte-order mark, and the parser reads that as
    // garbage at the start of the file - which would mean an empty config with no
    // explanation. Skip it, and report what is left if it still does not parse.
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);
    try {
        out = json::parse(text);
    } catch (const json::exception& e) {
        if (err) *err = L"Invalid JSON in " + path + L": " + wideFromUtf8(e.what());
        return false;
    }
    return true;
}

Config ConfigManager::load(std::wstring* errorOut) const {
    Config cfg;
    json j;
    if (!readJsonFile(configPath(), j, errorOut))
        return cfg;
    if (j.is_object()) {
        cfg.sourceDrives        = getStrArray(j, "source_drives", cfg.sourceDrives);
        cfg.plexDrives          = getStrArray(j, "plex_drives", cfg.plexDrives);
        // Read-only folders of split-file encodes (core/SplitFiles.h). Not
        // source drives: nothing in them is ever moved, and the per-episode
        // outputs land in "<root> - Output" beside them.
        cfg.splitRoots          = getStrArray(j, "split_roots", cfg.splitRoots);
        cfg.splitOutputRoot     = getStr(j, "split_output_root", cfg.splitOutputRoot);
        cfg.splitHandBrakeDir   = getStr(j, "split_handbrake_dir", cfg.splitHandBrakeDir);
        // Up to 0.20.0 the same setting was `split_handbrake_path` and held the
        // executable. Read the new key first, then fold an old value into it: a path
        // ending in .exe becomes the folder it is in, anything else was already a
        // folder. The next save writes only the new key.
        if (cfg.splitHandBrakeDir.empty()) {
            const std::wstring legacy =
                getStr(j, "split_handbrake_path", std::wstring());
            if (!legacy.empty()) {
                const std::wstring leaf = baseNameOf(legacy);
                const bool namesTool = leaf.size() >= 4 &&
                    iequals(leaf.substr(leaf.size() - 4), L".exe");
                cfg.splitHandBrakeDir = namesTool ? dirNameOf(legacy) : legacy;
            }
        }
        cfg.splitPreset         = getStr(j, "split_preset", cfg.splitPreset);
        cfg.splitMoviePreset    = getStr(j, "split_movie_preset", cfg.splitMoviePreset);
        cfg.tvDestinationRoot   = getStr(j, "tv_destination_root", cfg.tvDestinationRoot);
        cfg.movieDestinationRoot= getStr(j, "movie_destination_root", cfg.movieDestinationRoot);
        cfg.quarantineDir       = getStr(j, "quarantine_dir", cfg.quarantineDir);
        cfg.tmpWorkDir          = getStr(j, "tmp_work_dir", cfg.tmpWorkDir);
        // Where the inventory database, logs, reports and queues are written.
        cfg.dataDirSetting      = getStr(j, "data_dir", cfg.dataDirSetting);

        cfg.dryRun                  = getBool(j, "dry_run", cfg.dryRun);
        cfg.removeEmptySourceDirs   = getBool(j, "remove_empty_source_dirs", cfg.removeEmptySourceDirs);
        cfg.organizePartialSeasons  = getBool(j, "organize_partial_seasons", cfg.organizePartialSeasons);
        cfg.reviewPlannedChanges    = getBool(j, "review_planned_changes", cfg.reviewPlannedChanges);

        // The switches below live in a nested "advanced" object; they are also
        // read from the top level so a hand-edited config keeps working.
        {
            const json adv = (j.contains("advanced") && j.at("advanced").is_object())
                                 ? j.at("advanced") : j;
            cfg.matchSplitTitles   = getBool(adv, "split_titles", cfg.matchSplitTitles);
            cfg.matchFolderSeries  = getBool(adv, "folder_series", cfg.matchFolderSeries);
            cfg.matchFolderLevels  = static_cast<int>(getNum(adv, "folder_levels", cfg.matchFolderLevels));
            cfg.matchRawTitleFirst = getBool(adv, "raw_title_first", cfg.matchRawTitleFirst);
            cfg.dupesUseSeriesName = getBool(adv, "dupes_use_series", cfg.dupesUseSeriesName);
            cfg.parseFolderSeasons = getBool(adv, "parse_folder_seasons", cfg.parseFolderSeasons);
            cfg.parseMovieFolders = getBool(adv, "parse_movie_folders", cfg.parseMovieFolders);
            cfg.looseSeasonDirs = getBool(adv, "loose_season_dirs", cfg.looseSeasonDirs);
            cfg.tvRetryUnmatched = getBool(adv, "tv_retry_unmatched", cfg.tvRetryUnmatched);
            // Inventory maintenance: forgetting rows for a source that is gone.
            cfg.pruneMissingSourceRows = getBool(adv, "prune_missing_source_rows",
                                                 cfg.pruneMissingSourceRows);

            cfg.quarantineUnusable   = getBool(adv, "quarantine_unusable", cfg.quarantineUnusable);
            cfg.quarantineUnrecognized = getBool(adv, "quarantine_unrecognized", cfg.quarantineUnrecognized);
            cfg.quarantineUnparseable  = getBool(adv, "quarantine_unparseable_names", cfg.quarantineUnparseable);
            cfg.quarantineLowConfidence = getBool(adv, "quarantine_low_confidence", cfg.quarantineLowConfidence);
            cfg.verifyProbeBeforeQuarantine = getBool(adv, "verify_probe", cfg.verifyProbeBeforeQuarantine);
            // The probe allowance: a floor, and what the read is measured against.
            const double probeSec = getNum(adv, "probe_timeout_seconds",
                                           static_cast<double>(cfg.probeTimeoutSeconds));
            cfg.probeTimeoutSeconds = static_cast<int>(std::clamp(probeSec, 5.0, 86400.0));
            const double localMB = getNum(adv, "probe_local_mb_per_second",
                                          static_cast<double>(cfg.probeLocalMBPerSecond));
            cfg.probeLocalMBPerSecond = static_cast<int>(std::clamp(localMB, 1.0, 10000.0));
            const double shareMB = getNum(adv, "probe_share_mb_per_second",
                                          static_cast<double>(cfg.probeShareMBPerSecond));
            cfg.probeShareMBPerSecond = static_cast<int>(std::clamp(shareMB, 1.0, 10000.0));
            const double probeMargin = getNum(adv, "probe_margin_percent",
                                              static_cast<double>(cfg.probeMarginPercent));
            cfg.probeMarginPercent = static_cast<int>(std::clamp(probeMargin, 0.0, 1000.0));
            const double spinUp = getNum(adv, "probe_spinup_seconds",
                                         static_cast<double>(cfg.probeSpinUpSeconds));
            cfg.probeSpinUpSeconds = static_cast<int>(std::clamp(spinUp, 0.0, 3600.0));
            const double share = getNum(adv, "quarantine_max_share_percent",
                                        static_cast<double>(cfg.quarantineMaxSharePercent));
            cfg.quarantineMaxSharePercent = static_cast<int>(std::clamp(share, 0.0, 100.0));

            cfg.quarantineWrongAudioLanguage =
                getBool(adv, "quarantine_wrong_audio_language", cfg.quarantineWrongAudioLanguage);
            cfg.languageAcceptPreferredSubs =
                getBool(adv, "language_accept_preferred_subs", cfg.languageAcceptPreferredSubs);
            cfg.languageFlagUnknownAudio =
                getBool(adv, "language_flag_unknown_audio", cfg.languageFlagUnknownAudio);
            cfg.languageUnknownSubsAreMissing =
                getBool(adv, "language_unknown_subs_are_missing", cfg.languageUnknownSubsAreMissing);
            cfg.languageMatchAliasTags =
                getBool(adv, "language_match_alias_tags", cfg.languageMatchAliasTags);
            cfg.languageExemptNoDialogue =
                getBool(adv, "language_exempt_no_dialogue", cfg.languageExemptNoDialogue);
            const double silentYear =
                getNum(adv, "language_silent_year_before",
                       static_cast<double>(cfg.languageSilentYearBefore));
            cfg.languageSilentYearBefore = static_cast<int>(std::clamp(silentYear, 0.0, 9999.0));
            cfg.languageNoDialogueTitles =
                getStrArray(adv, "language_no_dialogue_titles", cfg.languageNoDialogueTitles);

            cfg.plexMarkCurated =
                getBool(adv, "plex_mark_curated", cfg.plexMarkCurated);
            cfg.plexHashFiles =
                getBool(adv, "plex_hash_files", cfg.plexHashFiles);
            cfg.plexBackfillProbe =
                getBool(adv, "plex_backfill_probe", cfg.plexBackfillProbe);
            cfg.plexAllowJobs =
                getBool(adv, "plex_allow_jobs", cfg.plexAllowJobs);
            cfg.plexCompareProbe =
                getBool(adv, "plex_compare_probe", cfg.plexCompareProbe);
            cfg.plexRuleCodec = getBool(adv, "plex_rule_codec", cfg.plexRuleCodec);
            cfg.plexRuleHeight = getBool(adv, "plex_rule_height", cfg.plexRuleHeight);
            cfg.plexRuleAudio = getBool(adv, "plex_rule_audio", cfg.plexRuleAudio);
            cfg.plexRuleSubs = getBool(adv, "plex_rule_subs", cfg.plexRuleSubs);
            cfg.plexRuleAnime = getBool(adv, "plex_rule_anime", cfg.plexRuleAnime);
            const double movieH = getNum(adv, "plex_movie_height",
                                         static_cast<double>(cfg.plexMovieHeight));
            cfg.plexMovieHeight = static_cast<int>(std::clamp(movieH, 0.0, 4321.0));
            const double tvH = getNum(adv, "plex_tv_height",
                                      static_cast<double>(cfg.plexTvHeight));
            cfg.plexTvHeight = static_cast<int>(std::clamp(tvH, 0.0, 4321.0));

            // Split-file encodes: one file, two or three episodes.
            cfg.splitRecognizeMulti =
                getBool(adv, "split_recognize_multi", cfg.splitRecognizeMulti);
            cfg.splitDetectCuts =
                getBool(adv, "split_detect_cuts", cfg.splitDetectCuts);
            cfg.splitUseTvdbRuntimes =
                getBool(adv, "split_use_tvdb_runtimes", cfg.splitUseTvdbRuntimes);
            cfg.splitAllowEstimatedCuts =
                getBool(adv, "split_allow_estimated_cuts", cfg.splitAllowEstimatedCuts);
            const double blackSec = getNum(adv, "split_black_seconds", cfg.splitBlackSeconds);
            cfg.splitBlackSeconds = std::clamp(blackSec, 0.05, 5.0);
            const double blackPix = getNum(adv, "split_black_pixel_percent",
                                           static_cast<double>(cfg.splitBlackPixelPercent));
            cfg.splitBlackPixelPercent = static_cast<int>(std::clamp(blackPix, 1.0, 100.0));
            const double scanWin = getNum(adv, "split_scan_window_seconds",
                                          static_cast<double>(cfg.splitScanWindowSeconds));
            cfg.splitScanWindowSeconds = static_cast<int>(std::clamp(scanWin, 30.0, 1800.0));
            const double scanTimeout = getNum(adv, "split_scan_timeout_seconds",
                                              static_cast<double>(cfg.splitScanTimeoutSeconds));
            cfg.splitScanTimeoutSeconds = static_cast<int>(std::clamp(scanTimeout, 60.0, 14400.0));
            const double maxParts = getNum(adv, "split_max_parts",
                                           static_cast<double>(cfg.splitMaxParts));
            cfg.splitMaxParts = static_cast<int>(std::clamp(maxParts, 2.0, 8.0));
    // The encode pass.
    cfg.splitEncodeFlagged =
        getBool(adv, "split_encode_flagged", cfg.splitEncodeFlagged);
    const double encTimeout = getNum(adv, "split_encode_timeout_seconds",
                                     static_cast<double>(cfg.splitEncodeTimeoutSeconds));
    cfg.splitEncodeTimeoutSeconds = static_cast<int>(std::clamp(encTimeout, 60.0, 86400.0));
    const double passes = getNum(adv, "split_encode_passes",
                                 static_cast<double>(cfg.splitEncodePasses));
    cfg.splitEncodePasses = static_cast<int>(std::clamp(passes, 1.0, 10.0));
        }

        cfg.useLlmFallback   = getBool(j, "use_llm_fallback", cfg.useLlmFallback);
        cfg.llmBaseUrl       = getStr(j, "llm_base_url", cfg.llmBaseUrl);
        cfg.llmModel         = getStr(j, "llm_model", cfg.llmModel);
        cfg.llmTimeoutSeconds = static_cast<int>(getNum(j, "llm_timeout", cfg.llmTimeoutSeconds));

        cfg.videoExtensions             = getStrSet(j, "video_extensions", cfg.videoExtensions);
        cfg.unrecognizedMediaExtensions = getStrSet(j, "unrecognized_media_extensions", cfg.unrecognizedMediaExtensions);

        cfg.scoreWeightHeight        = getNum(j, "score_weight_height", cfg.scoreWeightHeight);
        cfg.scoreWeightBitrateMbps   = getNum(j, "score_weight_bitrate_mbps", cfg.scoreWeightBitrateMbps);
        cfg.scoreBonusPreferredAudio = getNum(j, "score_bonus_preferred_audio", cfg.scoreBonusPreferredAudio);
        cfg.scoreBonusPreferredSubs  = getNum(j, "score_bonus_preferred_subs", cfg.scoreBonusPreferredSubs);
        cfg.preferredLanguages       = getStrSet(j, "preferred_languages", cfg.preferredLanguages);

        cfg.junkExtensions   = getStrSet(j, "junk_extensions", cfg.junkExtensions);
        cfg.junkNamePatterns = getStrArray(j, "junk_name_patterns", cfg.junkNamePatterns);
        cfg.junkFilenames    = getStrSet(j, "junk_filenames", cfg.junkFilenames);
        cfg.minValidFileSize = static_cast<long long>(getNum(j, "min_valid_file_size", static_cast<double>(cfg.minValidFileSize)));

        cfg.maxNameLength            = static_cast<int>(getNum(j, "max_name_length", cfg.maxNameLength));
        cfg.maxPathLength            = static_cast<int>(getNum(j, "max_path_length", cfg.maxPathLength));
        cfg.nameShortenKeepExtension = getBool(j, "name_shorten_keep_extension", cfg.nameShortenKeepExtension);
    cfg.normalizePaths           = getBool(j, "normalize_paths", cfg.normalizePaths);

        cfg.quarantineReasons = getStrArray(j, "quarantine_reasons", cfg.quarantineReasons);

        cfg.tvSeasonDirTemplate   = getStr(j, "tv_season_dir_template", cfg.tvSeasonDirTemplate);
        cfg.tvEpisodeFileTemplate = getStr(j, "tv_episode_file_template", cfg.tvEpisodeFileTemplate);
        cfg.movieDirTemplate      = getStr(j, "movie_dir_template", cfg.movieDirTemplate);
        cfg.movieFileTemplate     = getStr(j, "movie_file_template", cfg.movieFileTemplate);
        cfg.unknownEpisodeName    = getStr(j, "unknown_episode_name", cfg.unknownEpisodeName);

        // Window state: the log pane's height and each tab's grid view. Written by
        // the GUI; a hand-edited or absent entry just means defaults.
        cfg.logHeight = static_cast<int>(getNum(j, "log_height", cfg.logHeight));
        if (j.contains("grid_views") && j.at("grid_views").is_object()) {
            for (auto it = j.at("grid_views").begin(); it != j.at("grid_views").end(); ++it) {
                if (!it.value().is_object()) continue;
                const json& v = it.value();
                GridView gv;
                gv.sortColumn    = getStr(v, "sort_column", L"");
                gv.sortAscending = getBool(v, "sort_ascending", true);
                if (v.contains("column_widths") && v.at("column_widths").is_object()) {
                    for (auto w = v.at("column_widths").begin();
                         w != v.at("column_widths").end(); ++w) {
                        if (!w.value().is_number()) continue;
                        const int width =
                            static_cast<int>(std::clamp(w.value().get<double>(), 0.0, 4000.0));
                        if (width > 0) gv.columnWidths[wideFromUtf8(w.key())] = width;
                    }
                }
                cfg.gridViews[wideFromUtf8(it.key())] = gv;
            }
        }
    }

    // Secrets: environment first, then config_local.json.
    json sec;
    std::wstring secErr;
    readJsonFile(secretsPath(), sec, &secErr); // secrets are optional
    std::wstring tvdb = getEnvironmentSecret(L"TVDB_API_KEY");
    if (tvdb.empty() && sec.is_object()) tvdb = getStr(sec, "TVDB_API_KEY", L"");
    cfg.tvdbApiKey = tvdb;
    std::wstring pin = getEnvironmentSecret(L"TVDB_PIN");
    if (pin.empty() && sec.is_object()) pin = getStr(sec, "TVDB_PIN", L"");
    cfg.tvdbPin = pin;
    std::wstring tmdb = getEnvironmentSecret(L"TMDB_API_KEY");
    if (tmdb.empty() && sec.is_object()) tmdb = getStr(sec, "TMDB_API_KEY", L"");
    cfg.tmdbApiKey = tmdb;
    std::wstring llmKey = getEnvironmentSecret(L"OPENROUTER_API_KEY");
    if (llmKey.empty() && sec.is_object()) llmKey = getStr(sec, "OPENROUTER_API_KEY", L"");
    cfg.llmApiKey = llmKey;

    finalize(cfg);
    return cfg;
}

static bool writeJsonFile(const std::wstring& path, const json& j, std::wstring* err) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        if (err) *err = L"Cannot write " + path;
        return false;
    }
    out << j.dump(2) << "\n";
    return true;
}

bool ConfigManager::save(const Config& cfg, std::wstring* errorOut) const {
    json j;
    j["source_drives"]            = toJsonArray(cfg.sourceDrives);
    j["plex_drives"]              = toJsonArray(cfg.plexDrives);
    j["split_roots"]              = toJsonArray(cfg.splitRoots);
    j["split_output_root"]        = wideToJson(cfg.splitOutputRoot);
    j["split_handbrake_dir"]      = wideToJson(cfg.splitHandBrakeDir);
    j["split_preset"]             = wideToJson(cfg.splitPreset);
    j["split_movie_preset"]       = wideToJson(cfg.splitMoviePreset);
    j["tv_destination_root"]      = wideToJson(cfg.tvDestinationRoot);
    j["movie_destination_root"]   = wideToJson(cfg.movieDestinationRoot);
    j["quarantine_dir"]           = wideToJson(cfg.quarantineDir);
    j["tmp_work_dir"]             = wideToJson(cfg.tmpWorkDir);
    j["data_dir"]                 = wideToJson(cfg.dataDirSetting);

    j["dry_run"]                    = cfg.dryRun;
    j["remove_empty_source_dirs"]   = cfg.removeEmptySourceDirs;
    j["organize_partial_seasons"]   = cfg.organizePartialSeasons;
    j["review_planned_changes"]     = cfg.reviewPlannedChanges;

    j["advanced"] = {
        { "split_titles",         cfg.matchSplitTitles },
        { "folder_series",        cfg.matchFolderSeries },
        { "folder_levels",        cfg.matchFolderLevels },
        { "raw_title_first",      cfg.matchRawTitleFirst },
        { "dupes_use_series",     cfg.dupesUseSeriesName },
        { "parse_folder_seasons", cfg.parseFolderSeasons },
        { "parse_movie_folders", cfg.parseMovieFolders },
        { "loose_season_dirs", cfg.looseSeasonDirs },
        { "tv_retry_unmatched", cfg.tvRetryUnmatched },
        { "prune_missing_source_rows", cfg.pruneMissingSourceRows },
        { "quarantine_unusable",  cfg.quarantineUnusable },
        { "quarantine_unrecognized", cfg.quarantineUnrecognized },
        { "quarantine_unparseable_names", cfg.quarantineUnparseable },
        { "quarantine_low_confidence", cfg.quarantineLowConfidence },
        { "verify_probe",         cfg.verifyProbeBeforeQuarantine },
        { "probe_timeout_seconds", cfg.probeTimeoutSeconds },
        { "probe_local_mb_per_second", cfg.probeLocalMBPerSecond },
        { "probe_share_mb_per_second", cfg.probeShareMBPerSecond },
        { "probe_margin_percent", cfg.probeMarginPercent },
        { "probe_spinup_seconds", cfg.probeSpinUpSeconds },
        { "quarantine_max_share_percent", cfg.quarantineMaxSharePercent },
        { "quarantine_wrong_audio_language", cfg.quarantineWrongAudioLanguage },
        { "language_accept_preferred_subs", cfg.languageAcceptPreferredSubs },
        { "language_flag_unknown_audio", cfg.languageFlagUnknownAudio },
        { "language_unknown_subs_are_missing", cfg.languageUnknownSubsAreMissing },
        { "language_match_alias_tags", cfg.languageMatchAliasTags },
        { "language_exempt_no_dialogue", cfg.languageExemptNoDialogue },
        { "language_silent_year_before", cfg.languageSilentYearBefore },
        { "plex_mark_curated", cfg.plexMarkCurated },
        { "plex_hash_files", cfg.plexHashFiles },
        { "plex_backfill_probe", cfg.plexBackfillProbe },
        { "plex_allow_jobs", cfg.plexAllowJobs },
        { "plex_compare_probe", cfg.plexCompareProbe },
        { "plex_rule_codec", cfg.plexRuleCodec },
        { "plex_rule_height", cfg.plexRuleHeight },
        { "plex_rule_audio", cfg.plexRuleAudio },
        { "plex_rule_subs", cfg.plexRuleSubs },
        { "plex_rule_anime", cfg.plexRuleAnime },
        { "plex_movie_height", cfg.plexMovieHeight },
        { "plex_tv_height", cfg.plexTvHeight },
        { "split_recognize_multi", cfg.splitRecognizeMulti },
        { "split_detect_cuts", cfg.splitDetectCuts },
        { "split_use_tvdb_runtimes", cfg.splitUseTvdbRuntimes },
        { "split_allow_estimated_cuts", cfg.splitAllowEstimatedCuts },
        { "split_black_seconds", cfg.splitBlackSeconds },
        { "split_black_pixel_percent", cfg.splitBlackPixelPercent },
        { "split_scan_window_seconds", cfg.splitScanWindowSeconds },
        { "split_scan_timeout_seconds", cfg.splitScanTimeoutSeconds },
        { "split_max_parts", cfg.splitMaxParts },
        { "split_encode_flagged", cfg.splitEncodeFlagged },
        { "split_encode_timeout_seconds", cfg.splitEncodeTimeoutSeconds },
        { "split_encode_passes", cfg.splitEncodePasses },
    };
    j["advanced"]["language_no_dialogue_titles"] = toJsonArray(cfg.languageNoDialogueTitles);

    j["use_llm_fallback"] = cfg.useLlmFallback;
    j["llm_base_url"]     = wideToJson(cfg.llmBaseUrl);
    j["llm_model"]        = wideToJson(cfg.llmModel);
    j["llm_timeout"]      = cfg.llmTimeoutSeconds;

    j["video_extensions"]             = toJsonArray(cfg.videoExtensions);
    j["unrecognized_media_extensions"]= toJsonArray(cfg.unrecognizedMediaExtensions);

    j["score_weight_height"]         = cfg.scoreWeightHeight;
    j["score_weight_bitrate_mbps"]   = cfg.scoreWeightBitrateMbps;
    j["score_bonus_preferred_audio"] = cfg.scoreBonusPreferredAudio;
    j["score_bonus_preferred_subs"]  = cfg.scoreBonusPreferredSubs;
    j["preferred_languages"]         = toJsonArray(cfg.preferredLanguages);

    j["junk_extensions"]   = toJsonArray(cfg.junkExtensions);
    j["junk_name_patterns"]= toJsonArray(cfg.junkNamePatterns);
    j["junk_filenames"]    = toJsonArray(cfg.junkFilenames);
    j["min_valid_file_size"] = cfg.minValidFileSize;

    j["max_name_length"]            = cfg.maxNameLength;
    j["max_path_length"]            = cfg.maxPathLength;
    j["name_shorten_keep_extension"]= cfg.nameShortenKeepExtension;
    j["normalize_paths"]            = cfg.normalizePaths;

    j["quarantine_reasons"]     = toJsonArray(cfg.quarantineReasons);
    j["tv_season_dir_template"] = wideToJson(cfg.tvSeasonDirTemplate);
    j["tv_episode_file_template"]= wideToJson(cfg.tvEpisodeFileTemplate);
    j["movie_dir_template"]     = wideToJson(cfg.movieDirTemplate);
    j["movie_file_template"]    = wideToJson(cfg.movieFileTemplate);
    j["unknown_episode_name"]   = wideToJson(cfg.unknownEpisodeName);

    // Window state. Only written when there is something to write: a config.json
    // that has never been touched by a GUI run stays as it was.
    j["log_height"] = cfg.logHeight;
    if (!cfg.gridViews.empty()) {
        json views = json::object();
        for (const auto& kv : cfg.gridViews) {
            json one = json::object();
            if (!kv.second.sortColumn.empty())
                one["sort_column"] = wideToJson(kv.second.sortColumn);
            one["sort_ascending"] = kv.second.sortAscending;
            json widths = json::object();
            for (const auto& w : kv.second.columnWidths)
                widths[utf8FromWide(w.first)] = w.second;
            one["column_widths"] = widths;
            views[utf8FromWide(kv.first)] = one;
        }
        j["grid_views"] = views;
    }

    return writeJsonFile(configPath(), j, errorOut);
}

bool ConfigManager::saveSecrets(const Config& cfg, std::wstring* errorOut) const {
    json j;
    j["TVDB_API_KEY"]      = wideToJson(cfg.tvdbApiKey);
    j["TVDB_PIN"]          = wideToJson(cfg.tvdbPin);
    j["TMDB_API_KEY"]      = wideToJson(cfg.tmdbApiKey);
    j["OPENROUTER_API_KEY"]= wideToJson(cfg.llmApiKey);
    j["_comment"] = "LOCAL secrets - keep this file out of version control. "
                    "Environment variables (TVDB_API_KEY, TMDB_API_KEY, "
                    "TVDB_PIN, OPENROUTER_API_KEY) take precedence.";
    return writeJsonFile(secretsPath(), j, errorOut);
}

void ConfigManager::finalize(Config& cfg) const {
    cfg.homeDir    = rootDir_;
    cfg.configFile = configPath();

    // `data_dir` when it is set, otherwise <home>\data. Everything below hangs off
    // that one folder, so a single Settings field moves the database, the logs,
    // the reports and both queues together.
    std::wstring data = cleanDir(cfg.dataDirSetting);
    if (data.empty() || data.find_first_not_of(L"\\/") == std::wstring::npos)
        data = joinDir(rootDir_, L"data");
    cfg.dataDir         = data;
    cfg.dbPath          = joinDir(data, L"media_inventory.db");
    cfg.logDirectory    = joinDir(data, L"logs");
    cfg.reportsDir      = joinDir(data, L"reports");
    cfg.reviewQueueJson = joinDir(data, L"review_queue.json");
    cfg.reviewQueueMd   = joinDir(data, L"review_queue.md");
    cfg.decisionsFile   = joinDir(data, L"decisions.json");
}

std::wstring ConfigManager::defaultHomeDir() {
    // An explicit override, so a scratch workspace (or a library on another
    // disk) can run against its own config, database and logs.
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(L"MEDIAORGANIZER_HOME", buf, 32768);
    if (n > 0 && n < 32768) {
        const std::wstring fromEnv = cleanDir(std::wstring(buf, n));
        if (!fromEnv.empty()) return fromEnv;
    }
    WCHAR appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))
        && appData[0])
        return std::wstring(appData) + L"\\MediaOrganizer";
    // No roaming application data (odd service context, or a Roaming profile on
    // a network share that is not up yet): stay with the exe.
    return exeDir();
}

int ConfigManager::copyUserFiles(const std::wstring& from, const std::wstring& to,
                                std::vector<std::wstring>* notes) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(from + L"\\config.json", ec)) return 0;   // nothing to bring over
    int copied = 0;

    auto copyFile = [&](const std::wstring& rel) {
        const std::wstring src = from + L"\\" + rel;
        if (!fs::exists(src, ec)) return;
        const fs::path dst(to + L"\\" + rel);
        fs::create_directories(dst.parent_path(), ec);
        fs::copy_file(fs::path(src), dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            if (notes) notes->push_back(L"  could not copy " + src + L": "
                                        + wideFromUtf8(ec.message()));
        } else {
            ++copied;
        }
    };

    copyFile(L"config.json");
    copyFile(L"config_local.json");
    if (fs::exists(from + L"\\data", ec)) {
        for (fs::recursive_directory_iterator it(from + L"\\data",
                                                fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::wstring rel = fs::relative(it->path(), from, ec).wstring();
            if (!rel.empty()) copyFile(rel);
        }
    }
    if (notes && copied)
        notes->push_back(L"  " + std::to_wstring(copied)
                         + L" file(s) copied. The originals are still in " + from
                         + L"; remove them once the new location looks right.");
    return copied;
}

ConfigManager::HomeSetup ConfigManager::prepareHome() {
    HomeSetup setup;
    setup.home = defaultHomeDir();
    namespace fs = std::filesystem;
    std::error_code ec;

    bool created = false;
    if (!fs::exists(setup.home, ec)) {
        fs::create_directories(setup.home, ec);
        if (ec) {
            setup.notes.push_back(L"Could not create the data folder " + setup.home
                                  + L": " + wideFromUtf8(ec.message())
                                  + L" - using the folder the program runs from instead.");
            setup.home = exeDir();
            return setup;
        }
        created = true;
        setup.notes.push_back(L"Created the data folder: " + setup.home);
    }

    // The first run of a release that moved these files (before 0.7.0 the config
    // and the whole data folder lived beside the exe). Bring the setup over rather
    // than leave the user with an empty inventory - but only when this folder was
    // just made, so a config.json deleted on purpose is not silently refilled.
    // Nothing beside the exe is touched, so the copy can be checked before the
    // original is removed.
    if (created) {
        const std::wstring legacy = exeDir();
        if (!iequals(legacy, setup.home)) {
            std::vector<std::wstring> notes;
            if (copyUserFiles(legacy, setup.home, &notes)) {
                setup.notes.push_back(L"First run: copying the configuration and "
                                      L"inventory from " + legacy + L" to " + setup.home);
                for (auto& n : notes) setup.notes.push_back(std::move(n));
            }
        }
    }
    return setup;
}

} // namespace mo
