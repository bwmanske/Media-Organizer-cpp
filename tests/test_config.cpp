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
    CHECK(cfg.removeEmptySourceDirs);
    CHECK(cfg.videoExtensions.count(L".mkv"));
    CHECK(cfg.junkExtensions.count(L".tmp"));
    CHECK(cfg.isKnownMediaExtension(L".mkv"));
    CHECK(cfg.isKnownMediaExtension(L".vob"));   // unrecognized-but-media
    CHECK(!cfg.isKnownMediaExtension(L".txt"));
    CHECK(cfg.isQuarantineReason(L"Duplicate"));
    CHECK(!cfg.isQuarantineReason(L"Bogus"));
    CHECK_W(cfg.dbPath, L"C:\\unused-root\\data\\media_inventory.db");
    CHECK_W(cfg.reviewQueueJson, L"C:\\unused-root\\data\\review_queue.json");
}

static void t_roundtrip() {
    BEGIN_TEST("config save/load round trip");
    // Make the secret precedence checks deterministic: clear any ambient
    // environment keys first, restore them at the end.
    const std::wstring prevTvdb = getEnvironmentSecret(L"TVDB_API_KEY");
    _putenv_s("TVDB_API_KEY", "");

    const fs::path tmp = fs::temp_directory_path() / (L"mo_cfg_" + nowReportStamp());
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
    const fs::path tmp = fs::temp_directory_path() / (L"mo_cfg2_" + nowReportStamp());
    fs::create_directories(tmp);
    std::ofstream(tmp / "config.json", std::ios::binary) << "{ this is not json";
    ConfigManager mgr(tmp.wstring());
    std::wstring err;
    mgr.load(&err);
    CHECK(!err.empty());
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void tests_config() {
    t_defaults_and_finalize();
    t_roundtrip();
    t_broken_json();
}
