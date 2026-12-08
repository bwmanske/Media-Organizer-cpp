// src/core/PlexCompare.cpp - which copy of a title does this library prefer?
#include "core/PlexCompare.h"

#include "core/Logger.h"
#include "core/Quarantine.h"
#include "core/Reports.h"
#include "core/TmdbClient.h"
#include "core/common.h"

#include <algorithm>
#include <cmath>

namespace mo {

CopyInfo copyFromRow(const MediaFile& row) {
    CopyInfo c;
    c.id = row.id;
    c.path = row.filePath;
    c.kind = row.sourceKind.empty() ? L"source" : row.sourceKind;
    c.mediaType = row.mediaType;
    c.title = row.officialName.empty() ? row.parsedTitle : row.officialName;
    c.season = row.season;
    c.episode = row.episode;
    c.year = row.officialYear.has_value() ? row.officialYear : row.year;
    c.videoCodec = row.videoCodec;
    c.videoProfile = row.videoProfile;
    c.videoLevel = row.videoLevel;
    c.videoHdr = row.videoHdr;
    c.pixFmt = row.videoPixFmt;
    c.height = row.videoHeight;
    c.bitrate = row.bitrate;
    c.fileSize = row.fileSize;
    c.quickHash = row.quickHash;
    c.audio = parseAudioTracks(row.audioTracks);
    c.subs = parseSubTracks(row.subTracks);
    // Rows written before the deep probe exist too; they simply have nothing
    // to score on, which the job reports instead of guessing.
    c.hasDetail = !row.videoProfile.empty() || !row.audioTracks.empty() ||
                  !row.subTracks.empty();
    return c;
}

void applyProbe(CopyInfo& c, const ProbeResult& p) {
    if (!p.ok) return;
    c.videoCodec = p.videoCodec;
    c.videoProfile = p.videoProfile;
    c.videoLevel = p.videoLevel;
    c.videoHdr = p.hdr;
    c.pixFmt = p.pixFmt;
    c.height = p.height;
    c.bitrate = p.bitrate;
    c.audio = p.audioTracks;
    c.subs = p.subTracks;
    c.hasDetail = true;
    c.probedNow = true;
}

bool preferredLanguage(const std::wstring& lang, const std::vector<std::wstring>& preferred) {
    const std::wstring a = normalizeLanguage(lang);
    if (a.empty()) return false;
    for (const auto& p : preferred)
        if (normalizeLanguage(p) == a) return true;
    return false;
}

bool isPreferredH264(const CopyInfo& c) {
    if (toLowerAscii(c.videoCodec) != L"h264") return false;
    if (toLowerAscii(c.videoProfile) != L"high") return false;
    return std::fabs(levelValue(c.videoCodec, c.videoLevel) - 4.1) < 0.05;
}

int codecRank(const CopyInfo& c) {
    const std::wstring codec = toLowerAscii(c.videoCodec);
    const std::wstring profile = toLowerAscii(c.videoProfile);
    if (codec == L"h264" || codec == L"avc") {
        if (profile == L"high" && std::fabs(levelValue(c.videoCodec, c.videoLevel) - 4.1) < 0.05)
            return 4; // the encode this library standardizes on
        if (profile == L"high") return 3;
        return 1; // Baseline / Main / a profile that will not play everywhere
    }
    if (codec == L"hevc" || codec == L"h265") return 2;
    return 1;
}

bool isSignsTrack(const SubtitleTrack& t) {
    const std::wstring title = toLowerAscii(t.title);
    if (title.empty()) return false;
    return title.find(L"sign") != std::wstring::npos ||
           title.find(L"song") != std::wstring::npos ||
           title.find(L"credit") != std::wstring::npos ||
           title.find(L"note") != std::wstring::npos;
}

// Plex's own default rule: with no disposition.default flag set anywhere, a
// player takes the first track, so an English track listed first counts as the
// default subtitle even though the file never says so.
static const SubtitleTrack* defaultSubtitleTrack(const CopyInfo& c) {
    for (const auto& t : c.subs)
        if (t.isDefault) return &t;
    return c.subs.empty() ? nullptr : &c.subs.front();
}

CopyRules rulesFromConfig(const Config& cfg) {
    CopyRules r;
    r.codec = cfg.plexRuleCodec;
    r.height = cfg.plexRuleHeight;
    r.audio = cfg.plexRuleAudio;
    r.subs = cfg.plexRuleSubs;
    r.movieHeight = cfg.plexMovieHeight;
    r.tvHeight = cfg.plexTvHeight;
    r.preferred.assign(cfg.preferredLanguages.begin(), cfg.preferredLanguages.end());
    return r;
}

// "h264 High 4.1 1080p" - the same wording the probe summary uses, so a report
// line and a log line describe a file identically.
static std::wstring videoText(const CopyInfo& c) {
    std::wstring s = c.videoCodec.empty() ? L"?" : c.videoCodec;
    if (!c.videoProfile.empty() && c.videoProfile != L"-") s += L" " + c.videoProfile;
    const double lvl = levelValue(c.videoCodec, c.videoLevel);
    if (lvl > 0) {
        wchar_t buf[32];
        swprintf(buf, 32, L" %.1f", lvl);
        s += buf;
    }
    if (c.height > 0) s += L" " + std::to_wstring(c.height) + L"p";
    if (!c.videoHdr.empty()) s += L" " + c.videoHdr;
    return s;
}

// The report shows what each side actually has, so a reader can check the
// verdict without opening the file.
static std::wstring audioList(const std::vector<AudioTrack>& tracks) {
    std::wstring out;
    for (const auto& t : tracks) {
        if (!out.empty()) out += L",";
        out += t.language;
        if (t.isDefault) out += L"*";
    }
    return out;
}

static std::wstring subList(const std::vector<SubtitleTrack>& tracks) {
    std::wstring out;
    for (const auto& t : tracks) {
        if (!out.empty()) out += L",";
        out += t.language;
        if (!t.title.empty()) out += L"(" + t.title + L")";
        if (t.isDefault) out += L"*";
    }
    return out;
}

static std::wstring scoreText(double v) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%.1f", v);
    return buf;
}

