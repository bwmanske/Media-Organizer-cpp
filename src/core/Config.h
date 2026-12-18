// src/core/Config.h - user configuration (config.json + gitignored secrets)
//
// Mirrors the Python config.py / config_local.py split:
//   config.json        - paths, flags, rules (safe to commit)
//   config_local.json  - API keys (gitignored)
//   environment        - TVDB_API_KEY / TVDB_PIN / TMDB_API_KEY / OPENROUTER_API_KEY
//                        always win over config_local.json
#pragma once

#include "core/common.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace mo {

// One tab's grid as the window left it: which column it was sorted by (by name,
// so a column that no longer exists is simply ignored), in which direction, and
// the column widths the user dragged. The GUI writes these back to config.json
// when they change - they are window state, not library state, and they are what
// makes a 4,000-row plan come back in the order you left it.
struct GridView {
    std::wstring sortColumn;                  // empty = the order the job built
    bool sortAscending = true;
    std::map<std::wstring, int> columnWidths; // column title -> width in pixels
};

struct Config {
    // --- 1. Drive & folder paths ------------------------------------------
    std::vector<std::wstring> sourceDrives;
    std::wstring tvDestinationRoot;
    std::wstring movieDestinationRoot;
    std::wstring quarantineDir;
    std::wstring tmpWorkDir;

    // --- 1b. Where the program's own files live ------------------------------
    // The data folder holds the inventory database, logs, reports, the review
    // queue and the decisions file. Empty means "<home>\data"; set it to keep
    // those somewhere else (the config file itself always stays in the home).
    // Exposed in the GUI as "Data folder", and a change there takes effect on the
    // next run, because the database is opened at startup.
    std::wstring dataDirSetting;

    // --- 1c. Plex library drives (already-curated content) ------------------
    // Scanned like any other source, but every row found under one of these
    // roots is marked curated in media_files.source_kind, and the Plex
    // comparison treats those rows as the incumbent copy of a title.
    std::vector<std::wstring> plexDrives;

    // --- 2. Execution & safety flags ---------------------------------------
    bool dryRun = true;
    bool removeEmptySourceDirs = true;
    bool organizePartialSeasons = false;
    // An apply run stages the changes it wants to make so they can be reviewed -
    // the Cleanup / Duplicates / TV / Movies / Quarantine tabs list them, a row
    // can be excluded, and only a release touches the library. Switched off, an
    // apply run releases the plan it just wrote, which is how it behaved before
    // 0.8. The plan is written either way, so the reports and the log say the
    // same thing; a dry run still changes nothing.
    bool reviewPlannedChanges = true;
    // A source that leaves the source list leaves its inventory rows behind: they
    // are still counted as the library and still offered to Quarantine, while no
    // crawl will ever look at them again (measured: one share taken out of the
    // list left 5,678 rows, 342 of them offered for quarantine on the next run).
    // "Remove Rows for Missing Sources" forgets them. Off by default, because a
    // mistyped source list would otherwise forget the library: the job only names
    // the rows until dry run is switched off, deletes rows and never files, and
    // writes every deletion to actions_log.
    bool pruneMissingSourceRows = false;

