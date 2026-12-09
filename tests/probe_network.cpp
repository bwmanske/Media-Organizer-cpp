// tests/probe_network.cpp - manual live-endpoint probe for the three network
// integrations. NOT part of ctest: it needs real keys and real internet access.
//
// This exists because the HTTP layer's worst failure mode is silent: passing a
// zero buffer size to WinHttpQueryHeaders made every status-code query fail,
// so HttpResponse::status stayed 0 on *successful* responses. ok() requires a
// 2xx status, which turned TVDB login, every TMDB lookup and the LLM fallback
// into "no match"/"unreachable" with no error text anywhere. A unit test
// cannot see that; this probe can.
//
// Build (Debug CRT must match mo_core.lib) - see docs/tests.md:
//   cl /MDd /Od /D_DEBUG /std:c++17 /utf-8 /EHsc /Isrc /Ithird_party ^
//      tests\probe_network.cpp build\Debug\mo_core.lib winhttp.lib ^
//      /Fe:build\Debug\probe_network.exe
// Run it next to the app so it reads the same config.json / config_local.json:
//   build\Debug\probe_network.exe [rootDir]

#include <windows.h>

#include <iostream>
#include <string>

#include "core/Config.h"
#include "core/Database.h"
#include "core/LlmClient.h"
#include "core/TmdbClient.h"
#include "core/TvdbClient.h"

using namespace mo;

namespace {

int failures = 0;

void report(const wchar_t* what, bool pass, const std::wstring& detail) {
    std::wcout << (pass ? L"  PASS  " : L"  FAIL  ") << what << L": " << detail << L"\n";
    if (!pass) ++failures;
}

std::wstring exeDir() {
    wchar_t buf[32768];
    GetModuleFileNameW(nullptr, buf, 32768);
    std::wstring p = buf;
    const size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring(L".") : p.substr(0, slash);
}

std::wstring keyState(const std::wstring& v) {
    return v.empty() ? L"MISSING" : L"set";
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    // Same home the app uses, so the probe reports the key state the app sees.
    const std::wstring root = argc > 1 ? argv[1] : ConfigManager::defaultHomeDir();
    ConfigManager cm(root);
    Config cfg = cm.load();
    // The probe checks reachability, not the user's checkbox.
    cfg.useLlmFallback = true;

    std::wcout << L"root: " << root << L"\n";
    std::wcout << L"keys: TVDB=" << keyState(cfg.tvdbApiKey)
               << L" TMDB=" << keyState(cfg.tmdbApiKey)
               << L" OPENROUTER=" << keyState(cfg.llmApiKey) << L"\n";

    Database db;
    std::wstring err;
    if (!db.open(cfg.dbPath, &err)) {
        std::wcout << L"FAIL: cannot open " << cfg.dbPath << L": " << err << L"\n";
        return 2;
    }

    // 1. TVDB: login is lazy, so a lookup exercises login + search + match.
    // Match alone is not enough: the v4 payload serialises ids as strings, and
    // reading tvdb_id as a JSON number left id=0 while the name still matched,
    // which silently broke the episode/translation lookups downstream. So the
    // probe also requires a usable series id and a non-empty season map.
    {
        mo::TvdbClient tvdb(cfg, db);
        const auto info = tvdb.lookupSeries(L"Futurama", 1999);
        const bool usable = info.matched && info.tvdbId > 0 && !info.seasonCounts.empty();
        std::wstring detail;
        if (info.matched)
            detail = L"matched '" + info.name + L"' id=" + std::to_wstring(info.tvdbId) +
                     L" seasons=" + std::to_wstring(info.seasonCounts.size()) +
                     L" episodes=" + std::to_wstring(info.episodesMap.size());
        else if (!info.candidates.empty())
            detail = L"connected, no strict match; top candidate '" + info.candidates[0] + L"'";
        else
            detail = tvdb.lastError().empty() ? L"no answer" : tvdb.lastError();
        report(L"TVDB lookup", usable, detail);
    }

    // 2. TMDB.
    {
        mo::TmdbClient tmdb(cfg);
        const auto m = tmdb.searchMovie(L"The Matrix", 1999);
        std::wstring detail = m.tmdbId
            ? L"matched '" + m.title + L"' id=" + std::to_wstring(m.tmdbId)
            : (tmdb.lastError().empty() ? L"no answer" : tmdb.lastError());
        report(L"TMDB lookup", m.tmdbId != 0, detail);
    }

    // 3. LLM endpoint (reachability probe only, no completion request).
    {
        mo::LlmClient llm(cfg);
        const bool ok = llm.available();
        report(L"LLM reachability", ok,
               ok ? L"endpoint answered " + cfg.llmBaseUrl : llm.lastError());
    }

    db.close();
    std::wcout << (failures == 0 ? L"\nall network integrations reachable\n"
                                 : L"\nFAILED integrations: " + std::to_wstring(failures) + L"\n")
               << L"status 0 in any line means the HTTP layer is broken, not the keys\n";
    return failures == 0 ? 0 : 1;
}