// The audio track a player picks by default, same fallback rule as above.
static std::wstring defaultAudioLanguage(const CopyInfo& c) {
    for (const auto& t : c.audio)
        if (t.isDefault) return normalizeLanguage(t.language);
    return c.audio.empty() ? std::wstring() : normalizeLanguage(c.audio.front().language);
}

double CopyRules::score(CopyInfo& c, TitleKind kind) const {
    double s = 0;
    c.notes.clear();
    if (!c.hasDetail) {
        c.notes.push_back(L"no probe detail");
        return 0;
    }
    const bool anime = kind == TitleKind::Anime;

    // --- video encode ------------------------------------------------------
    // Compatibility first: an H.264 High@L4.1 file beats an HEVC file even when
    // the HEVC one is smaller, because it plays on every client in the house.
    // The weight is deliberately larger than the size step, so a level mismatch
    // is not lost in a resolution difference.
    if (codec) {
        const int rank = codecRank(c);
        s += rank * 24.0;
        std::wstring note = L"video: " + videoText(c);
        switch (rank) {
            case 4: note += L" (the preferred encode)"; break;
            case 3: note += L" (H.264 High, not level 4.1)"; break;
            case 2: note += L" (HEVC: smaller, but second choice)"; break;
            default: note += L" (not the preferred encode)"; break;
        }
        c.notes.push_back(note);
    }

    // --- size --------------------------------------------------------------
    if (height) {
        const int target = c.mediaType == L"MOVIE" ? movieHeight : tvHeight;
        const int h = static_cast<int>(c.height);
        if (h == target) {
            s += 30;
            c.notes.push_back(L"size: " + std::to_wstring(h) + L"p is the target");
        } else if (h > target) {
            s += 18;
            c.notes.push_back(L"size: " + std::to_wstring(h) + L"p is above the " +
                              std::to_wstring(target) + L"p target");
        } else if (h * 4 >= target * 3) {
            s += 10;
            c.notes.push_back(L"size: " + std::to_wstring(h) + L"p is below the " +
                              std::to_wstring(target) + L"p target");
        } else {
            c.notes.push_back(L"size: " + std::to_wstring(h) + L"p is well below the " +
                              std::to_wstring(target) + L"p target");
        }
    }

    // --- audio -------------------------------------------------------------
    // Which audio the viewer will hear, because that decides whether subtitles
    // are needed at all, and which subtitle track has to be the default one.
    const std::wstring mainLang = defaultAudioLanguage(c);
    const bool mainPreferred = preferredLanguage(mainLang, preferred);
    bool anyPreferredAudio = false;
    for (const auto& t : c.audio)
        if (preferredLanguage(t.language, preferred)) anyPreferredAudio = true;

    if (audio && !preferred.empty()) {
        if (anyPreferredAudio) {
            s += 25;
            c.notes.push_back(L"audio: has a preferred-language track");
        } else if (!c.audio.empty()) {
            const bool knownForeign = !mainLang.empty() && mainLang != L"und" && !mainPreferred;
            if (anime && knownForeign) {
                // The stated rule accepts the original language for anime, so
                // the loss is small here; the subtitle rules decide the rest.
                s -= 5;
                c.notes.push_back(L"anime: original-language audio, subtitles must carry it");
            } else if (knownForeign) {
                s -= 15;
                c.notes.push_back(L"audio: no preferred-language track");
            } else {
                // Untagged language: nothing to conclude, and a missing tag is
                // not a reason to prefer the other copy.
                c.notes.push_back(L"audio: no language tag to judge");
            }
        }
        if (mainPreferred) {
            s += 8;
            c.notes.push_back(L"audio: the track you hear by default is a preferred language");
        } else if (!c.audio.empty() && !anime && mainLang != L"und" && !mainLang.empty()) {
            s -= 5;
            c.notes.push_back(L"audio: the default track is " + mainLang);
        }
    }

    // --- subtitles ---------------------------------------------------------
    if (subs && !preferred.empty()) {
        bool anyPreferred = false, signs = false;
        for (const auto& t : c.subs) {
            if (preferredLanguage(t.language, preferred)) anyPreferred = true;
            if (isSignsTrack(t)) signs = true;
        }
        const SubtitleTrack* defSub = defaultSubtitleTrack(c);
        const bool defIsSigns = defSub && isSignsTrack(*defSub);
        const bool defIsDialogue = defSub && !isSignsTrack(*defSub) &&
                                   preferredLanguage(defSub->language, preferred);

        if (anyPreferred) {
            s += 15;
            c.notes.push_back(L"subs: has preferred-language subtitles");
        } else if (!c.subs.empty()) {
            s -= 15;
            c.notes.push_back(L"subs: none in a preferred language");
        } else if (audio && !c.audio.empty() && !anyPreferredAudio &&
                   !mainLang.empty() && mainLang != L"und") {
            // No subtitles and audio in a language this library does not follow:
            // nothing to watch. An untagged language is not treated as foreign.
            s -= 20;
            c.notes.push_back(L"subs: no subtitle tracks, and no audio in a preferred language");
        } else if (c.audio.empty()) {
            // No track information at all: say so, and let the other rules decide.
            c.notes.push_back(L"subs: no subtitle tracks, and no audio tracks to judge");
        } else {
            // No subtitles, but the audio is already one you understand. Most
            // of the curated library is store-bought m4v in exactly this shape,
            // and it is not worse for it, so this costs nothing.
            c.notes.push_back(L"subs: none, but the audio needs no translation");
        }

        if (anime) {
            if (signs) {
                s += 12;
                c.notes.push_back(L"anime: carries a signs/songs subtitle track");
            } else {
                s -= 8;
                c.notes.push_back(L"anime: no signs/songs track for on-screen text");
            }
            if (mainPreferred) {
                // The dialogue is already audible, so the track that should
                // switch itself on is the one translating signs and songs.
                if (defIsSigns) {
                    s += 12;
                    c.notes.push_back(L"anime: English audio and the signs/songs track is the default");
                } else if (signs) {
                    s -= 8;
                    c.notes.push_back(L"anime: English audio, but the dialogue track is the default");
                }
            } else {
                if (defIsDialogue) {
                    s += 12;
                    c.notes.push_back(L"anime: a preferred-language dialogue track is the default");
                } else if (anyPreferred) {
                    s -= 8;
                    c.notes.push_back(L"anime: the default subtitle is not the preferred-language dialogue");
                }
            }
        } else if (defIsDialogue) {
            s += 5;
            c.notes.push_back(L"subs: the default subtitle is a preferred language");
        }
    }

    return s;
}