    // --- 2b. Advanced matching (File > Settings > Name matching) -------------
    // How the TV job builds the series name it sends to TheTVDB, and how TV
    // duplicates are grouped. Measured on the real library
    // (docs/engineEvaluation.md): looking the whole parsed title up matched
    // TVDB for only 38 of the 719 "Show - Episode Title" rows (5.3%), while
    // 1,860 of the 3,089 unmatched TV rows (60.2%) sit in a folder that states
    // the series name. All four switches are deterministic - no API or LLM.
    bool matchSplitTitles = true;    // split "Show - Episode Title" at " - "
    bool matchFolderSeries = true;   // also try parent-folder names as series
    int matchFolderLevels = 2;       //   how many parent folders to consider
    bool matchRawTitleFirst = false; // query the raw title before derived names
    bool dupesUseSeriesName = true;  // group TV duplicates by series, not title
    bool parseFolderSeasons = true;  // take a missing season from a season folder
    // Type a file MOVIE when it sits in a movie-layout folder ("Movies", "Film",
    // "Encode HD", "Encode HD Queue") and its own name says nothing else. The rule
    // parser needs a year to call a name a movie, and this library's encode folders
    // hold 35 movies whose names carry none, so they all came out UNKNOWN. The
    // switch does not invent a year: it sends the row to the movies job, which asks
    // TMDB for the title and takes the year from the answer; a TMDB miss queues the
    // row as "No metadata match" rather than "Unparseable filename". Off, those
    // rows stay in the review queue exactly as they were in 0.18.
    bool parseMovieFolders = true;
    // Recognize season directories the TV job did not write itself. The strict
    // form is exactly "<Show> (YYYY) SNN ENN"; the loose one also accepts a
    // missing year or episode count, trailing "(complete)"-style notes, empty
    // "()" brackets, "Season 2" spelled out, and encode markers
    // ("Bewitched Season 2 1080p h265"). Measured on the reference library: of
    // the 236 directories holding TV rows, 46 matched strictly and 218 match
    // loosely - 875 rows vs 3,844 - and an unrecognized season directory means
    // the job moves the files to a new folder under the destination root
    // instead of renaming the one they already sit in.
    bool looseSeasonDirs = true;
    // Retry TV rows the tv job itself could not resolve ("No metadata match",
    // "Ambiguous metadata match"). They are the largest review population on a
    // real library - 2,982 of 7,166 TV rows on the reference one - and a row is
    // normally never looked at twice, so a parser improvement or a TVDB index
    // change never reaches rows already in the queue. Retrying costs one TVDB
    // search per distinct series name again, and TheTVDB refuses most of these
    // names twice: measured on 150 sampled (title, year) pairs, 140 got no
    // candidate with that name at all, so the default keeps them parked and
    // leaves the retry for after a parser change.
    bool tvRetryUnmatched = false;

    // --- 2c. Quarantine job (File > Settings > Quarantine rules) ------------
    // What the quarantine job may move. Three independent rules - unusable
    // files, ambiguous names, and the language rule below - each behind its own
    // switch. Every run also caps how much it moves: one run may never
    // quarantine more than quarantineMaxSharePercent of the inventory
    // (0 = no cap); in dry run the cap only warns.
    bool quarantineUnusable = true;      // rows ffprobe failed on / no video stream
    bool quarantineUnrecognized = false; // ".vob"/".rmvb" rows, if ffprobe also fails
    bool quarantineUnparseable = true;   // NEEDS_REVIEW: "Unparseable filename"
    bool quarantineLowConfidence = true; // NEEDS_REVIEW: "Low-confidence parse"
    // Re-probe every unusable candidate before moving it: a file is only
    // quarantined when ffprobe fails a second time. Guards against a scan that
    // ran while ffprobe was missing, a dead network share or a timeout.
    bool verifyProbeBeforeQuarantine = true;
    // How long one ffprobe call may take. Not one number for every file: the
    // allowance is what reading *this* file costs at the speed the source answers
    // at (a local disk measures about 60 MB/s, a share about 30 MB/s however fast
    // the wire is), plus a margin for a slow moment, plus the time a spindle takes
    // to come up. ffprobe only needs a whole read when the file is damaged, which
    // is exactly when an allowance that is too small turns one bad file into a
    // tool failure. A file that cannot be read inside its allowance is left alone,
    // named in the log, and does not stop the run.
    int probeTimeoutSeconds = 180;   // the floor, whatever the size
    int probeLocalMBPerSecond = 60;  // a local volume, spinning or solid state
    int probeShareMBPerSecond = 30;  // a UNC share or a mapped network drive
    int probeMarginPercent = 25;     // drive and network slowdowns
    int probeSpinUpSeconds = 30;     // a spinning disk starting up
    int quarantineMaxSharePercent = 25;

