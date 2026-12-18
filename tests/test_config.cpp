#include "harness.h"
#include "core/Config.h"
#include "core/PathSafety.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace mo;
namespace fs = std::filesystem;

static void t_defaults_and_finalize() {
    BEGIN_TEST("config defaults");
    ConfigManager mgr(L"C:\\unused-root");
    Config cfg = mgr.load();
    CHECK(cfg.dryRun);                       // safe default
    CHECK(cfg.normalizePaths);               // one spelling per library path
    CHECK(cfg.removeEmptySourceDirs);
    CHECK(cfg.videoExtensions.count(L".mkv"));
    CHECK(cfg.junkExtensions.count(L".tmp"));
    CHECK(cfg.isKnownMediaExtension(L".mkv"));
    CHECK(cfg.isKnownMediaExtension(L".vob"));   // unrecognized-but-media
    CHECK(!cfg.isKnownMediaExtension(L".txt"));
    CHECK(cfg.isQuarantineReason(L"Duplicate"));
    CHECK(!cfg.isQuarantineReason(L"Bogus"));
    // The two encoder presets the Encoding dialog prepopulates from: the movie one
    // is a separate name because a movie part wants a different height target.
    CHECK_W(cfg.splitPreset, L"BHP-720p");
    CHECK_W(cfg.splitMoviePreset, L"BHP-1080p");
    CHECK_W(cfg.dbPath, L"C:\\unused-root\\data\\media_inventory.db");
    CHECK_W(cfg.reviewQueueJson, L"C:\\unused-root\\data\\review_queue.json");
}