// "Prefer H.264 v4.1" is the one preference that was stated without a trade-off,
// so it is not scored: it decides the pair outright. A copy in another codec
// cannot win on subtitles or bitrate; that is what the rule means.
int codecRuleWins(const CopyInfo& a, const CopyInfo& b) {
    const bool aPref = isPreferredH264(a), bPref = isPreferredH264(b);
    if (aPref == bPref) return 0;
    // Only against a copy that is not H.264 at all: between two H.264 encodes
    // the score already weighs profile and level.
    const auto h264 = [](const CopyInfo& c) {
        const std::wstring codec = toLowerAscii(c.videoCodec);
        return codec == L"h264" || codec == L"avc";
    };
    if (aPref && !h264(b)) return 1;
    if (bPref && !h264(a)) return 2;
    return 0;
}

Verdict decidePair(CopyPair& p, const CopyRules& rules) {
    const auto finish = [&](Verdict v) {
        // Two copies of one file look equal in size, and when the curated library
        // was not hashed that is all the report can say. Note it: the verdict is
        // a guess about identity, not a confirmed "same file".
        if (v != Verdict::Identical && p.plex.fileSize &&
            p.plex.fileSize == p.other.fileSize &&
            (p.plex.quickHash.empty() || p.other.quickHash.empty()))
            p.reasons.push_back(L"same size, unverified: one copy has no quick hash");
        return v;
    };
    // Two copies with the same quick hash are the same file twice; the rules
    // cannot prefer one and the answer would only waste a line of the report.
    const bool identical = !p.plex.quickHash.empty() &&
                           p.plex.quickHash == p.other.quickHash;
    const int codecWinner = rules.codec ? codecRuleWins(p.plex, p.other) : 0;
    if (identical) {
        p.verdict = L"identical copy";
        p.reasons.push_back(L"same quick hash: the two files are the same encode");
        return Verdict::Identical;
    }
    if (codecWinner) {
        p.verdict = codecWinner == 1 ? L"keep Plex" : L"keep uncurated";
        p.reasons.push_back(L"the H.264 High 4.1 copy wins by rule");
        return finish(codecWinner == 1 ? Verdict::Plex : Verdict::Other);
    }
    if (p.plex.score > p.other.score) {
        p.verdict = L"keep Plex";
        return finish(Verdict::Plex);
    }
    if (p.other.score > p.plex.score) {
        p.verdict = L"keep uncurated";
        return finish(Verdict::Other);
    }
    p.verdict = L"tie";
    return finish(Verdict::Tie);
}