    // --- 2d. The language rule (File > Settings > Quarantine rules) ---------
    // Off by default. The other quarantine rules ask "is this file broken or
    // unfileable", which is a fact about the file; this one asks "can I watch
    // this", which is not. A row is only selected when it positively knows its
    // audio languages and none of them is in preferred_languages - the same
    // list the quality score already rewards.
    bool quarantineWrongAudioLanguage = false;
    // An audio track in a preferred language rescues the file, but so does a
    // subtitle track in one. Measured on the real library: 2,617 rows carry no
    // English audio, and 1,154 of those do have English subtitles.
    bool languageAcceptPreferredSubs = true;
    // Also flag rows whose audio streams carry no language tag (und / empty).
    // Off: "the muxer never wrote a tag" is far more common than "this file is
    // in a language I do not watch" - 271 of the 9,478 rows say 'und'.
    bool languageFlagUnknownAudio = false;
    // Subtitle streams without language tags count as "no subtitles", which is
    // as much as ffprobe can tell. Off leaves those rows alone instead: 976 of
    // the 1,463 language rows have no subtitle tags at all.
    bool languageUnknownSubsAreMissing = true;
    // Fold the ISO 639-2/B spellings Matroska carries into the 639-2/T codes
    // ffprobe reports (fre/fra, ger/deu, chi/zho), and expand two-letter codes
    // written in preferred_languages. 2,583 of 9,478 rows use one of them.
    bool languageMatchAliasTags = true;
    // A file with nothing to say cannot be in the wrong language: silent-era
    // releases, and titles like "The Red Turtle" (2016) that have no dialogue
    // at all. Exempt means the language rule leaves the row alone; the row is
    // still organized like any other. Three signals, any one is enough:
    // audio tagged zxx ("no linguistic content"), a year below
    // languageSilentYearBefore, or a title matching languageNoDialogueTitles.
    bool languageExemptNoDialogue = true;
    int languageSilentYearBefore = 1931; // 0 turns the silent-era test off
    // Case-insensitive substrings of the parsed title, the official title or
    // the file name; '*' works as a wildcard ("koyaanisq*"). Empty by default:
    // only the user knows which titles in their library have no dialogue.
    std::vector<std::wstring> languageNoDialogueTitles;

    // --- 2e. Plex library (File > Settings > Plex library) -----------------
    // What the scan records for files found under the Plex drives. The rows
    // are still inventory rows: they get probed, hashed and parsed like any
    // other file, and no job ever moves them.
    bool plexMarkCurated = true; // write source_kind='plex' for rows under those roots
    bool plexHashFiles = true;   // hash them too, so byte-identical copies are found
    // Rows scanned before this version have no codec profile / per-track
    // language detail, so the scan re-probes those once instead of requiring a
    // hand-run --refresh over the whole inventory. Switch off to keep scans as
    // fast as they were and let the comparison probe files itself.
    bool plexBackfillProbe = true;
    // The other jobs treat the curated library as untouchable: the TV, movies,
    // duplicates and quarantine jobs skip rows marked curated, because those
    // files are already where they belong. Switch on to let them act on Plex
    // rows as well (for example to quarantine a Plex copy that is corrupt).
    bool plexAllowJobs = false;
    // The comparison needs codec profile and per-track language detail. Rows
    // without it are re-probed during the comparison instead of being skipped.
    bool plexCompareProbe = true;
    // What counts as the better copy of a title that exists on both sides. Each
    // rule is one line of the verdict, and each can be switched off.
    bool plexRuleCodec = true;   // prefer H.264 High profile at level 4.1 over HEVC
    bool plexRuleHeight = true;  // prefer the target height below
    bool plexRuleAudio = true;   // prefer a preferred-language audio track
    bool plexRuleSubs = true;    // prefer the English subtitle set (incl. signs/songs)
    bool plexRuleAnime = true;   // ask TMDB whether a title is animation
    int plexMovieHeight = 1080;  // the size a movie should be
    int plexTvHeight = 720;      //   ... and a TV episode

