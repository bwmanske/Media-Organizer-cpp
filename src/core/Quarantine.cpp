#include "core/Quarantine.h"

#include "core/FileOps.h"
#include "core/PathSafety.h"
#include "core/PlanActions.h"
#include "core/ReportColumns.h"

#include <algorithm>
#include <map>
#include <set>

namespace mo {

const wchar_t* const kQuarantineCatProbeFailed   = L"Probe failed";
const wchar_t* const kQuarantineCatUnrecognized  = L"Unrecognized format";
const wchar_t* const kQuarantineCatUnparseable   = L"Unparseable filename";
const wchar_t* const kQuarantineCatLowConfidence = L"Low-confidence parse";
const wchar_t* const kQuarantineCatLanguage      = L"Wrong audio language";
const wchar_t* const kQuarantineReasonLanguage   = L"Wrong language";

namespace {

// The reasons the scan writes when a probe fails, and the reason it writes for
// a container it does not recognize.
constexpr const wchar_t* kReasonProbeError = L"ffprobe error";
constexpr const wchar_t* kReasonCorrupt    = L"File Corrupt";
constexpr const wchar_t* kReasonUnrecognized = L"Not a recognized file format";
constexpr const wchar_t* kReasonUnresolved = L"Unresolved";

std::wstring normPath(std::wstring p) {
    // Drop the extended-length prefix, unify separators, ignore case.
    if (p.rfind(L"\\\\?\\", 0) == 0) p = p.substr(4);
    std::transform(p.begin(), p.end(), p.begin(),
                   [](wchar_t c) { return c == L'/' ? L'\\' : c; });
    return toLowerAscii(p);
}

std::wstring normRoot(std::wstring r) {
    r = normPath(std::move(r));
    while (!r.empty() && r.back() == L'\\') r.pop_back();
    return r;
}

// ISO 639-2/B -> ISO 639-2/T. ffprobe copies whatever the muxer wrote, so the
// same language appears as "fre" in one file and "fra" in the next; the real
// library has both spellings (737 rows say fra, 264 say fre) and a config that
// lists only one of them would otherwise miss the other.
const std::map<std::wstring, std::wstring>& langBToT() {
    static const std::map<std::wstring, std::wstring> m = {
        { L"alb", L"sqi" }, { L"arm", L"hye" }, { L"baq", L"eus" },
        { L"bur", L"mya" }, { L"chi", L"zho" }, { L"cze", L"ces" },
        { L"dut", L"nld" }, { L"fre", L"fra" }, { L"geo", L"kat" },
        { L"ger", L"deu" }, { L"gre", L"ell" }, { L"ice", L"isl" },
        { L"mac", L"mkd" }, { L"may", L"msa" }, { L"per", L"fas" },
        { L"pus", L"pst" }, { L"rum", L"ron" }, { L"slo", L"slk" },
        { L"tib", L"bod" }, { L"wel", L"cym" },
    };
    return m;
}

// ISO 639-1 -> ISO 639-2/T, so a hand-written preferred_languages of ["en",
// "fr"] still matches the three-letter tags ffprobe reports.
const std::map<std::wstring, std::wstring>& langShortToT() {
    static const std::map<std::wstring, std::wstring> m = {
        { L"af", L"afr" }, { L"ar", L"ara" }, { L"bg", L"bul" },
        { L"bn", L"ben" }, { L"bs", L"bos" }, { L"ca", L"cat" },
        { L"cs", L"ces" }, { L"da", L"dan" }, { L"de", L"deu" },
        { L"el", L"ell" }, { L"en", L"eng" }, { L"es", L"spa" },
        { L"et", L"est" }, { L"eu", L"eus" }, { L"fa", L"fas" },
        { L"fi", L"fin" }, { L"fr", L"fra" }, { L"gl", L"glg" },
        { L"gu", L"guj" }, { L"he", L"heb" }, { L"hi", L"hin" },
        { L"hr", L"hrv" }, { L"hu", L"hun" }, { L"id", L"ind" },
        { L"is", L"isl" }, { L"it", L"ita" }, { L"ja", L"jpn" },
        { L"ka", L"kat" }, { L"km", L"khm" }, { L"kn", L"kan" },
        { L"ko", L"kor" }, { L"lo", L"lao" }, { L"lt", L"lit" },
        { L"lv", L"lav" }, { L"ml", L"mal" }, { L"mr", L"mar" },
        { L"ms", L"msa" }, { L"my", L"mya" }, { L"nb", L"nob" },
        { L"ne", L"nep" }, { L"nl", L"nld" }, { L"no", L"nob" },
        { L"pa", L"pan" }, { L"pl", L"pol" }, { L"pt", L"por" },
        { L"ro", L"ron" }, { L"ru", L"rus" }, { L"si", L"sin" },
        { L"sk", L"slk" }, { L"sl", L"slv" }, { L"sq", L"sqi" },
        { L"sr", L"srp" }, { L"sv", L"swe" }, { L"ta", L"tam" },
        { L"te", L"tel" }, { L"th", L"tha" }, { L"tr", L"tur" },
        { L"uk", L"ukr" }, { L"ur", L"urd" }, { L"vi", L"vie" },
        { L"zh", L"zho" },
    };
    return m;
}

// Tags that mean "this stream exists but names no language".
bool unknownTag(const std::wstring& t) {
    return t == L"und" || t == L"mis" || t == L"zxx" || t == L"xxx" || t == L"nol";
}

// Lower case, first sub-tag of "en-US", at most three letters. No alias table.
std::wstring tagBase(std::wstring t) {
    t = trimWs(t);
    for (wchar_t sep : { L'-', L'_' }) {
        const size_t cut = t.find(sep);
        if (cut != std::wstring::npos) t = t.substr(0, cut);
    }
    t = toLowerAscii(t);
    if (t.size() > 3) t = t.substr(0, 3); // "english" -> "eng"
    return t;
}

std::wstring foldAlias(const std::wstring& base) {
    if (base.size() == 2) {
        const auto it = langShortToT().find(base);
        if (it != langShortToT().end()) return it->second;
    }
    const auto it = langBToT().find(base);
    return it != langBToT().end() ? it->second : base;
}

std::vector<std::wstring> languageList(const std::wstring& column, bool aliases) {
    std::vector<std::wstring> out;
    for (const auto& part : splitOn(column, L',')) {
        const std::wstring base = tagBase(part);
        if (base.empty()) continue;
        out.push_back(aliases ? foldAlias(base) : base);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool anyPreferred(const std::vector<std::wstring>& tags,
                  const std::vector<std::wstring>& wanted) {
    for (const auto& t : tags)
        if (std::find(wanted.begin(), wanted.end(), t) != wanted.end()) return true;
    return false;
}

bool anyKnown(const std::vector<std::wstring>& tags) {
    for (const auto& t : tags)
        if (!unknownTag(t)) return true;
    return false;
}

// '*' matches any run of characters, everything else must match in order.
bool globMatch(const std::wstring& hay, const std::wstring& pat) {
    size_t h = 0, p = 0, star = std::wstring::npos, mark = 0;
    while (h < hay.size()) {
        if (p < pat.size() && pat[p] == hay[h]) { ++h; ++p; }
        else if (p < pat.size() && pat[p] == L'*') { star = p++; mark = h; }
        else if (star != std::wstring::npos) { p = star + 1; h = ++mark; }
        else return false;
    }
    while (p < pat.size() && pat[p] == L'*') ++p;
    return p == pat.size();
}

std::wstring leafName(const std::wstring& path) {
    const size_t sep = path.find_last_of(L"\\/");
    return sep == std::wstring::npos ? path : path.substr(sep + 1);
}

// "The.Red.Turtle.2016.1080p.mkv" and "The Red Turtle" are the same title for
// matching purposes: release names separate words with dots, parsed titles use
// spaces. Both sides of the comparison go through this.
std::wstring titleKey(const std::wstring& s) {
    std::wstring t = toLowerAscii(s);
    for (auto& ch : t)
        if (ch == L'.' || ch == L'_' || ch == L'-') ch = L' ';
    return t;
}

} // namespace

bool titleMatchesAny(const std::wstring& title,
                     const std::vector<std::wstring>& patterns) {
    if (title.empty()) return false;
    const std::wstring hay = titleKey(title);
    for (const auto& raw : patterns) {
        const std::wstring pat = titleKey(trimWs(raw));
        if (pat.empty()) continue;
        if (pat.find(L'*') != std::wstring::npos) {
            if (globMatch(hay, pat)) return true;
        } else if (hay.find(pat) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

bool noDialogueException(const MediaFile& row,
                         const std::vector<std::wstring>& audioTags,
                         const Config& cfg) {
    if (!cfg.languageExemptNoDialogue) return false;

    // Stated by the file itself: zxx is the ISO 639-2 code for "no linguistic
    // content", so the muxer already said the audio has nothing to understand.
    for (const auto& t : audioTags)
        if (t == L"zxx") return true;

    // The silent era: before sound, "the audio language" is meaningless. Only a
    // known year counts, and 0 in the config turns the test off.
    if (cfg.languageSilentYearBefore > 0) {
        int year = 0;
        if (row.year) year = *row.year;
        else if (row.officialYear) year = *row.officialYear;
        if (year > 0 && year < cfg.languageSilentYearBefore) return true;
    }

    // The user's list: a dialogue-free title is a fact about the film, and only
    // the owner of the library knows it. Checked against what the row calls the
    // file - parsed title, the official title a lookup stored, the file name.
    if (!cfg.languageNoDialogueTitles.empty()) {
        if (titleMatchesAny(row.parsedTitle, cfg.languageNoDialogueTitles) ||
            titleMatchesAny(row.officialName, cfg.languageNoDialogueTitles) ||
            titleMatchesAny(leafName(row.filePath), cfg.languageNoDialogueTitles))
            return true;
    }
    return false;
}

std::wstring normalizeLanguage(const std::wstring& tag) {
    return foldAlias(tagBase(tag));
}

std::vector<std::wstring> parseLanguageList(const std::wstring& column) {
    return languageList(column, true);
}

bool isUnknownLanguage(const std::wstring& normalizedTag) {
    return unknownTag(normalizedTag);
}

LanguageVerdict classifyLanguages(const MediaFile& row, const Config& cfg) {
    // A row with no probe data has empty language columns for the same reason
    // it has no height or bitrate: the probe never worked. That is the unusable
    // rule's business, and moving files because of a dead ffprobe is exactly
    // what this job is built to avoid.
    if (row.videoHeight == 0 && row.bitrate == 0 && row.duration == 0.0)
        return LanguageVerdict::Unknown;

    // preferred_languages is the switch: it is what the quality score already
    // rewards, so "the languages I care about" is stated once, in config.
    std::vector<std::wstring> wanted;
    for (const auto& p : cfg.preferredLanguages) {
        const std::wstring base = tagBase(p);
        if (base.empty()) continue;
        wanted.push_back(cfg.languageMatchAliasTags ? foldAlias(base) : base);
    }
    std::sort(wanted.begin(), wanted.end());
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    if (wanted.empty()) return LanguageVerdict::Unknown;

    const std::vector<std::wstring> audio =
        languageList(row.audioLangs, cfg.languageMatchAliasTags);
    const std::vector<std::wstring> subs =
        languageList(row.subLangs, cfg.languageMatchAliasTags);

    // Nothing to say, nothing to misunderstand: a silent-era release, a file
    // whose audio is tagged zxx, or a title the user listed as dialogue-free is
    // never in the wrong language.
    if (noDialogueException(row, audio, cfg)) return LanguageVerdict::Usable;

    // Subtitles first: a preferred-language subtitle track rescues a foreign
    // audio track, which is what makes foreign film usable at all.
    if (cfg.languageAcceptPreferredSubs && anyPreferred(subs, wanted))
        return LanguageVerdict::Usable;
    if (anyPreferred(audio, wanted)) return LanguageVerdict::Usable;

    // Nothing preferred, but does the row actually know that?
    if (!anyKnown(audio))
        return cfg.languageFlagUnknownAudio ? LanguageVerdict::Unusable
                                            : LanguageVerdict::Unknown;
    if (cfg.languageAcceptPreferredSubs && !anyKnown(subs) &&
        !cfg.languageUnknownSubsAreMissing)
        return LanguageVerdict::Unknown; // no subtitle tags: too little evidence
    return LanguageVerdict::Unusable;
}

bool pathUnderAny(const std::wstring& path, const std::vector<std::wstring>& roots) {
    const std::wstring p = normPath(path);
    for (const auto& raw : roots) {
        if (raw.empty()) continue;
        const std::wstring r = normRoot(raw);
        if (p == r) return true;
        if (p.size() > r.size() && p.compare(0, r.size(), r) == 0 && p[r.size()] == L'\\')
            return true;
    }
    return false;
}

bool shareCapExceeded(long long moving, long long totalRows, int maxSharePercent) {
    if (maxSharePercent <= 0) return false;
    if (totalRows <= 0) return false;
    // Integer math: moving*100 > percent*total, without overflowing on big
    // libraries (both sides fit easily in long long).
    return moving * 100 > static_cast<long long>(maxSharePercent) * totalRows;
}

ProbeVerdict classifyProbeFailure(const ProbeResult& probe) {
    if (probe.ok) return ProbeVerdict::Usable;
    const std::wstring err = toLowerAscii(probe.error);
    // ffprobe was there and started, but this one file never answered: the probe
    // ran out of time, or the read of ffprobe's own output stalled. That is a
    // property of the file (or of the link to it), not of the tool: treating it as
    // a broken tool abandoned an entire quarantine run over one unreadable file.
    if (err.find(L"timed out") != std::wstring::npos ||
        err.find(L"stalled") != std::wstring::npos)
        return ProbeVerdict::Unverified;
    // Tool-side failures: ffprobe could not run at all. Nothing can be decided
    // without it, so these still stop the job.
    static const std::vector<std::wstring> toolFailures = {
        L"not found", L"CreatePipe", L"launch failed" };
    for (const auto& needle : toolFailures)
        if (err.find(toLowerAscii(needle)) != std::wstring::npos)
            return ProbeVerdict::ToolUnavailable;
    return ProbeVerdict::Unusable;
}

std::vector<QuarantineCandidate> selectQuarantineCandidates(
    const std::vector<MediaFile>& rows, const Config& cfg) {
    std::vector<QuarantineCandidate> out;

    // Never touch what has already been dealt with, or anything that already
    // lives in a tree the user controls (quarantine, destinations, staging).
    const std::vector<std::wstring> skipRoots = {
        cfg.quarantineDir, cfg.tvDestinationRoot, cfg.movieDestinationRoot, cfg.tmpWorkDir };

    for (const auto& r : rows) {
        if (r.status == status::QUARANTINED || r.status == status::MOVED ||
            r.status == status::RESOLVED)
            continue;
        if (pathUnderAny(r.filePath, skipRoots)) continue;

        QuarantineCandidate c;
        c.id = r.id;
        c.filePath = r.filePath;
        c.mediaType = r.mediaType;
        c.fileSize = r.fileSize;

        // 1. Unusable: the scan already recorded a probe failure, or the row
        //    carries no probe data at all (a probe that never produced a
        //    single field is a probe that failed).
        const bool recordedProbeFailure =
            r.quarantineReason == kReasonProbeError || r.quarantineReason == kReasonCorrupt;
        const bool noProbeData =
            r.quarantineReason.empty() && r.videoHeight == 0 && r.bitrate == 0 && r.duration == 0;
        if (cfg.quarantineUnusable && (recordedProbeFailure || noProbeData)) {
            c.category = kQuarantineCatProbeFailed;
            c.quarantineReason = cfg.isQuarantineReason(r.quarantineReason)
                                     ? r.quarantineReason : kReasonCorrupt;
            c.finding = r.quarantineReason == kReasonProbeError
                            ? std::wstring(L"the scan's probe of this file failed")
                            : recordedProbeFailure
                                  ? std::wstring(L"the scan marked this file unreadable")
                                  : std::wstring(
                                        L"the scan read no picture, no sound and no length"
                                        L" from this file");
            c.verify = cfg.verifyProbeBeforeQuarantine;
            out.push_back(std::move(c));
            continue;
        }

        // 2. Unusable containers the scan refused before probing (.vob,
        //    .rmvb, ...). ffprobe often reads these fine, which is exactly
        //    what the verify pass decides.
        if (cfg.quarantineUnrecognized &&
            r.quarantineReason == kReasonUnrecognized) {
            c.category = kQuarantineCatUnrecognized;
            c.quarantineReason = kReasonUnrecognized;
            c.finding = L"the extension " + extLowerOf(r.filePath) +
                        L" is on the unrecognized-format list, so the scan never probed it";
            c.verify = cfg.verifyProbeBeforeQuarantine;
            out.push_back(std::move(c));
            continue;
        }

        // 3/4. Ambiguous: the name never produced a title we can file by.
        if (r.status == status::NEEDS_REVIEW) {
            const bool unparseable = r.reviewReason == kQuarantineCatUnparseable;
            const bool lowConfidence = r.reviewReason == kQuarantineCatLowConfidence;
            if ((cfg.quarantineUnparseable && unparseable) ||
                (cfg.quarantineLowConfidence && lowConfidence)) {
                c.category = unparseable ? kQuarantineCatUnparseable : kQuarantineCatLowConfidence;
                c.quarantineReason = kReasonUnresolved;
                c.finding = unparseable
                    ? std::wstring(L"the name gives no title and no season or episode to"
                                   L" file this by")
                    : std::wstring(L"the name was read as \"" +
                                   (r.parsedTitle.empty() ? L"(nothing)" : r.parsedTitle) +
                                   L"\" on a guess of " +
                                   std::to_wstring((long long)(r.parseConfidence * 100.0 + 0.5)) +
                                   L"% confidence, which is too little to file by");
                out.push_back(std::move(c));
                continue;
            }
        }

        // 5. Language: the file plays and the name parsed, but it is audio the
        //    user does not follow and there are no subtitles to rescue it.
        //    Last, so a row that already has a filing problem keeps that label.
        if (cfg.quarantineWrongAudioLanguage &&
            classifyLanguages(r, cfg) == LanguageVerdict::Unusable) {
            c.category = kQuarantineCatLanguage;
            // A trimmed quarantine_reasons list still gets the file out of the
            // way - it just lands under "Unresolved" instead.
            c.quarantineReason = cfg.isQuarantineReason(kQuarantineReasonLanguage)
                                     ? kQuarantineReasonLanguage : kReasonUnresolved;
            c.finding = L"the audio is tagged [" +
                        (r.audioLangs.empty() ? L"nothing" : r.audioLangs) +
                        L"], and neither the audio nor the subtitles"
                        L" (" + (r.subLangs.empty() ? L"none" : r.subLangs) +
                        L") carry a preferred language";
            out.push_back(std::move(c));
        }
    }

    std::sort(out.begin(), out.end(), [](const QuarantineCandidate& a,
                                         const QuarantineCandidate& b) {
        return a.filePath < b.filePath;
    });
    return out;
}

std::wstring quarantineFinding(const QuarantineCandidate& c) {
    if (c.finding.empty()) return c.category;
    return c.category + L": " + c.finding;
}

// ---------------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------------
namespace {

// A row the re-probe rescued: put the metadata back, clear the quarantine
// flag and give it the status a fresh scan would have given it, so the
// organize jobs can see it.
void restoreRescuedRow(Database& db, long long id, const MediaFile& row,
                       const ProbeResult& probe, const Config& cfg) {
    const bool parses = row.mediaType != L"UNKNOWN" && !row.parsedTitle.empty() &&
                        row.parseSource != L"NONE";
    std::vector<std::pair<std::string, SqlValue>> fields = {
        { "video_height", SqlValue::of(static_cast<long long>(probe.height)) },
        { "bitrate", SqlValue::of(probe.bitrate) },
        { "duration", SqlValue::of(probe.duration) },
        { "video_codec", SqlValue::of(probe.videoCodec) },
        { "audio_langs", SqlValue::of(joinWith(probe.audio, L",")) },
        { "sub_langs", SqlValue::of(joinWith(probe.subs, L",")) },
        { "quality_score", SqlValue::of(calculateQualityScore(probe, cfg)) },
        { "quarantine_reason", SqlValue::null() },
        { "status", SqlValue::of(std::wstring(parses ? status::PARSED : status::NEEDS_REVIEW)) },
    };
    if (!parses) {
        fields.emplace_back("review_reason", SqlValue::of(std::wstring(kQuarantineCatUnparseable)));
        fields.emplace_back("target_path",
                            SqlValue::of(reviewContextJson(L"ffprobe", probeContextJson(probe))));
    }
    db.updateFile(id, fields);
}

} // namespace

JobOutcome jobQuarantine(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"quarantine";

    if (!cfg.quarantineUnusable && !cfg.quarantineUnrecognized &&
        !cfg.quarantineUnparseable && !cfg.quarantineLowConfidence &&
        !cfg.quarantineWrongAudioLanguage) {
        const std::wstring msg =
            L"Every quarantine rule is switched off (File > Settings > Quarantine rules).";
        log.warning(L"[QUARANTINE] " + msg);
        return { false, msg };
    }

    auto rows = db.getFiles("status IN (?, ?, ?, ?, ?)" + plexRowFilter(cfg), {
        SqlValue::of(std::wstring(status::SCANNED)),
        SqlValue::of(std::wstring(status::PARSED)),
        SqlValue::of(std::wstring(status::NEEDS_REVIEW)),
        SqlValue::of(std::wstring(status::PLANNED)),
        SqlValue::of(std::wstring(status::FAILED)),
    });
    auto candidates = selectQuarantineCandidates(rows, cfg);
    log.info(L"[QUARANTINE] " + std::to_wstring(candidates.size()) +
             L" candidate(s) from " + std::to_wstring(rows.size()) + L" row(s).");
    if (candidates.empty()) {
        ctx.summary = L"Nothing to quarantine.";
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    // Verification needs a working ffprobe. Without it the job would move
    // files on the strength of a scan-time failure it cannot confirm.
    bool anyVerify = false;
    for (const auto& c : candidates)
        if (c.verify) { anyVerify = true; break; }
    if (anyVerify && !ffprobeAvailable()) {
        const std::wstring msg =
            L"ffprobe not found on PATH - cannot verify unusable files. "
            L"Install ffprobe, or switch off 'Re-probe before quarantine'.";
        log.error(L"[QUARANTINE] " + msg);
        return { false, msg };
    }

    std::vector<QuarantineCandidate> targets;
    std::map<long long, MediaFile> rowById;
    for (const auto& r : rows) rowById[r.id] = r;
    int rescued = 0, missing = 0, unverified = 0;

    long long candidateNo = 0;
    const long long candidatesTotal = static_cast<long long>(candidates.size());
    for (auto& c : candidates) {
        if (ctx.cancelRequested()) return { false, L"Quarantine cancelled" };
        ++candidateNo;
        ctx.report(candidateNo, candidatesTotal, L"Probing flagged files");
        if (!pathExists(c.filePath)) {
            log.warning(L"[QUARANTINE] gone, skipping: " + c.filePath);
            ++missing;
            continue;
        }
        if (c.verify) {
            const ProbeResult probe = ffprobeInspect(c.filePath, cfg);
            const ProbeVerdict verdict = classifyProbeFailure(probe);
            if (verdict == ProbeVerdict::ToolUnavailable) {
                const std::wstring msg = L"ffprobe could not run (" + probe.error +
                                         L", on " + c.filePath + L") - nothing was quarantined.";
                log.error(L"[QUARANTINE] " + msg);
                return { false, msg };
            }
            if (verdict == ProbeVerdict::Unverified) {
                // The probe did not finish inside the allowance this file's size
                // and source imply. Nothing has been learned about it, so it is not
                // moved and the run goes on: one unreadable file used to take the
                // whole quarantine down with it, at the same candidate every time,
                // because candidates are sorted by path. Naming the path is the
                // point - without it the only clue was how far the progress bar had
                // got - and probe.error carries the allowance and how it was built.
                ++unverified;
                log.warning(L"[QUARANTINE] could not be read, left alone: " +
                            c.filePath + L" (" + probe.error + L")");
                continue;
            }
            const long long size = fileSizeOf(c.filePath).value_or(c.fileSize);
            if (verdict == ProbeVerdict::Usable && size >= cfg.minValidFileSize) {
                auto it = rowById.find(c.id);
                if (it != rowById.end() && ctx.mode == runmode::APPLY)
                    restoreRescuedRow(db, c.id, it->second, probe, cfg);
                ++rescued;
                log.info(L"[QUARANTINE] probe OK now, keeping: " + c.filePath +
                         (ctx.mode == runmode::APPLY ? L"" : L" (dry run: inventory not touched)"));
                continue;
            }
            // Still unusable - refresh the reason from this probe so the
            // quarantine sub-folder matches what ffprobe actually said, and the
            // finding with it: the scan-time failure is not what the row should
            // quote once a second probe has just failed in front of us.
            if (c.category != kQuarantineCatUnrecognized) {
                c.quarantineReason = probe.error.find(L"ffprobe") != std::wstring::npos
                                         ? kReasonProbeError : kReasonCorrupt;
                c.finding = L"the file was probed again before moving and still could not"
                            L" be read (" + probe.error + L")";
            }
            log.info(L"[QUARANTINE] probe still failing: " + c.filePath +
                     L" (" + probe.error + L")");
        }
        targets.push_back(c);
    }

    // The report and the staged plan are the same table (0.19): the column names
    // come from core/ReportColumns.h, which is also what the Quarantine tab reads
    // when it lists the actions this run staged. Two names for one file, or a
    // header row that changes when the button is pressed, both come from these two
    // places having once spelled the columns separately.
    ctx.plan.columns = quarantinedFileColumns();
    for (const auto& c : targets) {
        ctx.plan.rows.push_back({
            std::to_wstring(c.id), c.filePath, std::to_wstring(c.fileSize), c.mediaType,
            L"quarantine", quarantineFinding(c),
            joinPath(cfg.quarantineDir, quarantineDirFor(c.mediaType, c.quarantineReason)) });
        log.info(L"[QUARANTINE] " + quarantineFinding(c) + L": " + c.filePath +
                 L" -> quarantine/" + quarantineDirFor(c.mediaType, c.quarantineReason));
    }

    // The files that could not be read are said out loud, in the summary as well as
    // the log: they are left exactly where they are, which is otherwise invisible.
    const std::wstring unverifiedNote = unverified
        ? L" " + std::to_wstring(unverified) +
          L" file(s) could not be read inside the time their size and source allow,"
          L" and were left alone."
        : std::wstring();

    if (ctx.plan.rows.empty()) {
        ctx.stats.emplace_back(L"verified usable, kept", rescued);
        ctx.stats.emplace_back(L"could not be read, left alone",
                               static_cast<long long>(unverified));
        ctx.summary = L"Quarantine: " + std::to_wstring(rescued) +
                      L" row(s) probed fine on the second try, nothing to move." +
                      unverifiedNote;
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    const auto [csvPath, jsonPath] = writePlan(cfg, script, L"quarantine", ctx.plan);
    log.info(L"Plan written: " + csvPath);
    log.info(L"              " + jsonPath);

    // Guard rail. A plan is always written; only APPLY can be refused, so the
    // CSV is still there to inspect after a refusal.
    const long long total = db.countFiles();
    if (shareCapExceeded(static_cast<long long>(targets.size()), total,
                         cfg.quarantineMaxSharePercent)) {
        std::wstring msg = L"Quarantine cap reached: " + std::to_wstring(targets.size()) +
                           L" of " + std::to_wstring(total) + L" rows (" +
                           std::to_wstring(targets.size() * 100 / std::max<long long>(1, total)) +
                           L"%) is more than the " +
                           std::to_wstring(cfg.quarantineMaxSharePercent) +
                           L"% limit (advanced.quarantine_max_share_percent, 0 disables it).";
        if (ctx.mode == runmode::APPLY) {
            log.error(L"[QUARANTINE] " + msg);
            return { false, msg };
        }
        msg += L" Dry run only - the plan was written.";
        log.warning(L"[QUARANTINE] " + msg);
    }

    ctx.stats.emplace_back(L"candidates", static_cast<long long>(candidates.size()));
    ctx.stats.emplace_back(L"probed usable, kept", rescued);
    ctx.stats.emplace_back(L"missing, skipped", missing);
    ctx.stats.emplace_back(L"could not be read, left alone", static_cast<long long>(unverified));
    ctx.stats.emplace_back(L"to quarantine", static_cast<long long>(targets.size()));

    if (ctx.mode != runmode::APPLY) {
        ctx.summary = L"DRY RUN: " + std::to_wstring(targets.size()) +
                      L" file(s) would be quarantined, nothing was moved." + unverifiedNote;
        log.info(ctx.summary);
        return { true, ctx.summary };
    }

    std::vector<PlanAction> staged;
    staged.reserve(targets.size());
    long long stagedNo = 0;
    const long long stagedTotal = static_cast<long long>(targets.size());
    // Phase start, so the probe's finished count does not sit on the bar as a
    // 100% while the plan is written and the cap is checked.
    ctx.report(0, stagedTotal, L"Staging quarantine actions");
    for (const auto& c : targets) {
        if (ctx.cancelRequested()) break;
        ++stagedNo;
        ctx.report(stagedNo, stagedTotal, L"Staging quarantine actions");
        PlanAction a;
        a.action = planaction::QUARANTINE;
        a.sourcePath = c.filePath;
        a.fileId = c.id;
        a.bytes = c.fileSize;
        a.reason = c.quarantineReason;   // the folder label the mover needs
        a.groupKey = c.category;
        // Carried so the staged grid can show the same row the report showed:
        // what it is, and what the rule saw.
        a.mediaType = c.mediaType;
        a.finding = quarantineFinding(c);
        // The row leaves the review queue with the file.
        a.fieldsJson = planFieldsJson({ { "review_reason", SqlValue::null() } });
        staged.push_back(std::move(a));
    }
    std::wstring err;
    std::vector<PlanAction> suppressed;
    if (!stagePlanActions(db, script, staged, &suppressed, &err)) {
        log.error(L"[PLAN] Could not stage the quarantine plan: " + err);
        return { false, L"Could not stage the plan: " + err };
    }
    const int kept = static_cast<int>(staged.size() - suppressed.size());
    ctx.stats.emplace_back(L"staged", static_cast<long long>(kept));
    if (!suppressed.empty())
        log.info(L"[PLAN] " + std::to_wstring(suppressed.size()) +
                 L" change(s) skipped because you excluded them.");

    ctx.summary = L"Planned: " + std::to_wstring(kept) +
                  L" file(s) staged for review, nothing moved yet; " +
                  std::to_wstring(rescued) + L" rescued by re-probe." + unverifiedNote;
    releasePlanWithoutReview(ctx, script);
    log.info(ctx.summary);
    return { true, ctx.summary };
}

} // namespace mo