TitleKind localTitleKind(const CopyInfo& c) {
    // Audio tagged Japanese / Chinese / Korean is a local signal, a title written
    // in CJK characters is another, and so is the folder this library keeps anime
    // in ("TV Anime Series"). CJK audio only counts when it is the audio you
    // would actually hear: a dubbed live-action release carries a Japanese track
    // among eight, and that does not make it anime.
    static const wchar_t* const kAsianAudio[] = {
        L"jpn", L"ja", L"chi", L"zho", L"zh", L"yue", L"kor", L"ko"
    };
    const auto cjkAudio = [](const std::wstring& lang) {
        const std::wstring n = normalizeLanguage(lang);
        for (const wchar_t* const want : kAsianAudio)
            if (normalizeLanguage(want) == n) return true;
        return false;
    };
    int cjkTracks = 0;
    for (const auto& t : c.audio)
        if (cjkAudio(t.language)) ++cjkTracks;
    if (cjkTracks && (cjkAudio(defaultAudioLanguage(c)) || cjkTracks * 2 >= (int)c.audio.size()))
        return TitleKind::Anime;
    for (wchar_t ch : c.title)
        if (ch >= 0x2E80 && ch <= 0x9FFF) return TitleKind::Anime; // CJK ranges
    // This library keeps anime under its own folder ("TV Anime Series"), so a
    // folder name saying so counts. Only folders are read: a live-action file
    // that happens to have the word in its name is not anime.
    const size_t dirEnd = c.path.find_last_of(L'\\');
    if (dirEnd == std::wstring::npos) return TitleKind::Unknown;
    size_t start = 0;
    while (start < dirEnd) {
        size_t slash = c.path.find(L'\\', start);
        if (slash == std::wstring::npos || slash > dirEnd) slash = dirEnd;
        const std::wstring seg = toLowerAscii(c.path.substr(start, slash - start));
        if (seg == L"anime" || seg.find(L"anime ") != std::wstring::npos ||
            seg.find(L" anime") != std::wstring::npos)
            return TitleKind::Anime;
        start = slash + 1;
    }
    return TitleKind::Unknown;
}

