# Porting Notes

Everything in `src/core` except a handful of seams is standard C++17
(`std::filesystem`, `std::regex`, SQLite, nlohmann/json, the
self-contained SHA-256). The seams a port must replace:

| Windows facility | Used for | Portable replacement |
|---|---|---|
| Win32 + GDI+ (`src/gui/*`) | the GUI | any toolkit implementing `specs/gui.md` |
| `wWinMain`, `AttachConsole`, `CommandLineToArgvW` (`src/main.cpp`) | entry + CLI console attach | normal `main`, argv |
| WinHTTP (`src/core/Http.cpp`) | HTTPS GET/POST | libcurl, Boost.Beast, etc. — only `getJson`/`postJson` with headers are needed by TVDB/TMDB/LLM clients |
| `\\?\` long-path prefix (`PathSafety`) | paths > 260 chars | drop on POSIX; keep the shortening rules anyway |
| `WNetAddConnection2W` / `WNetCancelConnection2W` (`SplitEncode`) | giving an external tool that cannot open a long UNC path a short spelling of the same file | a bind mount, a symlink, or a temporary working directory; the rule that matters is in the spec (shorten the path the tool is given, and undo it afterwards), not the API |
| `CreateProcessW` + `GetExitCodeProcess` (`RunTool`) | running ffprobe/ffmpeg/HandBrakeCLI, with a timeout and a cancel that kills the child | `fork`/`exec` + `kill`; keep the two-second poll, because the point is that Cancel reaches a tool that is still running |
| `sanitizeWindowsName` | name legality | keep as-is for library portability even on POSIX |
| `_putenv_s` (tests) | secret isolation | `setenv`/`unsetenv` |
| `std::wstring` UTF-16 paths | Unicode safety everywhere | UTF-8 `std::string` on POSIX is equivalent since all I/O goes through `std::filesystem` |

Platform behavior to re-check on the target:

- **Case sensitivity**: uniqueness of `file_path` and collision
  suffixing assume case-insensitive filesystems (Windows/macOS). On
  Linux, treat paths as case-sensitive and adjust the dedupe key.
- **Executable lookup**: `ffprobe` is invoked by name via PATH — the
  same works on POSIX.
- **Hidden/system files**: junk list already covers `.ds_store`,
  `.trash`, `recycler`; add `Thumbs.db` equivalents as desired.
- **Secrets**: env-var names are unchanged
  (`TVDB_API_KEY`, `TVDB_PIN`, `TMDB_API_KEY`, `OPENROUTER_API_KEY`).
- **DPI/scaling**: GUI spec is in logical pixels.

The database file, JSON artifacts (`reports/`, `review_queue.*`,
`decisions.json`), and log format are plain files with identical layout
on every platform, so a port can reuse existing data directories
as-is.

Suggested CMake split (mirrors this build): `mo_core` (static lib, no
GUI dependency, buildable headless), GUI executable, `mo_tests` +
CTest — `-DMO_BUILD_GUI=OFF` already builds core+tests today.