static void t_roundtrip() {
    BEGIN_TEST("config save/load round trip");
    // Make the secret precedence checks deterministic: clear any ambient
    // environment keys first, restore them at the end.
    const std::wstring prevTvdb = getEnvironmentSecret(L"TVDB_API_KEY");
    _putenv_s("TVDB_API_KEY", "");

    const fs::path tmp = scratchDir(L"mo_cfg_");
    fs::create_directories(tmp);
    ConfigManager mgr(tmp.wstring());

    Config cfg;
    cfg.sourceDrives = { L"Q:\\Video", L"H:\\Media" };
    cfg.tvDestinationRoot = L"H:\\TV";
    cfg.movieDestinationRoot = L"H:\\Movies";
    cfg.dryRun = false;
    cfg.organizePartialSeasons = true;
    cfg.minValidFileSize = 4096;
    cfg.junkNamePatterns.push_back(L"bonus");
    cfg.tvSeasonDirTemplate = L"{show} ({year}) S{season:02d}";
    cfg.matchRawTitleFirst = true;
    cfg.matchFolderLevels = 3;
    cfg.matchFolderSeries = false;
    cfg.normalizePaths = false;         // File > Settings > Job limits: paths kept verbatim
    cfg.splitPreset = L"BHP-720p";
    cfg.splitMoviePreset = L"BHP 1080p Movie";
    cfg.splitHandBrakeDir = L"C:\\Program Files\\HandBrake";
    CHECK(mgr.save(cfg));

    const Config back = mgr.load();
    CHECK(back.sourceDrives.size() == 2);
    CHECK_W(back.sourceDrives[0], L"Q:\\Video");
    CHECK_W(back.tvDestinationRoot, L"H:\\TV");
    CHECK(!back.dryRun);
    CHECK(back.organizePartialSeasons);
    CHECK(back.minValidFileSize == 4096);
    CHECK(back.junkNamePatterns.size() == 8); // default 7 + "bonus"
    CHECK_W(back.tvSeasonDirTemplate, L"{show} ({year}) S{season:02d}");
    CHECK(back.matchRawTitleFirst);
    CHECK(back.matchFolderLevels == 3);
    CHECK(!back.matchFolderSeries);
    CHECK(!back.normalizePaths);
    // A preset name is free text with spaces in it, and the movie one is a
    // separate key from the TV one.
    CHECK_W(back.splitPreset, L"BHP-720p");
    CHECK_W(back.splitMoviePreset, L"BHP 1080p Movie");
    CHECK(back.splitMoviePreset != back.splitPreset);
    // The encoder is a folder, and a folder named with a space in it survives.
    CHECK_W(back.splitHandBrakeDir, L"C:\\Program Files\\HandBrake");
    CHECK_W(back.dbPath, tmp.wstring() + L"\\data\\media_inventory.db");

    // Secrets file is separate and gitignored.
    Config secret;
    secret.tvdbApiKey = L"tvdb-key";
    secret.tvdbPin = L"1234";
    CHECK(mgr.saveSecrets(secret));
    const Config withSecrets = mgr.load();
    CHECK_W(withSecrets.tvdbApiKey, L"tvdb-key");
    CHECK_W(withSecrets.tvdbPin, L"1234");

    // Environment overrides config_local.json.
    _putenv_s("TVDB_API_KEY", "env-wins");
    const Config envCfg = mgr.load();
    CHECK_W(envCfg.tvdbApiKey, L"env-wins");
    _putenv_s("TVDB_API_KEY", prevTvdb.empty() ? "" : utf8FromWide(prevTvdb).c_str());

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_broken_json() {
    BEGIN_TEST("config broken JSON reports error");
    const fs::path tmp = scratchDir(L"mo_cfg2_");
    fs::create_directories(tmp);
    std::ofstream(tmp / "config.json", std::ios::binary) << "{ this is not json";
    ConfigManager mgr(tmp.wstring());
    std::wstring err;
    mgr.load(&err);
    CHECK(!err.empty());
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_utf8_bom() {
    BEGIN_TEST("config: a UTF-8 byte-order mark is tolerated");
    const fs::path tmp = scratchDir(L"mo_cfg2b_");
    fs::create_directories(tmp);
    // Notepad and PowerShell both like to add one. It used to mean "empty config
    // with no explanation".
    std::ofstream(tmp / "config.json", std::ios::binary)
        << "\xEF\xBB\xBF" << R"({ "dry_run": false, "quarantine_dir": "Q:\\Junk" })";
    ConfigManager mgr(tmp.wstring());
    std::wstring err;
    const Config cfg = mgr.load(&err);
    CHECK(err.empty());
    CHECK(cfg.quarantineDir == L"Q:\\Junk");
    CHECK(!cfg.dryRun);
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

// The encoder lives in a folder now, not at a path to an executable (0.20.0 and
// earlier named the file). Reading an old file has to mean the same encoder.
static void t_legacy_encoder_folder() {
    BEGIN_TEST("config: the encoder's folder, and the old executable path");
    const fs::path tmp = scratchDir(L"mo_cfg_encoder_");
    fs::create_directories(tmp);
    ConfigManager mgr(tmp.wstring());

    // A path ending in .exe becomes the folder it is in.
    std::ofstream(tmp / "config.json", std::ios::binary)
        << R"({ "split_handbrake_path": "C:\\Program Files\\HandBrake\\HandBrakeCLI.exe" })";
    CHECK_W(mgr.load().splitHandBrakeDir, L"C:\\Program Files\\HandBrake");

    // A value that was already a folder is taken as it stands, and the new key wins
    // when a file carries both spellings.
    std::ofstream(tmp / "config.json", std::ios::binary)
        << R"({ "split_handbrake_path": "D:\\Tools\\HandBrake", )"
        << R"("split_handbrake_dir": "E:\\Portable\\HandBrake" })";
    CHECK_W(mgr.load().splitHandBrakeDir, L"E:\\Portable\\HandBrake");

    std::ofstream(tmp / "config.json", std::ios::binary)
        << R"({ "split_handbrake_path": "D:\\Tools\\HandBrake" })";
    CHECK_W(mgr.load().splitHandBrakeDir, L"D:\\Tools\\HandBrake");

    // And a save writes the folder key only: the old name is not kept alive, so the
    // file says the same thing whichever spelling it started with.
    CHECK(mgr.save(mgr.load()));
    std::string saved;
    {
        std::ifstream in(tmp / "config.json", std::ios::binary);
        saved.assign((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    }
    CHECK(saved.find("split_handbrake_path") == std::string::npos);
    CHECK(saved.find("split_handbrake_dir") != std::string::npos);

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_advanced_section() {
    BEGIN_TEST("config: advanced switches (nested + flat keys)");
    const fs::path tmp = scratchDir(L"mo_cfg3_");
    fs::create_directories(tmp);
    {
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "split_titles": false, "folder_levels": 4,)"
               R"( "raw_title_first": true } })";
        ConfigManager mgr(tmp.wstring());
        const Config cfg = mgr.load();
        CHECK(!cfg.matchSplitTitles);
        CHECK(cfg.matchFolderSeries);          // untouched default
        CHECK(cfg.matchFolderLevels == 4);
        CHECK(cfg.matchRawTitleFirst);
    }
    {
        // The same keys are accepted at the top level, for a hand-edited file.
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "dupes_use_series": false, "parse_folder_seasons": false,)"
               R"( "loose_season_dirs": false })";
        ConfigManager mgr(tmp.wstring());
        const Config cfg = mgr.load();
        CHECK(!cfg.dupesUseSeriesName);
        CHECK(!cfg.parseFolderSeasons);
        CHECK(!cfg.looseSeasonDirs);
        CHECK(ConfigManager(tmp.wstring()).load().looseSeasonDirs ==
              false);   // flat form reaches the nested accessor too
    }
    {
        // Retrying the tv job's own metadata failures is opt-in.
        std::error_code ec;
        fs::remove(tmp / "config.json", ec);
        CHECK(!ConfigManager(tmp.wstring()).load().tvRetryUnmatched);
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "tv_retry_unmatched": true } })";
        CHECK(ConfigManager(tmp.wstring()).load().tvRetryUnmatched);
        Config cfg;
        cfg.tvRetryUnmatched = true;
        CHECK(ConfigManager(tmp.wstring()).save(cfg));
        CHECK(ConfigManager(tmp.wstring()).load().tvRetryUnmatched);
    }
    {
        // Forgetting rows for a source that left the source list: off by default,
        // because it deletes the app's memory of files it was never told about.
        std::error_code ec;
        fs::remove(tmp / "config.json", ec);
        CHECK(!ConfigManager(tmp.wstring()).load().pruneMissingSourceRows);
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "prune_missing_source_rows": true } })";
        CHECK(ConfigManager(tmp.wstring()).load().pruneMissingSourceRows);
        Config cfg;
        cfg.pruneMissingSourceRows = true;
        CHECK(ConfigManager(tmp.wstring()).save(cfg));
        CHECK(ConfigManager(tmp.wstring()).load().pruneMissingSourceRows);
    }
    {
        // Loose season-directory matching: on by default, and it survives a save.
        std::error_code ec;
        fs::remove(tmp / "config.json", ec);
        CHECK(ConfigManager(tmp.wstring()).load().looseSeasonDirs);
        Config cfg;
        cfg.looseSeasonDirs = false;
        CHECK(ConfigManager(tmp.wstring()).save(cfg));
        CHECK(!ConfigManager(tmp.wstring()).load().looseSeasonDirs);
    }
    {
        // Quarantine rules: defaults are conservative, and the share cap is
        // clamped to a percentage.
        const Config def = ConfigManager(tmp.wstring()).load();
        CHECK(def.quarantineUnusable);
        CHECK(def.quarantineUnparseable);
        CHECK(def.quarantineLowConfidence);
        CHECK(!def.quarantineUnrecognized);
        CHECK(def.verifyProbeBeforeQuarantine);
        CHECK(def.quarantineMaxSharePercent == 25);
        // The probe allowance: a floor of three minutes, a local disk measured at
        // 60 MB/s, a share at 30 MB/s whatever the wire speed, a quarter for a slow
        // moment, half a minute for a spindle to come up.
        CHECK(def.probeTimeoutSeconds == 180);
        CHECK(def.probeLocalMBPerSecond == 60);
        CHECK(def.probeShareMBPerSecond == 30);
        CHECK(def.probeMarginPercent == 25);
        CHECK(def.probeSpinUpSeconds == 30);

        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "quarantine_unusable": false,)"
               R"( "quarantine_unrecognized": true, "quarantine_unparseable_names": false,)"
               R"( "quarantine_low_confidence": false, "verify_probe": false,)"
               R"( "quarantine_max_share_percent": 150, "probe_timeout_seconds": 45,)"
               R"( "probe_local_mb_per_second": 110, "probe_share_mb_per_second": 12,)"
               R"( "probe_margin_percent": 40, "probe_spinup_seconds": 90 } })";
        const Config on = ConfigManager(tmp.wstring()).load();
        CHECK(!on.quarantineUnusable);
        CHECK(on.quarantineUnrecognized);
        CHECK(!on.quarantineUnparseable);
        CHECK(!on.quarantineLowConfidence);
        CHECK(!on.verifyProbeBeforeQuarantine);
        CHECK(on.quarantineMaxSharePercent == 100);
        CHECK(on.probeTimeoutSeconds == 45);
        CHECK(on.probeLocalMBPerSecond == 110);
        CHECK(on.probeShareMBPerSecond == 12);
        CHECK(on.probeMarginPercent == 40);
        CHECK(on.probeSpinUpSeconds == 90);

        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "quarantine_max_share_percent": -5 } })";
        CHECK(ConfigManager(tmp.wstring()).load().quarantineMaxSharePercent == 0);

        // The probe floor has a lower bound: with no time allowed, every file on a
        // slow share would come back unreadable. Its upper bound is a day, past
        // which a probe is stuck rather than slow.
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "probe_timeout_seconds": 0 } })";
        CHECK(ConfigManager(tmp.wstring()).load().probeTimeoutSeconds == 5);
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "probe_timeout_seconds": 999999 } })";
        CHECK(ConfigManager(tmp.wstring()).load().probeTimeoutSeconds == 86400);
        // A read rate of zero would mean "read it forever"; a negative margin
        // would make the allowance shorter than the plain read time.
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "probe_local_mb_per_second": 0,)"
               R"( "probe_share_mb_per_second": -1, "probe_margin_percent": -20,)"
               R"( "probe_spinup_seconds": -30 } })";
        {
            const Config bad = ConfigManager(tmp.wstring()).load();
            CHECK(bad.probeLocalMBPerSecond == 1);
            CHECK(bad.probeShareMBPerSecond == 1);
            CHECK(bad.probeMarginPercent == 0);
            CHECK(bad.probeSpinUpSeconds == 0);
        }

        // And they survive a save/load round trip.
        Config cfg;
        cfg.quarantineUnrecognized = true;
        cfg.quarantineUnparseable = false;
        cfg.quarantineMaxSharePercent = 10;
        cfg.probeTimeoutSeconds = 30;
        cfg.probeLocalMBPerSecond = 45;
        cfg.probeShareMBPerSecond = 22;
        cfg.probeMarginPercent = 60;
        cfg.probeSpinUpSeconds = 45;
        CHECK(ConfigManager(tmp.wstring()).save(cfg));
        const Config back = ConfigManager(tmp.wstring()).load();
        CHECK(back.quarantineUnrecognized);
        CHECK(!back.quarantineUnparseable);
        CHECK(back.quarantineMaxSharePercent == 10);
        CHECK(back.probeTimeoutSeconds == 30);
        CHECK(back.probeLocalMBPerSecond == 45);
        CHECK(back.probeShareMBPerSecond == 22);
        CHECK(back.probeMarginPercent == 60);
        CHECK(back.probeSpinUpSeconds == 45);
    }
    {
        // The language rule: off by default, every sub-switch on by default.
        const Config def = ConfigManager(tmp.wstring()).load();
        CHECK(!def.quarantineWrongAudioLanguage);
        CHECK(def.languageAcceptPreferredSubs);
        CHECK(!def.languageFlagUnknownAudio);
        CHECK(def.languageUnknownSubsAreMissing);
        CHECK(def.languageMatchAliasTags);

        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "quarantine_wrong_audio_language": true,)"
               R"( "language_accept_preferred_subs": false,)"
               R"( "language_flag_unknown_audio": true,)"
               R"( "language_unknown_subs_are_missing": false,)"
               R"( "language_match_alias_tags": false,)"
               R"( "language_exempt_no_dialogue": false,)"
               R"( "language_silent_year_before": 1950,)"
               R"( "language_no_dialogue_titles": ["Red Turtle", "koyaanisq*"] } })";
        const Config lang = ConfigManager(tmp.wstring()).load();
        CHECK(lang.quarantineWrongAudioLanguage);
        CHECK(!lang.languageAcceptPreferredSubs);
        CHECK(lang.languageFlagUnknownAudio);
        CHECK(!lang.languageUnknownSubsAreMissing);
        CHECK(!lang.languageMatchAliasTags);
        CHECK(!lang.languageExemptNoDialogue);
        CHECK(lang.languageSilentYearBefore == 1950);
        CHECK(lang.languageNoDialogueTitles.size() == 2);
        CHECK(lang.languageNoDialogueTitles[0] == L"Red Turtle");

        // The no-dialogue exception is on by default, with the silent-era
        // cutoff set and no titles listed (only the user knows those).
        CHECK(def.languageExemptNoDialogue);
        CHECK(def.languageSilentYearBefore == 1931);
        CHECK(def.languageNoDialogueTitles.empty());
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "advanced": { "language_silent_year_before": 30000 } })";
        CHECK(ConfigManager(tmp.wstring()).load().languageSilentYearBefore == 9999);
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "language_no_dialogue_titles": ["the red turtle"] })";
        CHECK(ConfigManager(tmp.wstring()).load().languageNoDialogueTitles.size() == 1);

        // Flat, hand-edited form still works, and the reason the rule files
        // under is part of the default list.
        std::ofstream(tmp / "config.json", std::ios::binary)
            << R"({ "quarantine_wrong_audio_language": true })";
        const Config flat = ConfigManager(tmp.wstring()).load();
        CHECK(flat.quarantineWrongAudioLanguage);
        CHECK(def.isQuarantineReason(L"Wrong language"));

        Config cfg;
        cfg.quarantineWrongAudioLanguage = true;
        cfg.languageFlagUnknownAudio = true;
        cfg.languageSilentYearBefore = 1940;
        cfg.languageNoDialogueTitles = { L"Red Turtle", L"koyaanisq*" };
        CHECK(ConfigManager(tmp.wstring()).save(cfg));
        const Config rt = ConfigManager(tmp.wstring()).load();
        CHECK(rt.quarantineWrongAudioLanguage);
        CHECK(rt.languageFlagUnknownAudio);
        CHECK(rt.languageAcceptPreferredSubs);
        CHECK(rt.languageExemptNoDialogue);
        CHECK(rt.languageSilentYearBefore == 1940);
        CHECK(rt.languageNoDialogueTitles.size() == 2);
        CHECK(rt.languageNoDialogueTitles[1] == L"koyaanisq*");
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_home_and_data_dir() {
    BEGIN_TEST("home folder, data_dir, and moving the files");
    // prepareHome() is not exercised here on purpose: its first-run copy reads the
    // folder this test binary runs from, which on a developer machine holds a real
    // config and a real multi-gigabyte data folder. copyUserFiles() is the part
    // with the logic, and the migration itself is checked by running the program.
    const fs::path tmp = scratchDir(L"mo_home_");
    const fs::path legacy = tmp / L"beside-exe";
    const fs::path home = tmp / L"appdata";
    fs::create_directories(legacy / L"data" / L"logs");
    std::ofstream(legacy / "config.json", std::ios::binary)
        << R"({ "source_drives": ["Q:\\Video"], "dry_run": false })";
    std::ofstream(legacy / "config_local.json", std::ios::binary)
        << R"({ "tvdb_api_key": "copied-key" })";
    std::ofstream(legacy / "data" / "media_inventory.db", std::ios::binary) << "db";
    std::ofstream(legacy / "data" / "logs" / "run.log", std::ios::binary) << "log";

    // A release that moved these files brings the old layout with it, and leaves
    // the original in place to be checked.
    std::vector<std::wstring> notes;
    CHECK(ConfigManager::copyUserFiles(legacy.wstring(), home.wstring(), &notes) == 4);
    CHECK(fs::exists(home / "config.json"));
    CHECK(fs::exists(home / "config_local.json"));
    CHECK(fs::exists(home / "data" / "media_inventory.db"));
    CHECK(fs::exists(home / "data" / "logs" / "run.log"));
    CHECK(fs::exists(legacy / "data" / "logs" / "run.log"));   // nothing removed
    CHECK(!notes.empty());
    // A folder with no config.json has nothing to bring over.
    fs::create_directories(tmp / L"empty");
    CHECK(ConfigManager::copyUserFiles((tmp / L"empty").wstring(),
                                       (tmp / L"other").wstring()) == 0);
    CHECK(!fs::exists(tmp / L"other"));

    // Read from the new folder and everything hangs off it: the database, the logs
    // and the config file all belong to the home, not to the exe.
    const Config moved = ConfigManager(home.wstring()).load();
    CHECK_W(moved.homeDir, home.wstring());
    CHECK_W(moved.configFile, (home / "config.json").wstring());
    CHECK_W(moved.dbPath, (home / L"data" / L"media_inventory.db").wstring());
    CHECK_W(moved.logDirectory, (home / L"data" / L"logs").wstring());
    CHECK_W(moved.decisionsFile, (home / L"data" / L"decisions.json").wstring());
    CHECK(moved.sourceDrives.size() == 1);
    CHECK(!moved.dryRun);

    // data_dir moves the working files on their own, and the config file stays put.
    Config cfg;
    cfg.dataDirSetting = L"D:\\mo-data\\";
    CHECK(ConfigManager(home.wstring()).save(cfg));
    const Config moved2 = ConfigManager(home.wstring()).load();
    CHECK_W(moved2.dataDir, L"D:\\mo-data");
    CHECK_W(moved2.dbPath, L"D:\\mo-data\\media_inventory.db");
    CHECK_W(moved2.reportsDir, L"D:\\mo-data\\reports");
    CHECK_W(moved2.reviewQueueMd, L"D:\\mo-data\\review_queue.md");
    CHECK_W(moved2.configFile, (home / "config.json").wstring());
    CHECK(fs::exists(home / "config.json"));

    // Empty means "<home>\data", so the folder follows the home. A blank or a bare
    // separator is treated the same way rather than making every path relative.
    Config plain;
    CHECK(ConfigManager(home.wstring()).save(plain));
    const Config def = ConfigManager(home.wstring()).load();
    CHECK(def.dataDirSetting.empty());
    CHECK_W(def.dataDir, (home / L"data").wstring());
    std::ofstream(home / "config.json", std::ios::binary)
        << R"({ "data_dir": "   " })";
    CHECK_W(ConfigManager(home.wstring()).load().dataDir, (home / L"data").wstring());
    std::ofstream(home / "config.json", std::ios::binary)
        << R"({ "data_dir": "\\" })";
    CHECK_W(ConfigManager(home.wstring()).load().dataDir, (home / L"data").wstring());

    // The home can be pointed elsewhere by environment, which is how a scratch
    // workspace runs against its own config, database and logs. A trailing
    // separator is not part of the answer.
    const std::wstring prevHome = getEnvironmentSecret(L"MEDIAORGANIZER_HOME");
    _putenv_s("MEDIAORGANIZER_HOME", utf8FromWide((tmp / L"envhome")
                                                  .wstring() + L"\\").c_str());
    CHECK_W(ConfigManager::defaultHomeDir(), (tmp / L"envhome").wstring());
    // With nothing set, the default is the roaming application-data folder.
    _putenv_s("MEDIAORGANIZER_HOME", "");
    CHECK(containsCi(ConfigManager::defaultHomeDir(), L"MediaOrganizer"));
    CHECK(!ConfigManager::defaultHomeDir().empty());
    _putenv_s("MEDIAORGANIZER_HOME", utf8FromWide(prevHome).c_str());

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

static void t_window_state() {
    BEGIN_TEST("window state (grid views, log height)");
    const fs::path tmp = scratchDir(L"mo_win_");
    fs::create_directories(tmp);
    ConfigManager mgr(tmp.wstring());

    // Defaults: the GUI's own starting height, and no remembered views.
    Config fresh = mgr.load();
    CHECK(fresh.logHeight == 130);
    CHECK(fresh.gridViews.empty());

    Config cfg;
    cfg.logHeight = 300;
    GridView tv;
    tv.sortColumn = L"file";
    tv.sortAscending = false;
    tv.columnWidths = { { L"action", 86 }, { L"file", 584 } };
    cfg.gridViews[L"tv"] = tv;
    GridView dash;
    dash.sortColumn = L"count";
    cfg.gridViews[L"dashboard"] = dash;
    std::wstring err;
    CHECK(mgr.save(cfg, &err));

    Config back = mgr.load();
    CHECK(back.logHeight == 300);
    CHECK(back.gridViews.size() == 2);
    CHECK(back.gridViews[L"tv"].sortColumn == L"file");
    CHECK(!back.gridViews[L"tv"].sortAscending);
    CHECK(back.gridViews[L"tv"].columnWidths[L"action"] == 86);
    CHECK(back.gridViews[L"tv"].columnWidths[L"file"] == 584);
    // A view that only remembers a sort keeps the direction default.
    CHECK(back.gridViews[L"dashboard"].sortColumn == L"count");
    CHECK(back.gridViews[L"dashboard"].sortAscending);
    CHECK(back.gridViews[L"dashboard"].columnWidths.empty());

    // Junk in those keys is ignored rather than fatal: the GUI defaults are safer
    // than anything a hand-edit can produce.
    std::ofstream(tmp / L"config.json", std::ios::binary)
        << R"({"log_height": "tall",
              "grid_views": { "tv": "not an object",
                              "movies": { "sort_column": 7, "column_widths": {"file": "wide", "to": 400} } }})";
    Config junk = mgr.load();
    CHECK(junk.logHeight == 130);
    CHECK(junk.gridViews.size() == 1);
    CHECK(junk.gridViews[L"movies"].sortColumn.empty());
    CHECK(junk.gridViews[L"movies"].columnWidths.size() == 1);
    CHECK(junk.gridViews[L"movies"].columnWidths[L"to"] == 400);

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_config() {
    t_defaults_and_finalize();
    t_roundtrip();
    t_legacy_encoder_folder();
    t_advanced_section();
    t_broken_json();
    t_utf8_bom();
    t_window_state();
    t_home_and_data_dir();
}