    // --- 2f. Split-file encodes (File > Settings > Encoding) ----------------
    // One file holding two (or three) episodes - "S01E29E30", "S01E01-E02" - is
    // not one episode. The name says it, the duration says it (two 11-minute
    // episodes arrive as a 26-minute file), and the ordinary TV job would rename
    // it after the first episode and hide the second one inside. These switches
    // decide what the organizer does about that; the work itself is
    // core/SplitFiles.h and the Split Files tab.
    // Leave those files to the Split Files tab instead of filing them: the TV
    // job skips a row whose name spells more than one episode. On by default,
    // because the alternative is worse - a 2-in-1 file renamed as
    // "Show S01E29 - Title.mkv" loses the evidence that E30 is inside it.
    bool splitRecognizeMulti = true;
    // Ask ffmpeg's blackdetect for the fades between the episodes. This is the
    // slow part (three windows of each file, decoded at 12 fps to 160 px wide),
    // and the only part that finds the seam where it actually is; off, the plan
    // cuts at the runtime proportions alone and every chunk is flagged.
    bool splitDetectCuts = true;
    // Use TheTVDB's per-episode runtimes to steer the seam search - as RATIOS of
    // the content span, never as absolute cut times (TVDB lists aggregate block
    // lengths for kids series, so an absolute target from them is meaningless).
    // Off means an even split into `parts`.
    bool splitUseTvdbRuntimes = true;
    // Plan a cut even when no black seam was found: a looser soft-fade rescan
    // around each target, and failing that the proportional split. Every such
    // file is flagged for a spot-check. Off means those files are reported and
    // not planned.
    bool splitAllowEstimatedCuts = true;
    double splitBlackSeconds = 0.6;    // a black run this short is not a seam
    int splitBlackPixelPercent = 10;   // how black a frame must be, of its pixels
    int splitScanWindowSeconds = 240;  // head / middle / tail window size
    int splitScanTimeoutSeconds = 2400;// allowance for one ffmpeg window scan
    int splitMaxParts = 4;             // a release claiming more is a numbering slip
    // The encode pass. A chunk whose cut points were only estimated is not
    // encoded unless this is on: an estimate can cut a few seconds into an
    // episode, and burning ten minutes of encoding on that before looking at the
    // row is the wrong order. (The plan still lists it, flagged.)
    bool splitEncodeFlagged = false;
    // Allowance for one chunk's encode. A two-pass x264 "slower" pass on a
    // 1080p half-hour file runs to tens of minutes on this machine, so the floor
    // is minutes rather than the seconds a probe needs.
    int splitEncodeTimeoutSeconds = 7200;
    // How many times the batch goes over the chunks that failed. A share that
    // blinked, or an antivirus holding a just-written file, costs one chunk on
    // the first pass and usually nothing on the second.
    int splitEncodePasses = 3;
    // Where split encodes are looked for. These are not source drives: a folder
    // here is only ever read, and its per-episode outputs are written beside it
    // as "<folder> - Output", which the scan picks up like any other folder.
    std::vector<std::wstring> splitRoots;
    // Empty = the "<scan root> - Output" rule above. Set it to collect every
    // split output somewhere else, still mirroring the source's relative path.
    std::wstring splitOutputRoot;
    // The folder holding HandBrakeCLI.exe (0.18). A folder rather than the
    // executable: the file is always named HandBrakeCLI.exe, so asking for its name
    // only invites a path with a typo in the last part, and a folder is something
    // the Encoding dialog can check - and badge - before a batch stops on it. Empty
    // means look for it on PATH, then in the usual install folders, the same lookup
    // ffmpeg uses, so a missing encoder is reported as a missing encoder rather than
    // as a file that refused to encode. Up to 0.20.0 this key held the
    // executable's full path (`split_handbrake_path`); the loader turns a value of
    // that shape into its folder.
    std::wstring splitHandBrakeDir;
    // The preset is a name in the user's own HandBrake GUI preset list
    // (`%APPDATA%\HandBrake\presets.json`), which is what `--preset-import-gui`
    // reads: the encode settings stay the ones the user chose by eye in that GUI,
    // not ones invented here.
    std::wstring splitPreset = L"BHP-720p";
    // The preset for a movie-sized cut, kept separate from the episode one because
    // a movie part wants a different target height from a half-hour episode.
    // Stored now and read by nothing yet: the encode pass still uses `splitPreset`
    // for every chunk, whichever kind it came from.
    std::wstring splitMoviePreset = L"BHP-1080p";