// Asks TMDB once per title and remembers the answer in the database. Only ever
// answers "is this animation" - whether it is anime specifically comes from the
// file itself, which is the part that decides the subtitle rules.
static bool tmdbAnimation(TmdbClient& tmdb, Database& db, const CopyInfo& c) {
    const bool isTv = c.mediaType == L"TV";
    const std::wstring key = (isTv ? L"TV|" : L"MOVIE|") + c.title + L"|" +
                             std::to_wstring(c.year.value_or(0));
    int cached = -999;
    std::wstring genres;
    if (db.tmdbGenreGet(key, cached, genres)) {
        if (cached >= 0) return cached == 1;
    }
    const TmdbGenreInfo g = tmdb.lookupGenres(c.title, c.year, isTv);
    if (!g.matched || !g.known) {
        db.tmdbGenrePut(key, -1, L""); // unknown, so it is not asked again either
        return false;
    }
    db.tmdbGenrePut(key, g.animation ? 1 : 0, joinWith(g.genres, L","));
    return g.animation;
}

CopyInfo& CopyPair::winner() { return plex.score >= other.score ? plex : other; }
CopyInfo& CopyPair::loser() { return plex.score >= other.score ? other : plex; }

std::vector<CopyPair> buildPlexPairs(const std::vector<MediaFile>& rows, const Config& cfg) {
    // The duplicates job's keying is reused deliberately: "the same title" has
    // to mean the same thing in both jobs, or the two reports disagree.
    const auto groups = buildDuplicateGroups(rows, cfg);
    std::vector<CopyPair> pairs;
    for (const auto& g : groups) {
        const MediaFile* plex = nullptr;
        const MediaFile* other = nullptr;
        for (const auto& f : g.files) {
            if (f.isPlex()) {
                if (!plex) plex = &f; // buildDuplicateGroups already ranked the group
            } else if (!other) {
                other = &f;
            }
        }
        if (!plex || !other) continue; // only one side of the comparison
        CopyPair p;
        p.group = g.kind + L" " + g.key;
        p.plex = copyFromRow(*plex);
        p.other = copyFromRow(*other);
        pairs.push_back(std::move(p));
    }
    std::sort(pairs.begin(), pairs.end(), [](const CopyPair& a, const CopyPair& b) {
        return a.plex.title < b.plex.title;
    });
    return pairs;
}

// What the two copies differ on, in the order the rules are weighed.
static void collectReasons(CopyPair& p) {
    auto diff = [&](const std::vector<std::wstring>& a, const std::vector<std::wstring>& b) {
        if (a == b) return;
        for (const auto& n : a) if (n != L"no probe detail") p.reasons.push_back(L"plex: " + n);
        for (const auto& n : b) if (n != L"no probe detail") p.reasons.push_back(L"new: " + n);
    };
    diff(p.plex.notes, p.other.notes);

    // Differences the rules deliberately do not score: only a viewer can tell
    // whether a conversion threw away colour or banding.
    if (!p.plex.videoHdr.empty() && p.other.videoHdr.empty())
        p.reasons.push_back(L"check by eye: Plex copy is " + p.plex.videoHdr +
                            L", the other copy is standard colour");
    if (p.plex.videoHdr.empty() && !p.other.videoHdr.empty())
        p.reasons.push_back(L"check by eye: the other copy is " + p.other.videoHdr +
                            L", the Plex copy is standard colour");
    if (!p.plex.pixFmt.empty() && !p.other.pixFmt.empty() && p.plex.pixFmt != p.other.pixFmt)
        p.reasons.push_back(L"check by eye: pixel format differs (" + p.plex.pixFmt +
                            L" vs " + p.other.pixFmt + L")");
}