    // --- 3. API credentials (resolved: env > config_local.json > empty) ----
    std::wstring tvdbApiKey;
    std::wstring tvdbPin;
    std::wstring tmdbApiKey;

    // --- 4. LLM fallback ----------------------------------------------------
    bool useLlmFallback = true;
    std::wstring llmBaseUrl  = L"https://openrouter.ai/api/v1";
    std::wstring llmModel    = L"nvidia/nemotron-3-ultra-550b-a55b:free";
    int llmTimeoutSeconds    = 300;
    std::wstring llmApiKey;

    // --- 5. Media file & quality scoring rules ------------------------------
    std::set<std::wstring> videoExtensions = {
        L".mkv", L".mp4", L".avi", L".m4v", L".ts", L".wmv",
        L".mov", L".flv", L".webm", L".mpg", L".mpeg" };
    std::set<std::wstring> unrecognizedMediaExtensions = {
        L".rmvb", L".vob", L".divx", L".f4v",
        L".m2ts", L".mts", L".3gp", L".ogv" };

    double scoreWeightHeight        = 10.0;
    double scoreWeightBitrateMbps   = 5.0;
    double scoreBonusPreferredAudio = 50.0;
    double scoreBonusPreferredSubs  = 25.0;
    std::set<std::wstring> preferredLanguages = { L"eng", L"en" };

    // --- 6. Junk file detection ---------------------------------------------
    std::set<std::wstring> junkExtensions = {
        L".tmp", L".part", L".partial", L".bak", L".old", L".ghost",
        L".download", L".crdownload", L".rejected", L".temp" };
    std::vector<std::wstring> junkNamePatterns = {
        L"sample", L"trailer", L"preview", L"watch online",
        L"downloaded from", L"promo", L"teaser" };
    std::set<std::wstring> junkFilenames = {
        L"thumbs.db", L"desktop.ini", L".ds_store", L"@eadir",
        L".trash", L"recycler" };
    long long minValidFileSize = 1024;

    // --- 7. NTFS / Windows path limits ---------------------------------------
    int maxNameLength = 255;
    int maxPathLength = 260;
    bool nameShortenKeepExtension = true;
    // One spelling per library: stored and compared paths are canonicalized, so
    // \\server.lan\Share\, \\server\share\ and an IP spelling all describe one
    // file. See core/PathIdentity.h.
    bool normalizePaths = true;

    // --- 8. Quarantine reasons ------------------------------------------------
    std::vector<std::wstring> quarantineReasons = {
        L"Duplicate", L"File Corrupt", L"ffprobe error",
        L"Not a recognized file format", L"Unnecessary file",
        L"Unresolved", L"Name too long", L"Wrong language" };

    // --- 9. Naming templates ---------------------------------------------------
    std::wstring tvSeasonDirTemplate   = L"{show} ({year}) S{season:02d} E{ep_count:02d}";
    std::wstring tvEpisodeFileTemplate = L"{show} S{season:02d}E{episode:02d} - {episode_name}{ext}";
    std::wstring movieDirTemplate      = L"{title} ({year})";
    std::wstring movieFileTemplate     = L"{title} ({year}){ext}";
    std::wstring unknownEpisodeName    = L"Unknown Episode";