JobOutcome jobComparePlex(JobContext& ctx) {
    const Config& cfg = ctx.cfg;
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const std::wstring script = L"plex_compare";

    if (cfg.plexDrives.empty()) {
        const std::wstring msg =
            L"No Plex drives are set. Add the folders the Plex library serves "
            L"under Settings > Plex drives, then run Scan Inventory.";
        log.warning(L"[PLEX] " + msg);
        return { false, msg };
    }

    auto rows = db.getFiles("media_type != ? AND status IN (?, ?)",
                            { SqlValue::of(std::wstring(L"UNKNOWN")),
                              SqlValue::of(std::wstring(status::PARSED)),
                              SqlValue::of(std::wstring(status::PLANNED)) });
    long long plexRows = 0;
    for (const auto& r : rows)
        if (r.isPlex()) ++plexRows;
    if (plexRows == 0) {
        const std::wstring msg =
            L"Nothing in the inventory came from a Plex drive. Set Settings > "
            L"Plex drives and run Scan Inventory first.";
        log.warning(L"[PLEX] " + msg);
        return { false, msg };
    }
    log.info(L"[PLEX] " + std::to_wstring(plexRows) + L" curated row(s) of " +
             std::to_wstring(rows.size()) + L" considered.");

    auto pairs = buildPlexPairs(rows, cfg);
    if (pairs.empty()) {
        const std::wstring msg = L"No title exists both in the Plex library and in the "
                                 L"uncurated files, so there is nothing to compare.";
        log.info(L"[PLEX] " + msg);
        return { true, msg };
    }
    log.info(L"[PLEX] " + std::to_wstring(pairs.size()) + L" title(s) exist on both sides.");

    std::unique_ptr<TmdbClient> tmdb;
    if (cfg.plexRuleAnime && !cfg.tmdbApiKey.empty())
        tmdb = std::make_unique<TmdbClient>(cfg);

    ctx.plan.columns = {
        L"group", L"anime", L"plex_id", L"plex_path", L"plex_video", L"plex_audio",
        L"plex_subs", L"plex_score", L"new_id", L"new_path", L"new_video", L"new_audio",
        L"new_subs", L"new_score", L"verdict", L"why"
    };

    const CopyRules rules = rulesFromConfig(cfg);
    long long keepPlex = 0, keepNew = 0, same = 0, ties = 0, probed = 0;
    size_t done = 0;
    for (auto& p : pairs) {
        if (ctx.cancelRequested())
            return { false, L"Comparison cancelled after " + std::to_wstring(done) +
                            L" title(s)" };
        // Old rows have no profile / track detail. Re-probing the pair is what
        // makes the rules work on an inventory scanned before this version.
        for (CopyInfo* side : { &p.plex, &p.other }) {
            if (!side->hasDetail && cfg.plexCompareProbe) {
                const ProbeResult probe = ffprobeInspect(side->path);
                if (probe.ok) ++probed;
                applyProbe(*side, probe);
            }
        }

        // Anime is decided locally where the file says so (CJK audio or title,
        // an Anime folder); TMDB only adds "this is animation", which does not
        // by itself change what the subtitle rules expect.
        p.titleKind = localTitleKind(p.plex);
        if (p.titleKind == TitleKind::Unknown) p.titleKind = localTitleKind(p.other);
        if (tmdb && p.titleKind == TitleKind::Unknown &&
            (tmdbAnimation(*tmdb, db, p.plex) || tmdbAnimation(*tmdb, db, p.other)))
            p.titleKind = TitleKind::Animation;

        p.plex.score = rules.score(p.plex, p.titleKind);
        p.other.score = rules.score(p.other, p.titleKind);
        collectReasons(p);

        const Verdict verdict = decidePair(p, rules);
        if (verdict == Verdict::Identical)   ++same;
        else if (verdict == Verdict::Plex)   ++keepPlex;
        else if (verdict == Verdict::Other)  ++keepNew;
        else                                 ++ties;

        ctx.plan.rows.push_back({
            p.group,
            p.titleKind == TitleKind::Anime    ? L"anime"
          : p.titleKind == TitleKind::Animation ? L"animation"
                                                : L"",
            std::to_wstring(p.plex.id), p.plex.path, videoText(p.plex),
            audioList(p.plex.audio), subList(p.plex.subs), scoreText(p.plex.score),
            std::to_wstring(p.other.id), p.other.path, videoText(p.other),
            audioList(p.other.audio), subList(p.other.subs), scoreText(p.other.score),
            p.verdict, joinWith(p.reasons, L"; ")
        });
        if (p.verdict != L"identical copy") {
            log.info(L"[PLEX] " + p.plex.title + L" (" + p.group + L"): " + p.verdict +
                     L" - Plex " + scoreText(p.plex.score) + L" vs new " +
                     scoreText(p.other.score));
        }
        ++done;
        ctx.report(static_cast<double>(done) / static_cast<double>(pairs.size()),
                   L"Compared " + std::to_wstring(done) + L" of " +
                   std::to_wstring(pairs.size()));
    }

    const auto written = writePlan(cfg, script, L"comparison", ctx.plan);
    ctx.stats.emplace_back(L"Plex copy better", keepPlex);
    ctx.stats.emplace_back(L"uncurated copy better", keepNew);
    ctx.stats.emplace_back(L"identical", same);
    ctx.stats.emplace_back(L"tie", ties);

    ctx.summary = std::to_wstring(pairs.size()) + L" title(s) compared: Plex copy better in " +
                  std::to_wstring(keepPlex) + L", uncurated copy better in " +
                  std::to_wstring(keepNew) + L", identical " + std::to_wstring(same) +
                  L", tied " + std::to_wstring(ties) + L" (" + std::to_wstring(probed) +
                  L" re-probed). Nothing was moved.";
    log.info(ctx.summary);
    log.info(L"[PLEX] Report: " + written.first);
    db.logAction(script, L"dry-run", L"compare", L"", ctx.summary, true);
    return { true, ctx.summary };
}

} // namespace mo