    // --- 9b. Window state (written by the GUI, not usually by hand) ----------
    // Each tab's grid: the sort and the column widths, keyed by the tab's name in
    // lower case ("dashboard", "tv", "cleanup", ...). See GridView.
    std::map<std::wstring, GridView> gridViews;
    // Height of the activity log pane in pixels; the divider between the grid and
    // the log drags it, and the GUI clamps it to what the window can show.
    int logHeight = 130;

    // --- 0. Derived anchors (set by ConfigManager::finalize) ------------------
    std::wstring homeDir;         // config.json, config_local.json, data/
    std::wstring configFile;      // <home>/config.json
    std::wstring dataDir;         // <home>/data, or data_dir when that is set
    std::wstring dbPath;          // <data>/media_inventory.db
    std::wstring logDirectory;    // <data>/logs
    std::wstring reportsDir;      // <data>/reports
    std::wstring reviewQueueJson; // <data>/review_queue.json
    std::wstring reviewQueueMd;   // <data>/review_queue.md
    std::wstring decisionsFile;   // <data>/decisions.json

    bool isQuarantineReason(const std::wstring& reason) const {
        for (const auto& r : quarantineReasons)
            if (r == reason) return true;
        return false;
    }
    bool isVideoExtension(const std::wstring& extLower) const {
        return videoExtensions.count(extLower) > 0;
    }
    bool isKnownMediaExtension(const std::wstring& extLower) const {
        return videoExtensions.count(extLower) > 0 ||
               unrecognizedMediaExtensions.count(extLower) > 0;
    }
};

// Loads/saves the configuration in the program's home folder (CLI and GUI share
// the same home). The home is %APPDATA%\MediaOrganizer by default, so the
// inventory, logs and reports belong to the user rather than to whichever build
// folder the exe happened to be started from; MEDIAORGANIZER_HOME overrides it,
// which is how a scratch workspace runs against its own copy of everything.
class ConfigManager {
public:
    // The home itself: %APPDATA%\MediaOrganizer, or MEDIAORGANIZER_HOME. Falls
    // back to the exe directory if the folder cannot be resolved or created.
    static std::wstring defaultHomeDir();

    // The home to use, made ready: created if missing, and on the first run of a
    // build that keeps its files beside the exe, that folder's config.json,
    // config_local.json and data\ tree are copied in (nothing beside the exe is
    // deleted or changed). `notes` describes what happened, for the log.
    struct HomeSetup {
        std::wstring home;
        std::vector<std::wstring> notes;
    };
    static HomeSetup prepareHome();

    // Copies config.json, config_local.json and the data\ tree from one folder to
    // another and returns the number of files copied - the step the first run
    // above takes. Nothing is removed from `from`, so the original can be checked
    // before it is deleted. Returns 0 when `from` holds no config.json.
    static int copyUserFiles(const std::wstring& from, const std::wstring& to,
                             std::vector<std::wstring>* notes = nullptr);

    // rootDir: directory holding config.json / config_local.json and `data/`.
    explicit ConfigManager(std::wstring rootDir);

    // Load config.json, then secrets (env > config_local.json). Missing files
    // fall back to defaults. Always calls finalize().
    Config load(std::wstring* errorOut = nullptr) const;

    // Persist the non-secret part to config.json.
    bool save(const Config& cfg, std::wstring* errorOut = nullptr) const;
    // Persist the secrets to config_local.json (gitignored).
    bool saveSecrets(const Config& cfg, std::wstring* errorOut = nullptr) const;

    const std::wstring& rootDir() const { return rootDir_; }
    std::wstring configPath() const;
    std::wstring secretsPath() const;

    // Fill the derived anchors (dataDir, dbPath, ...) relative to rootDir_.
    void finalize(Config& cfg) const;

private:
    std::wstring rootDir_;
};

std::wstring getEnvironmentSecret(const wchar_t* name);

} // namespace mo
