// src/core/SplitFiles.cpp - see SplitFiles.h for what a split-file encode is
// and the order the three sources of truth are used in.
#include "core/SplitFiles.h"

#include "core/Ffprobe.h"
#include "core/PathSafety.h"
#include "core/RunTool.h"
#include "core/TextMatch.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <iomanip>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace mo {

const wchar_t* const kSplitScript = L"split_detect";

namespace {

// ---------------------------------------------------------------------------
// Small formatting helpers (the plan table and the database both hold these
// numbers as text, in the same shape the pipeline wrote to its CSVs)
// ---------------------------------------------------------------------------
std::wstring fmtNum(double v, int digits) {
    std::wostringstream os;
    os << std::fixed << std::setprecision(digits) << v;
    return os.str();
}

std::wstring fmtNums(const std::vector<double>& v, int digits) {
    std::vector<std::wstring> parts;
    parts.reserve(v.size());
    for (double x : v) parts.push_back(fmtNum(x, digits));
    return joinWith(parts, L",");
}

// "26:14" for a duration column: shorter than "1574.0 s" and just as exact for
// a human reading a grid.
std::wstring fmtDuration(double seconds) {
    if (seconds <= 0) return std::wstring();
    const int s = static_cast<int>(std::lround(seconds));
    std::wostringstream os;
    if (s >= 3600) os << (s / 3600) << L":";
    os << std::setfill(L'0') << std::setw(2) << (s % 3600) / 60 << L":"
       << std::setw(2) << (s % 60);
    return os.str();
}

std::wstring trimSeparators(const std::wstring& s, const wchar_t* extra = L"") {
    const std::wstring cut = L" .-_" + std::wstring(extra);
    size_t b = 0, e = s.size();
    while (b < e && cut.find(s[b]) != std::wstring::npos) ++b;
    while (e > b && cut.find(s[e - 1]) != std::wstring::npos) --e;
    return s.substr(b, e - b);
}

std::wstring dotsToSpaces(const std::wstring& s) {
    std::wstring out = s;
    std::replace(out.begin(), out.end(), L'.', L' ');
    while (out.find(L"  ") != std::wstring::npos) out.replace(out.find(L"  "), 2, L" ");
    return trimWs(out);
}

// ---------------------------------------------------------------------------
// 1. The name
// ---------------------------------------------------------------------------
// The junk zone. A release name is "<series> S01E29E30 <titles> 1080p DSNP
// WEB-DL DDP5.1 H.264-LAZY": everything from the first resolution token on is
// encoding chatter, and the episode titles end there.
const std::wregex& reResolutionTag() {
    static const std::wregex r(L"\\b\\d{3,4}p\\b", std::regex::icase);
    return r;
}

// SxxEy plus an optional second Ezz. "E29E30", "E01-E02", "E01 - E02" and
// "E01.E02" all match; a second number with no E in front of it does not, and
// across 800 real split files that spelling never appeared.
const std::wregex& reEpisodeToken() {
    static const std::wregex r(
        L"S(\\d{1,2})[\\s._-]*E(\\d{1,3})(?:[\\s._-]*E(\\d{1,3}))?", std::regex::icase);
    return r;
}

const std::wregex& reYearInParens() {
    static const std::wregex r(L"\\((19\\d{2}|20\\d{2})\\)");
    return r;
}

const std::wregex& reAnyYear() {
    static const std::wregex r(L"\\b(19\\d{2}|20\\d{2})\\b");
    return r;
}

// "SuperKitties (2021) S01 E52" style folder names, when the prefix has to come
// from the folder because the file is named "S01E01-E02-Title.mkv".
const std::wregex& reSeasonTokenLoose() {
    static const std::wregex r(L"\\bS\\d{1,2}(?:[\\s._-]*E\\d+)?\\b", std::regex::icase);
    return r;
}

} // namespace

int splitPartCount(int firstEpisode, int lastEpisode) {
    int n = lastEpisode - firstEpisode + 1;
    if (n < 2) n = 2;
    if (n > 4) n = 4;
    return n;
}

SplitNameInfo parseSplitName(const std::wstring& fileStem, const std::wstring& folderName) {
    SplitNameInfo info;
    std::wsmatch m;

    std::wstring core = fileStem;
    if (std::regex_search(core, m, reResolutionTag()))
        core = core.substr(0, m.position());
    core = trimSeparators(core);
    if (core.empty()) return info;

    if (!std::regex_search(core, m, reEpisodeToken())) return info;
    info.core = core;
    const size_t tokStart = static_cast<size_t>(m.position());
    const size_t tokEnd = tokStart + static_cast<size_t>(m.length());
    info.prefix = trimSeparators(core.substr(0, tokStart));
    info.titleRegion = trimSeparators(core.substr(tokEnd));

    info.season = std::stoi(m[1].str());
    info.firstEpisode = std::stoi(m[2].str());
    const bool secondListed = m[3].matched && !m[3].str().empty();
    if (secondListed) {
        info.lastEpisode = std::stoi(m[3].str());
        info.parts = splitPartCount(info.firstEpisode, info.lastEpisode);
        info.multiEpisode = info.parts >= 2;
    } else {
        info.lastEpisode = info.firstEpisode;
        info.parts = 1;
    }

    // No prefix means the folder carries the series name. Strip its year, its
    // own resolution chatter and its own SxxEyy before using it.
    if (info.prefix.empty() && !folderName.empty()) {
        std::wstring base = folderName;
        std::wsmatch fm;
        if (std::regex_search(base, fm, reYearInParens())) {
            info.year = std::stoi(fm[1].str());
            base = std::regex_replace(base, reYearInParens(), L"");
        }
        std::wsmatch jm;
        if (std::regex_search(base, jm, reResolutionTag()))
            base = base.substr(0, jm.position());
        std::wsmatch sm;
        if (std::regex_search(base, sm, reSeasonTokenLoose()))
            base = base.substr(0, sm.position());
        base = trimSeparators(base, L"()/");
        if (!base.empty()) {
            for (auto& ch : base) if (ch == L' ') ch = L'.';
            info.prefix = base;
            info.prefixFromFolder = true;
        }
    }

    // The year is part of the prefix for releases like "Aquaman.1967.S01E01...".
    // Take it out of the query but remember it, because TVDB has an "Aquaman"
    // from 1967 and one from 2021 and the year is what tells them apart.
    std::wstring prefixNoYear = info.prefix;
    std::wsmatch ym;
    if (std::regex_search(info.prefix, ym, reAnyYear())) {
        const size_t at = static_cast<size_t>(ym.position());
        info.year = std::stoi(ym[1].str());
        prefixNoYear = info.prefix.substr(0, at) + L" " +
                       info.prefix.substr(at + static_cast<size_t>(ym.length()));
    } else if (!info.year && !folderName.empty()) {
        if (std::regex_search(folderName, ym, reYearInParens()))
            info.year = std::stoi(ym[1].str());
    }
    info.seriesQuery = dotsToSpaces(prefixNoYear);
    return info;
}

bool isMultiEpisodeName(const std::wstring& filePath) {
    return parseSplitName(baseNameOf(filePath), baseNameOf(dirNameOf(filePath))).multiEpisode;
}

namespace {

// ---------------------------------------------------------------------------
// 2. Black frames
// ---------------------------------------------------------------------------
const std::regex& reBlackDetect() {
    static const std::regex r(
        R"(black_start:([0-9]+(?:\.[0-9]+)?)\s+black_end:([0-9]+(?:\.[0-9]+)?))");
    return r;
}

// Runs ffmpeg once for one window. `pathForm` is what the tool is handed: the
// plain path first, the \\?\ form on a retry, because a path past MAX_PATH is
// refused by some tools with an error that looks like "unrecognized file type".
ToolRun ffmpegBlackRun(const std::wstring& exe, const std::wstring& pathForm,
                       const ScanWindow& window, double minBlackSeconds,
                       int pixelThresholdPercent, int timeoutSeconds) {
    std::vector<std::wstring> args{ L"-hide_banner", L"-copyts" };
    if (window.start > 0.0) {
        args.push_back(L"-ss");
        args.push_back(fmtNum(window.start, 3));
    }
    args.push_back(L"-t");
    args.push_back(fmtNum(window.end - window.start, 3));
    args.push_back(L"-i");
    args.push_back(pathForm);
    // Down to 160 px wide at 12 fps: blackdetect is a per-pixel test, and a
    // 45-minute 1080p file decoded at full rate would take longer to scan than
    // the encode it is guiding.
    std::wostringstream vf;
    vf << L"scale=160:-2,fps=12,blackdetect=d=" << std::fixed << std::setprecision(3)
       << minBlackSeconds << L":pix_th=" << std::setprecision(2)
       << (static_cast<double>(pixelThresholdPercent) / 100.0);
    args.push_back(L"-vf");
    args.push_back(vf.str());
    args.push_back(L"-an");
    args.push_back(L"-f");
    args.push_back(L"null");
    args.push_back(L"NUL");
    return runTool(exe, args, timeoutSeconds);
}

// The last lines of a tool's output, for an error message that has to say
// something useful without pasting a megabyte of progress into the log.
std::wstring tailOfOutput(const std::string& out, size_t chars = 300) {
    std::string tail = out.size() > chars ? out.substr(out.size() - chars) : out;
    std::replace(tail.begin(), tail.end(), '\r', ' ');
    std::replace(tail.begin(), tail.end(), '\n', ' ');
    return wideFromUtf8(tail);
}

// Greedy ordered assignment of candidates to targets: take the candidate
// nearest each target in turn, never going backwards and never closer than
// minGap to the seam before it. Episode order in the file is fixed, so a
// candidate set that only works by being used out of order is not a plan.
std::optional<std::vector<double>> pickNearestOrdered(const std::vector<double>& pool,
                                                      const std::vector<double>& targets,
                                                      double lo, double hi,
                                                      double minGap) {
    std::vector<double> chosen;
    double used = -1e18;
    for (double t : targets) {
        std::optional<double> best;
        double bestDist = 1e18;
        for (double c : pool) {
            if (c < lo || c > hi || c <= used + minGap) continue;
            const double d = std::fabs(c - t);
            if (d < bestDist) { best = c; bestDist = d; }
        }
        if (!best) return std::nullopt;
        chosen.push_back(*best);
        used = *best;
    }
    return chosen;
}

// The nearest sufficiently long black inside a window, as its midpoint.
std::optional<double> nearestSoftSeam(const std::vector<BlackInterval>& merged,
                                      double target, double minBlackSeconds,
                                      double lo, double hi) {
    std::optional<double> best;
    double bestDist = 1e18;
    for (const auto& iv : merged) {
        if (iv.end - iv.start < minBlackSeconds) continue;
        const double mid = (iv.start + iv.end) / 2.0;
        if (mid <= lo || mid >= hi) continue;
        const double d = std::fabs(mid - target);
        if (d < bestDist) { best = mid; bestDist = d; }
    }
    return best;
}

} // namespace

std::vector<BlackInterval> parseBlackDetect(const std::string& ffmpegOutput) {
    std::vector<BlackInterval> out;
    for (auto it = std::sregex_iterator(ffmpegOutput.begin(), ffmpegOutput.end(), reBlackDetect());
         it != std::sregex_iterator(); ++it) {
        BlackInterval iv;
        iv.start = std::stod((*it)[1].str());
        iv.end = std::stod((*it)[2].str());
        if (iv.end >= iv.start) out.push_back(iv);
    }
    return out;
}

std::vector<BlackInterval> mergeBlackIntervals(const std::vector<BlackInterval>& intervals,
                                               double maxGapSeconds) {
    auto sorted = intervals;
    std::sort(sorted.begin(), sorted.end(),
              [](const BlackInterval& a, const BlackInterval& b) {
                  return a.start < b.start;
              });
    std::vector<BlackInterval> out;
    for (const auto& iv : sorted) {
        if (!out.empty() && iv.start - out.back().end <= maxGapSeconds)
            out.back().end = std::max(out.back().end, iv.end);
        else
            out.push_back(iv);
    }
    return out;
}

CutOptions cutOptionsFrom(const Config& cfg) {
    CutOptions o;
    o.minBlackSeconds = cfg.splitBlackSeconds;
    o.pixelThresholdPercent = cfg.splitBlackPixelPercent;
    o.windowSeconds = cfg.splitScanWindowSeconds;
    o.allowEstimatedCuts = cfg.splitAllowEstimatedCuts;
    o.scanTimeoutSeconds = cfg.splitScanTimeoutSeconds;
    return o;
}

std::vector<ScanWindow> blackScanWindows(double duration, const CutOptions& opt) {
    std::vector<ScanWindow> out;
    if (duration <= 0.0) return out;
    if (duration < opt.fullScanSeconds) {
        out.push_back({0.0, duration});
        return out;
    }
    const double w = std::max(30.0, opt.windowSeconds);
    // Head, middle, tail: the intro and the credits are at the ends, and one
    // window in the middle is where a two-episode seam has to be. Scanning all
    // 45 minutes costs about ten times this and finds nothing else.
    out.push_back({0.0, std::min(w, duration)});
    out.push_back({std::max(0.0, duration / 2.0 - w), std::min(duration, duration / 2.0 + w)});
    out.push_back({std::max(duration - w, duration * 0.5), duration});
    return out;
}

std::vector<BlackInterval> scanBlackFrames(const std::wstring& path, const ScanWindow& window,
                                           double minBlackSeconds, int pixelThresholdPercent,
                                           int timeoutSeconds, std::wstring* errorOut) {
    if (errorOut) errorOut->clear();
    const std::wstring exe = findTool(L"ffmpeg");
    if (exe.empty()) {
        if (errorOut) *errorOut = L"ffmpeg not found on PATH";
        return {};
    }
    ToolRun run = ffmpegBlackRun(exe, path, window, minBlackSeconds,
                                 pixelThresholdPercent, timeoutSeconds);
    if (!run.started || run.timedOut) {
        if (errorOut) *errorOut = run.error;
        return {};
    }
    // HandBrake is the tool that cannot open a path at MAX_PATH; ffmpeg is not,
    // but a refusal at that length is worth one retry with the extended prefix
    // before it is called a bad file.
    if (run.output.find("black_start") == std::string::npos && path.size() >= 260) {
        const ToolRun retry = ffmpegBlackRun(exe, apiPath(path), window, minBlackSeconds,
                                             pixelThresholdPercent, timeoutSeconds);
        if (retry.output.find("black_start") != std::string::npos) run = retry;
    }
    if (run.output.find("black_start") == std::string::npos && run.exitCode != 0) {
        if (errorOut)
            *errorOut = L"ffmpeg blackdetect failed (exit " + std::to_wstring(run.exitCode) +
                        L"): " + tailOfOutput(run.output);
        return {};
    }
    return parseBlackDetect(run.output);
}

std::vector<double> runtimeRatios(const std::vector<double>& runtimes) {
    const size_t n = runtimes.size();
    if (n == 0) return {};
    std::vector<double> ratios(n, 1.0 / static_cast<double>(n));
    double sum = 0.0;
    for (double r : runtimes) {
        // One unknown runtime and the whole set is useless: a ratio built from
        // "11 minutes, unknown, 11 minutes" would put the missing episode at
        // zero length. An even split is the honest answer.
        if (!(r > 0.0)) return ratios;
        sum += r;
    }
    if (sum <= 0.0) return ratios;
    for (size_t i = 0; i < n; ++i) ratios[i] = runtimes[i] / sum;
    return ratios;
}

std::vector<double> seamTargets(double spanStart, double spanEnd,
                                const std::vector<double>& ratios) {
    std::vector<double> out;
    const double span = spanEnd - spanStart;
    double cum = 0.0;
    for (size_t k = 0; k + 1 < ratios.size(); ++k) {
        cum += ratios[k];
        out.push_back(spanStart + span * cum);
    }
    return out;
}

CutPlan planCutBounds(double duration, int parts, const std::vector<double>& runtimes,
                      const std::vector<BlackInterval>& intervals, const CutOptions& opt,
                      const SoftScanFn& softScan) {
    CutPlan p;
    p.duration = duration;
    p.parts = parts;
    p.status = L"error";
    if (parts < 2) { p.error = L"not a multi-episode file"; return p; }
    if (duration <= 0.0) { p.error = L"duration unknown"; return p; }

    const auto merged = mergeBlackIntervals(intervals, 2.0);
    if (merged.empty()) p.notes.push_back(L"no blacks found in the scanned windows");

    const bool hasRuntimes = runtimes.size() == static_cast<size_t>(parts);
    std::vector<double> ratios(parts, 1.0 / static_cast<double>(parts));
    if (hasRuntimes) {
        auto r = runtimeRatios(runtimes);
        if (r.size() == ratios.size()) ratios = r;
    }

    // ---- the two ends of the content -------------------------------------
    // Content starts at the END of the first intro black and ends at the START of
    // the LAST black in the tail window - the last one, not the first, so a credit
    // bumper inside that window cannot cut the final episode short of its own
    // ending. Both searches keep their candidates: which of them can be used
    // together is decided below, not on the spot.
    const double need = opt.edgePadding * 2.0;   // the span the two edges must leave
    const auto introOk = [&](const BlackInterval& iv) {
        return iv.start >= opt.introStartMin && iv.start <= opt.introStartMax &&
               iv.end <= opt.introEndMax;
    };
    const auto tailOk = [&](const BlackInterval& iv) {
        return iv.start >= duration - opt.tailWindow &&
               iv.start <= duration - opt.endGuardSeconds;
    };
    std::vector<double> introEnds;    // candidate content starts, in file order
    std::vector<double> tailStarts;   // candidate content ends, in file order
    for (const auto& iv : merged) {
        if (introOk(iv)) introEnds.push_back(iv.end);
        if (tailOk(iv)) tailStarts.push_back(iv.start);
    }
    const bool introFromScan = !introEnds.empty();
    const bool tailFromScan = !tailStarts.empty();
    if ((!introFromScan || !tailFromScan) && softScan) {
        // The looser pass, and only for the end the strict pass could not place:
        // re-scanning a window that already gave an answer costs the same ffmpeg
        // time for nothing.
        if (!introFromScan) {
            const auto soft = mergeBlackIntervals(softScan(0.0, opt.introSoftWindow), 2.0);
            for (const auto& iv : soft) {
                if (iv.start >= 10.0 && iv.end <= opt.introSoftWindow - 10.0) {
                    introEnds.push_back(iv.end);
                    p.notes.push_back(L"intro found by soft scan");
                    break;
                }
            }
        }
        if (!tailFromScan) {
            const auto soft = mergeBlackIntervals(
                softScan(std::max(0.0, duration - opt.tailSoftWindow), duration), 2.0);
            for (const auto& iv : soft) {
                if (iv.start <= duration - opt.endGuardSeconds) {
                    if (tailStarts.empty()) tailStarts.push_back(iv.start);
                    else tailStarts.back() = iv.start;   // the last one, as above
                    p.notes.push_back(L"end found by soft scan");
                }
            }
        }
    }

    // ---- one black cannot be both ends (0.19.1) ---------------------------
    // The intro window reaches 260 s into the file and the tail window starts 250 s
    // before the end, so on a file under about eight minutes the same gap answers
    // both searches, and a span measured from that gap to itself is no span at all:
    // such a file used to stop as *content span too short to split*, which is what
    // the short test samples did. One gap is one seam, not two edges, so the edges
    // fall back one at a time - whichever single edge still leaves a span is kept,
    // and if neither does, the ends of the file are used and the gap's midpoint is
    // left in the seam pool below to be cut there.
    double spanStart = 0.0;
    double spanEnd = duration;
    bool paired = false;
    for (const double s : introEnds) {                    // earliest workable intro
        for (size_t j = tailStarts.size(); j-- > 0;) {    // latest workable credits
            if (tailStarts[j] > s + need) {
                spanStart = s;
                spanEnd = tailStarts[j];
                paired = true;
                break;
            }
        }
        if (paired) break;
    }
    if (!paired) {
        if (!introEnds.empty() && duration > introEnds.front() + need) {
            // Keeping the intro cut is the better of the two: the credits that
            // follow the last episode stay in the last part rather than being
            // published as part of it.
            spanStart = introEnds.front();
            spanEnd = duration;
            if (!tailStarts.empty())
                p.notes.push_back(L"credits edge dropped: too close to the intro black");
            p.notes.push_back(L"content taken to file end");
        } else if (!tailStarts.empty() && tailStarts.back() > need) {
            spanStart = 0.0;
            spanEnd = tailStarts.back();
            if (!introEnds.empty())
                p.notes.push_back(L"intro edge dropped: too close to the credits black");
            // Keeping the front of the file is the safe answer: if there is an intro
            // and it is not used, it stays in part 1 rather than being cut off.
            p.notes.push_back(L"content taken from file start");
        } else {
            spanStart = 0.0;
            spanEnd = duration;
            if (!introEnds.empty() || !tailStarts.empty())
                p.notes.push_back(L"one black is both the first and the last: cut there");
            p.notes.push_back(L"content taken from file start");
            p.notes.push_back(L"content taken to file end");
        }
    }
    if (spanEnd <= spanStart + need) {
        p.error = L"content span too short to split: " + fmtNum(spanEnd - spanStart, 1) +
                  L" s of content, " + fmtNum(need, 0) +
                  L" s needed for the edge padding at each end";
        return p;
    }

    const double span = spanEnd - spanStart;
    const double lo = spanStart + opt.edgePadding;
    const double hi = spanEnd - opt.edgePadding;
    const auto targets = seamTargets(spanStart, spanEnd, ratios);

    // ---- internal seams: the midpoints of the blacks inside the span -----
    std::vector<double> pool;
    for (const auto& iv : merged) {
        const double mid = (iv.start + iv.end) / 2.0;
        if (mid > lo && mid < hi) pool.push_back(mid);
    }
    std::sort(pool.begin(), pool.end());
    pool.erase(std::unique(pool.begin(), pool.end()), pool.end());

    std::optional<std::vector<double>> chosen;
    if (pool.size() >= static_cast<size_t>(parts - 1)) {
        const double minGap = std::max(opt.minSeamGap, span / (8.0 * parts));
        chosen = pickNearestOrdered(pool, targets, lo, hi, minGap);
        // A pool that can be made to fit only by landing a long way from every
        // target is describing bumpers, not episode seams.
        if (chosen) {
            double worst = 0.0;
            for (size_t i = 0; i < chosen->size(); ++i)
                worst = std::max(worst, std::fabs((*chosen)[i] - targets[i]));
            if (worst > opt.maxTargetErrorFraction * span) chosen.reset();
        }
    }

    if (!chosen && opt.allowEstimatedCuts && softScan) {
        const double halfWindow = std::min(opt.softSeamMaxOffset, span / (2.0 * parts));
        std::vector<double> softSeams;
        bool ok = !targets.empty();
        for (double t : targets) {
            const auto soft = mergeBlackIntervals(
                softScan(std::max(0.0, t - halfWindow), std::min(duration, t + halfWindow)), 2.0);
            const auto c = nearestSoftSeam(soft, t, opt.softMinBlackSeconds, lo, hi);
            if (!c) { ok = false; break; }
            softSeams.push_back(*c);
        }
        if (ok) {
            chosen = softSeams;
            p.notes.push_back(L"seams found by soft fade scan");
        }
    }

    if (!chosen) {
        if (!opt.allowEstimatedCuts) {
            p.status = L"flag";
            p.error = L"no seam found, and estimated cuts are switched off";
            return p;
        }
        chosen = targets;
        p.notes.push_back(L"even split at the runtime proportions");
    }

    p.bounds.push_back(spanStart);
    for (double c : *chosen) p.bounds.push_back(c);
    p.bounds.push_back(spanEnd);
    if (p.bounds.size() != static_cast<size_t>(parts + 1)) {
        p.error = L"cut plan is the wrong shape";
        p.notes.clear();
        p.bounds.clear();
        return p;
    }
    for (int i = 0; i < parts; ++i)
        p.lengths.push_back(p.bounds[static_cast<size_t>(i + 1)] - p.bounds[static_cast<size_t>(i)]);

    // ---- sanity: do the parts look like the episodes they claim to be? ----
    if (hasRuntimes) {
        const double content = p.bounds.back() - p.bounds.front();
        for (int i = 0; i < parts; ++i) {
            const double want = content * ratios[static_cast<size_t>(i)];
            if (std::fabs(p.lengths[static_cast<size_t>(i)] - want) > 0.30 * content / parts) {
                p.notes.push_back(L"part " + std::to_wstring(i + 1) + L" off proportion");
                break;
            }
        }
    }
    const double longest = *std::max_element(p.lengths.begin(), p.lengths.end());
    const double shortest = *std::min_element(p.lengths.begin(), p.lengths.end());
    if (longest - shortest > 0.55 * longest) {
        p.notes.push_back(L"part lengths differ a lot: " + fmtNums(p.lengths, 0));
    }

    p.ok = true;
    p.status = p.notes.empty() ? L"ok" : L"flag";
    return p;
}

// ---------------------------------------------------------------------------
// 3. What each part is called, and where its file goes
// ---------------------------------------------------------------------------
std::wstring sanitizeEpisodeTitle(const std::wstring& name) {
    std::wstring out;
    for (wchar_t ch : name) {
        if (ch == L'/' || ch == L'\\') ch = L'-';
        if (ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' ||
            ch == L'|' || ch == L'?' || ch == L'*') continue;
        if (ch == L'\t' || ch == L'\n' || ch == L'\r') ch = L' ';
        out += ch;
    }
    while (out.find(L"  ") != std::wstring::npos) out.replace(out.find(L"  "), 2, L" ");
    out = trimWs(out);
    while (!out.empty() && out.back() == L'.') out.pop_back();
    for (auto& ch : out) if (ch == L' ') ch = L'.';
    return out;
}

std::wstring episodeToken(int season, int episode) {
    std::wostringstream os;
    const int width = std::max(2, static_cast<int>(std::to_wstring(std::abs(episode)).size()));
    os << L"S" << std::setfill(L'0') << std::setw(2) << season
       << L"E" << std::setw(width) << episode;
    return os.str();
}

std::pair<std::wstring, std::wstring> splitTitleRegion(const std::wstring& region) {
    const auto clean = [](std::vector<std::wstring> xs) {
        std::vector<std::wstring> keep;
        for (auto& x : xs) {
            const std::wstring t = trimWs(x);
            if (!t.empty()) keep.push_back(t);
        }
        return joinWith(keep, L" ");
    };
    if (region.find(L'.') == std::wstring::npos) {
        const auto toks = splitOn(region, L' ');
        for (const wchar_t* sep : { L"AND", L"&" }) {
            std::vector<size_t> at;
            for (size_t i = 0; i < toks.size(); ++i)
                if (toks[i] == sep) at.push_back(i);
            if (at.size() != 1) continue;
            const auto a = clean(std::vector<std::wstring>(toks.begin(), toks.begin() + at[0]));
            const auto b = clean(std::vector<std::wstring>(toks.begin() + at[0] + 1, toks.end()));
            if (!a.empty() && !b.empty()) return { a, b };
        }
        return {};
    }

    const auto toks = splitOn(region, L'.');
    for (const wchar_t* sep : { L"&", L"-", L"\u2013" }) {
        std::vector<size_t> at;
        for (size_t i = 0; i < toks.size(); ++i)
            if (trimWs(toks[i]) == sep) at.push_back(i);
        if (at.size() != 1) continue;
        const auto a = clean(std::vector<std::wstring>(toks.begin(), toks.begin() + at[0]));
        const auto b = clean(std::vector<std::wstring>(toks.begin() + at[0] + 1, toks.end()));
        if (!a.empty() && !b.empty()) return { a, b };
    }
    // "A&B" written inside one token: the separator is inside it, not between.
    std::vector<size_t> amp;
    for (size_t i = 0; i < toks.size(); ++i)
        if (toks[i].find(L'&') != std::wstring::npos) amp.push_back(i);
    if (amp.size() == 1) {
        const auto halves = splitOn(toks[amp[0]], L'&');
        if (halves.size() == 2) {
            std::vector<std::wstring> left(toks.begin(), toks.begin() + amp[0]);
            left.push_back(halves[0]);
            std::vector<std::wstring> right{ halves[1] };
            right.insert(right.end(), toks.begin() + amp[0] + 1, toks.end());
            const auto a = clean(left), b = clean(right);
            if (!a.empty() && !b.empty()) return { a, b };
        }
    }
    return {};
}

namespace {

// Longest-common-subsequence ratio, in [0,1]. The pipeline used Python's
// difflib.SequenceMatcher, whose ratio is the same shape (twice the matching
// characters over the total length); LCS is the same measure computed the
// textbook way, and on the strings this compares - an episode title against a
// window of the release's title region, both flattened to letters and digits -
// the two agree at the 0.85 acceptance line.
double similarityRatio(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty()) return 0.0;
    std::vector<uint16_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = 0;
        for (size_t j = 1; j <= b.size(); ++j)
            cur[j] = (a[i - 1] == b[j - 1]) ? prev[j - 1] + 1
                                            : std::max<uint16_t>(prev[j], cur[j - 1]);
        std::swap(prev, cur);
    }
    const double m = prev[b.size()];
    return (2.0 * m) / static_cast<double>(a.size() + b.size());
}

// Character multiset overlap: the cheap prefilter that keeps the window scan
// from scoring a window that cannot possibly match.
double sharedCharFraction(const std::wstring& needle, const std::wstring& window) {
    int counts[128] = {};
    for (wchar_t ch : needle) if (ch < 128) ++counts[ch];
    double shared = 0.0;
    for (wchar_t ch : window) {
        if (ch < 128 && counts[ch] > 0) { --counts[ch]; ++shared; }
    }
    return needle.empty() ? 0.0 : shared / static_cast<double>(needle.size());
}

// Where `needle` best fits inside `hay`: its position, or nothing when the best
// fit is below the acceptance line. Non-overlapping placement (occupied ranges)
// keeps two episode titles from matching the same stretch of the release name.
std::optional<size_t> bestWindowPos(const std::wstring& hay, const std::wstring& needle,
                                    const std::vector<std::pair<size_t, size_t>>& occupied) {
    if (needle.empty() || hay.size() < needle.size()) return std::nullopt;
    const auto usable = [&](size_t at) {
        for (const auto& o : occupied)
            if (!(at >= o.second || at + needle.size() <= o.first)) return false;
        return true;
    };
    const size_t windows = hay.size() - needle.size();
    for (size_t i = 0; i <= windows; ++i) {
        if (hay.compare(i, needle.size(), needle) == 0 && usable(i))
            return i;
    }
    double bestRatio = 0.0;
    std::optional<size_t> best;
    for (size_t i = 0; i <= windows; ++i) {
        const std::wstring win = hay.substr(i, needle.size());
        if (sharedCharFraction(needle, win) < 0.8) continue;
        if (!usable(i)) continue;
        const double r = similarityRatio(needle, win);
        if (r > bestRatio) { bestRatio = r; best = i; }
    }
    if (best && bestRatio >= 0.85) return best;
    return std::nullopt;
}

// TVDB episode names that appear in the release's title region, in the order
// they appear there. Exact substrings first, then a fuzzy window fill.
std::vector<std::pair<int, int>> titleRegionMatches(
        const std::map<std::pair<int, int>, TvdbEpisode>& episodes,
        const std::wstring& titleRegion,
        int maxHits) {
    const std::wstring flatRegion = normalizeTitle(titleRegion);
    if (flatRegion.empty()) return {};

    struct Hit { size_t pos; size_t len; std::pair<int, int> key; };
    std::vector<Hit> exact;
    std::vector<std::pair<std::wstring, std::pair<int, int>>> fuzzy;
    for (const auto& kv : episodes) {
        if (kv.first.first < 0 || kv.first.second <= 0) continue;
        const std::wstring flatName = normalizeTitle(kv.second.name);
        if (flatName.size() < 4) continue;
        const size_t at = flatRegion.find(flatName);
        if (at != std::wstring::npos) exact.push_back({ at, flatName.size(), kv.first });
        else fuzzy.emplace_back(flatName, kv.first);
    }

    std::sort(exact.begin(), exact.end(), [](const Hit& a, const Hit& b) {
        if (a.pos != b.pos) return a.pos < b.pos;
        return a.len > b.len;
    });
    std::vector<Hit> kept;
    std::vector<std::pair<size_t, size_t>> occupied;
    for (const auto& h : exact) {
        bool clash = false;
        for (const auto& o : occupied)
            if (!(h.pos >= o.second || h.pos + h.len <= o.first)) { clash = true; break; }
        if (clash) continue;
        kept.push_back(h);
        occupied.emplace_back(h.pos, h.pos + h.len);
        if (static_cast<int>(kept.size()) >= maxHits) break;
    }

    // The fill-up is capped at two hits because that is what the working
    // pipeline did, and its 1,669 outputs were audited against that rule: a
    // three-episode file therefore keeps the numbering its name spells, and
    // gets its names from TVDB by number. Changing the cap changes results that
    // have already been checked, so it is a decision, not a detail.
    if (static_cast<int>(kept.size()) < maxHits && !fuzzy.empty()) {
        std::vector<Hit> found;
        for (const auto& f : fuzzy) {
            const auto pos = bestWindowPos(flatRegion, f.first, occupied);
            if (pos) found.push_back({ *pos, f.first.size(), f.second });
        }
        std::sort(found.begin(), found.end(), [](const Hit& a, const Hit& b) {
            if (a.pos != b.pos) return a.pos < b.pos;
            return a.len > b.len;
        });
        for (const auto& h : found) {
            if (static_cast<int>(kept.size()) >= maxHits) break;
            bool clash = false;
            for (const auto& o : occupied)
                if (!(h.pos >= o.second || h.pos + h.len <= o.first)) { clash = true; break; }
            if (clash) continue;
            kept.push_back(h);
            occupied.emplace_back(h.pos, h.pos + h.len);
        }
    }

    std::sort(kept.begin(), kept.end(), [](const Hit& a, const Hit& b) { return a.pos < b.pos; });
    std::vector<std::pair<int, int>> out;
    out.reserve(kept.size());
    for (const auto& h : kept) out.push_back(h.key);
    return out;
}

} // namespace

std::vector<SplitEpisodeRef> matchSplitEpisodes(
        const std::map<std::pair<int, int>, TvdbEpisode>& episodes,
        const SplitNameInfo& name,
        std::vector<std::wstring>& notesOut) {
    const int parts = std::max(1, name.parts);
    std::vector<std::pair<int, int>> expected;
    for (int i = 0; i < parts; ++i) expected.emplace_back(name.season, name.firstEpisode + i);

    const auto hits = titleRegionMatches(episodes, name.titleRegion, 2);
    std::optional<std::vector<std::pair<int, int>>> seg;
    if (static_cast<int>(hits.size()) == parts) {
        seg = hits;
        if (hits != expected) {
            std::vector<std::wstring> labels;
            for (const auto& k : hits)
                labels.push_back(L"S" + std::to_wstring(k.first) + L"E" + std::to_wstring(k.second));
            notesOut.push_back(L"renumbered by TVDB to " + joinWith(labels, L","));
        }
    } else if (static_cast<int>(hits.size()) > parts) {
        notesOut.push_back(L"too many title matches to be sure");
    }

    if (!seg) {
        bool allListed = true;
        for (const auto& k : expected)
            if (!episodes.count(k)) { allListed = false; break; }
        if (allListed) seg = expected;
        else notesOut.push_back(L"episodes not listed on TVDB");
    }

    std::vector<SplitEpisodeRef> refs;
    if (seg) {
        bool complete = true;
        for (const auto& k : *seg) {
            const auto it = episodes.find(k);
            if (it == episodes.end()) { complete = false; break; }
            SplitEpisodeRef ref;
            ref.season = k.first;
            ref.episode = k.second;
            ref.name = it->second.name;
            ref.nameFrom = L"TVDB";
            ref.runtimeMinutes = it->second.runtimeMinutes;
            refs.push_back(std::move(ref));
        }
        if (!complete) {
            refs.clear();
            notesOut.push_back(L"episodes not listed on TVDB");
            seg.reset();
        } else {
            // The label and TVDB disagreeing about the titles is worth a note,
            // because it usually means the fuzzy match found something that only
            // sounds like the release's own wording. It is an observation, not a
            // rejection: the TVDB numbering still wins.
            const std::wstring flatRegion = normalizeTitle(name.titleRegion);
            for (const auto& r : refs)
                if (!r.name.empty() &&
                    flatRegion.find(normalizeTitle(r.name)) == std::wstring::npos) {
                    notesOut.push_back(L"release title differs from TVDB");
                    break;
                }
        }
    }

    if (!seg) {
        // No numbering could be confirmed: keep the label's, and name what the
        // release's own title region can be split into.
        const auto sp = splitTitleRegion(name.titleRegion);
        for (int i = 0; i < parts; ++i) {
            SplitEpisodeRef ref;
            ref.season = name.season;
            ref.episode = name.firstEpisode + i;
            if (i == 0) ref.name = sp.first;
            else if (i == 1) ref.name = sp.second;
            ref.nameFrom = L"filename";
            const auto it = episodes.find({ ref.season, ref.episode });
            if (it != episodes.end()) ref.runtimeMinutes = it->second.runtimeMinutes;
            refs.push_back(std::move(ref));
        }
        if (sp.first.empty()) notesOut.push_back(L"episode titles unresolved");
        else if (parts > 2) notesOut.push_back(L"titles found for only two of the parts");
    }
    return refs;
}

namespace {

// `path` under `root`, as the remainder after the root. Empty when the path is
// not under it at all. Case-insensitive, because these are Windows paths and
// the same share is spelled with a different case by different sources.
std::wstring relativeUnder(const std::wstring& path, const std::wstring& root) {
    if (root.empty() || path.size() <= root.size()) return {};
    const size_t n = root.size();
    for (size_t i = 0; i < n; ++i) {
        const wchar_t a = (path[i] == L'/') ? L'\\' : path[i];
        const wchar_t b = (root[i] == L'/') ? L'\\' : root[i];
        if (std::towlower(a) != std::towlower(b)) return {};
    }
    const wchar_t sep = (path.size() > n && (path[n] == L'\\' || path[n] == L'/')) ? path[n] : L'\0';
    if (n > 1 && !sep) return {};
    if (!sep) return {};
    return path.substr(n + 1);
}

// Which configured split-encode folder a file came from. Nothing else decides
// where its outputs go, because "<root> - Output" is a statement about the root:
// a file found in the inventory rather than in a listed folder gets its own
// folder mirrored instead.
std::wstring matchingSplitRoot(const std::wstring& path, const Config& cfg) {
    for (const auto& root : cfg.splitRoots) {
        if (root.empty()) continue;
        if (!relativeUnder(path, root).empty()) return root;
    }
    return {};
}

} // namespace

std::wstring splitOutputDir(const std::wstring& sourcePath, const std::wstring& scanRoot,
                           const std::wstring& overrideRoot) {
    const std::wstring srcDir = dirNameOf(sourcePath);
    const std::wstring rel = relativeUnder(srcDir, scanRoot);
    const std::wstring base = !overrideRoot.empty()
        ? overrideRoot
        : (scanRoot.empty() ? srcDir + L" - Output" : scanRoot + L" - Output");
    if (rel.empty() && !scanRoot.empty())
        return joinPath(base, baseNameOf(srcDir));
    return rel.empty() ? base : joinPath(base, rel);
}

std::vector<SplitChunk> buildChunks(const SplitNameInfo& name, const std::wstring& outDir,
                                    const std::vector<SplitEpisodeRef>& episodes) {
    std::vector<SplitChunk> out;
    std::set<std::wstring> used;
    for (size_t i = 0; i < episodes.size(); ++i) {
        SplitChunk c;
        c.which = static_cast<int>(i) + 1;
        c.partIndex = static_cast<int>(i);
        c.season = episodes[i].season;
        c.episode = episodes[i].episode;
        c.title = sanitizeEpisodeTitle(episodes[i].name);
        c.nameFrom = episodes[i].nameFrom;

        std::wstring stem;
        if (!name.prefix.empty()) stem = name.prefix + L".";
        stem += episodeToken(c.season, c.episode);
        if (!c.title.empty()) stem += L"-" + c.title;
        std::wstring file = stem + L".mp4";
        // TVDB does list the same episode name twice ("I am Sacagawea" appears
        // with two numbers), and two sources can be planned for one episode.
        // The same output path twice would mean one encode overwriting the
        // other, so the second one is numbered.
        int dup = 2;
        while (!used.insert(toLowerAscii(joinPath(outDir, file))).second)
            file = stem + L" (" + std::to_wstring(dup++) + L").mp4";
        c.outPath = joinPath(outDir, file);
        out.push_back(std::move(c));
    }
    return out;
}

// ---------------------------------------------------------------------------
// 3b. The tables that show a plan
// ---------------------------------------------------------------------------
const std::vector<std::wstring>& splitSourceColumns() {
    static const std::vector<std::wstring> cols{
        L"series", L"season", L"episodes", L"source file", L"duration", L"parts",
        L"cut points", L"part lengths", L"output folder", L"status", L"notes" };
    return cols;
}

const std::vector<std::wstring>& splitChunkColumns() {
    static const std::vector<std::wstring> cols{
        L"episode", L"part", L"title", L"start", L"stop", L"length", L"output file",
        L"status", L"notes", L"source file" };
    return cols;
}

std::wstring splitEpisodeLabel(const std::vector<SplitChunkRow>& parts) {
    std::vector<std::wstring> tokens;
    tokens.reserve(parts.size());
    for (const auto& p : parts) tokens.push_back(episodeToken(p.season, p.episode));
    return joinWith(tokens, L",");
}

std::vector<std::wstring> splitSourceCells(const SplitSourceRow& src,
                                           const std::vector<SplitChunkRow>& parts) {
    return {
        src.tvdbSeries.empty() ? src.seriesQuery : src.tvdbSeries,
        src.season ? std::to_wstring(src.season) : std::wstring(),
        splitEpisodeLabel(parts),
        src.sourcePath,
        fmtDuration(src.duration),
        src.parts ? std::to_wstring(src.parts) : std::wstring(),
        src.bounds,
        src.lengths,
        parts.empty() ? src.outDir
                      : baseNameOf(src.outDir) + L" (" +
                            std::to_wstring(parts.size()) + L" files)",
        src.detectStatus,
        src.notes,
    };
}

std::vector<std::wstring> splitChunkCells(const SplitChunkRow& c) {
    std::wstring note = c.note;
    // A finished chunk is worth reading with its measured length next to the
    // length it was asked for: that pair is what says the encode is honest.
    if (c.hasMeasured && c.measured > 0.0) {
        const std::wstring m = fmtNum(c.measured, 1);
        note = note.empty() ? L"measured " + m : note + L"; measured " + m;
    }
    return {
        episodeToken(c.season, c.episode),
        std::to_wstring(c.which),
        c.title,
        c.start > 0.0 || c.stop > 0.0 ? fmtNum(c.start, 1) : std::wstring(),
        c.stop > 0.0 ? fmtNum(c.stop, 1) : std::wstring(),
        c.length > 0.0 ? fmtNum(c.length, 1) : std::wstring(),
        c.outPath,
        c.status,
        note,
        c.sourcePath,
    };
}

// ---------------------------------------------------------------------------
// 5. The job
// ---------------------------------------------------------------------------
namespace {

// One folder of split encodes, walked. Mirrors jobScanInventory's crawl: the
// dotted directories are skipped, and so is a "<root> - Output" folder, which
// holds the outputs of a previous pass rather than anything to split.
void walkSplitRoot(const std::wstring& root, const Config& cfg,
                   const std::function<bool(const std::wstring&)>& onFile) {
    std::error_code ec;
    fs::recursive_directory_iterator it(fs::path(apiPath(root)),
                                       fs::directory_options::skip_permission_denied, ec);
    if (ec) return;
    const fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code isEc;
        if (it->is_directory(isEc) && !isEc) {
            // A folder whose name starts with a dot is somebody's bookkeeping
            // (.uploads, .sync), not part of the library: jobScanInventory skips
            // them, and descending into one here would scan media twice.
            const std::wstring name = baseNameOf(it->path().wstring());
            if (!name.empty() && name.front() == L'.') it.disable_recursion_pending();
        } else if (it->is_regular_file(isEc) && !isEc) {
            const std::wstring path = it->path().wstring();
            // Undo the \\?\ prefix: every path the organizer stores is the plain
            // spelling, and identity is compared on that.
            const std::wstring plain = path.size() > 4 && path.compare(0, 4, L"\\\\?\\") == 0
                ? (path.compare(4, 4, L"UNC\\") == 0 ? L"\\\\" + path.substr(8) : path.substr(4))
                : path;
            if (!cfg.isKnownMediaExtension(extLowerOf(plain))) continue;
            if (!onFile(plain)) return;
        }
    }
}

// What TVDB says about one series, fetched once per run however many files
// share it.
struct SeriesInfo {
    bool asked = false;
    bool matched = false;
    bool fetchFailed = false;
    long long tvdbId = 0;
    std::wstring label;      // "SuperKitties#421910"
    std::wstring note;
    std::map<std::pair<int, int>, TvdbEpisode> episodes;
};

bool outputAlreadyMade(const std::wstring& path, double wantSeconds) {
    const auto size = fileSizeOf(path);
    if (!size || *size < 20LL * 1024 * 1024) return false;
    const ProbeResult p = ffprobeInspectSeconds(path, 120);
    if (!p.ok) return false;
    return std::fabs(p.duration - wantSeconds) <= 3.0;
}

} // namespace

JobOutcome jobSplitDetect(JobContext& ctx) {
    JobOutcome out;
    if (!ctx.db || !ctx.log) { out.message = L"split detect needs a database and a log"; return out; }
    Database& db = *ctx.db;
    Logger& log = *ctx.log;
    const Config& cfg = ctx.cfg;
    const bool apply = ctx.mode == runmode::APPLY;
    const CutOptions opt = cutOptionsFrom(cfg);

    // ---- what to look at ---------------------------------------------------
    std::vector<std::wstring> candidates;
    std::set<std::wstring> seen;
    auto addCandidate = [&](const std::wstring& path) {
        if (seen.insert(toLowerAscii(path)).second) candidates.push_back(path);
    };
    for (const std::wstring& root : cfg.splitRoots) {
        if (root.empty()) continue;
        if (!isDirectory(root)) {
            log.warning(L"[SPLIT] Split-encode folder is not reachable: " + root);
            continue;
        }
        long long found = 0;
        walkSplitRoot(root, cfg, [&](const std::wstring& path) {
            if (ctx.cancelRequested()) return false;
            const std::wstring lower = toLowerAscii(path);
            if (lower.find(L" - output\\") != std::wstring::npos) return true;
            if (!isMultiEpisodeName(path)) return true;
            addCandidate(path);
            ++found;
            return true;
        });
        log.info(L"[SPLIT] " + root + L": " + std::to_wstring(found) +
                 L" multi-episode files");
    }
    // Rows the inventory already knows about, so a split encode sitting on a
    // source drive shows up without being listed twice.
    for (const auto& row : db.allPathRows())
        if (isMultiEpisodeName(row.path)) addCandidate(row.path);

    PlanTable table;
    table.columns = splitSourceColumns();

    if (candidates.empty()) {
        // The tab gets the empty table anyway: a run that found nothing should
        // clear the rows it showed before rather than leave them on screen.
        ctx.plan = table;
        out.ok = true;
        out.message = cfg.splitRoots.empty()
            ? L"No multi-episode files: no split-encode folders are configured "
              L"(Settings > Split-encode folders), and no inventory row names two episodes in one file."
            : L"No multi-episode files in the configured split-encode folders.";
        return out;
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const std::wstring& a, const std::wstring& b) { return naturalCompare(a, b) < 0; });

    // ---- TVDB --------------------------------------------------------------
    std::unique_ptr<TvdbClient> tvdb;
    if (!cfg.tvdbApiKey.empty()) {
        tvdb = std::make_unique<TvdbClient>(cfg, db);
        if (!tvdb->loginOk())
            log.warning(L"[SPLIT] TVDB login failed: " + tvdb->lastError() +
                     L" - episode names fall back to the release labels.");
    } else {
        log.warning(L"[SPLIT] No TVDB API key: episode names fall back to the release labels.");
    }
    std::map<std::pair<std::wstring, int>, SeriesInfo> seriesCache;
    auto seriesFor = [&](const std::wstring& query, std::optional<int> year) -> SeriesInfo& {
        const auto key = std::make_pair(toLowerAscii(query), year.value_or(0));
        auto& si = seriesCache[key];
        if (si.asked) return si;
        si.asked = true;
        if (!tvdb || !tvdb->loginOk()) { si.note = L"no TVDB lookup"; return si; }
        const TvdbSeriesInfo info = tvdb->lookupSeries(query, year);
        if (!info.matched || info.tvdbId <= 0) {
            si.note = L"no TVDB series match";
            if (!info.candidates.empty()) si.note += L" (" + info.candidates.front() + L"?)";
            return si;
        }
        si.matched = true;
        si.tvdbId = info.tvdbId;
        si.label = (info.engName.empty() ? info.name : info.engName) + L"#" +
                   std::to_wstring(info.tvdbId);
        // The paginated list is the one that is known to be complete, and it is
        // the only one that carries every episode's runtime; the extended
        // payload's map is kept as a fallback for when that fetch fails.
        for (const auto& kv : info.episodesMap) si.episodes[kv.first] = kv.second;
        const auto all = tvdb->allEpisodes(info.tvdbId);
        if (all.empty()) {
            si.fetchFailed = info.episodesMap.empty();
            if (si.fetchFailed) si.note = L"TVDB episode list unavailable";
        } else {
            for (const auto& e : all)
                if (e.seasonNumber >= 0 && e.number > 0)
                    si.episodes[{ e.seasonNumber, e.number }] = e;
        }
        return si;
    };

    // ---- per file ----------------------------------------------------------
    long long flagged = 0, errored = 0, reused = 0, plannedChunks = 0, doneChunks = 0;
    long long chunkPathsTooLong = 0;
    size_t index = 0;
    bool cancelled = false;

    for (const std::wstring& sourcePath : candidates) {
        if (ctx.cancelRequested()) { cancelled = true; break; }
        ctx.report(static_cast<long long>(index++), static_cast<long long>(candidates.size()),
                   L"Checking split files");

        const SplitNameInfo name =
            parseSplitName(baseNameOf(sourcePath), baseNameOf(dirNameOf(sourcePath)));
        if (!name.multiEpisode) continue;   // defensive: only multi files are candidates
        std::vector<std::wstring> notes;
        if (name.parts > cfg.splitMaxParts)
            notes.push_back(L"name claims more than " + std::to_wstring(cfg.splitMaxParts) +
                            L" episodes - not planned");

        // The inventory's own probe answer, when there is one: the duration is
        // all this job needs from a probe, and a scanned library already has it.
        double duration = 0.0;
        long long fileId = 0;
        if (const auto id = db.findFileByPath(sourcePath)) {
            fileId = *id;
            MediaFile row;
            if (db.getFileById(*id, row)) duration = row.duration;
        }
        if (duration <= 0.0) {
            const ProbeResult probe = ffprobeInspect(sourcePath, cfg);
            if (probe.ok) duration = probe.duration;
            else notes.push_back(L"duration unknown: " + probe.error);
        }

        SeriesInfo& si = seriesFor(name.seriesQuery, name.year);
        if (!si.note.empty()) notes.push_back(si.note);

        // ---- the episodes this file holds, and what they are called --------
        std::vector<SplitEpisodeRef> refs;
        if (name.parts <= cfg.splitMaxParts)
            refs = matchSplitEpisodes(si.episodes, name, notes);
        // A series listed under its original name still needs English file
        // names: the translation is fetched once per episode and kept in the
        // database, so a 900-file batch asks once per episode in total.
        if (tvdb && tvdb->loginOk()) {
            for (auto& r : refs) {
                const auto it = si.episodes.find({ r.season, r.episode });
                if (it == si.episodes.end() || it->second.id <= 0) continue;
                if (it->second.nameLanguage.empty() ||
                    iequals(it->second.nameLanguage, L"eng")) continue;
                const std::wstring eng =
                    tvdb->getEnglishEpisodeName(it->second.id, &it->second);
                if (!eng.empty()) r.name = eng;
            }
        }

        // ---- where the cuts are -------------------------------------------
        std::vector<double> runtimes;
        if (cfg.splitUseTvdbRuntimes)
            for (const auto& r : refs) runtimes.push_back(r.runtimeMinutes);
        if (runtimes.size() != static_cast<size_t>(name.parts)) runtimes.clear();

        SplitSourceRow prior;
        const bool hadPrior = db.getSplitSource(sourcePath, prior);
        std::vector<double> bounds;
        std::wstring detectStatus = L"error";

        const bool reusable = hadPrior && prior.detectStatus == L"ok" &&
                              !prior.bounds.empty() &&
                              std::fabs(prior.duration - duration) < 1.0 &&
                              prior.parts == name.parts;
        if (reusable) {
            for (const auto& s : splitOn(prior.bounds, L','))
                if (!s.empty()) bounds.push_back(std::stod(utf8FromWide(s)));
            if (bounds.size() == static_cast<size_t>(name.parts + 1)) {
                detectStatus = L"ok";
                ++reused;
                notes.push_back(L"cut plan reused");
            } else {
                bounds.clear();
            }
        }

        CutPlan plan;
        if (bounds.empty() && duration > 0.0 && name.parts <= cfg.splitMaxParts) {
            std::vector<BlackInterval> intervals;
            bool toolFailed = false;
            SoftScanFn softScan;
            if (cfg.splitDetectCuts) {
                for (const auto& w : blackScanWindows(duration, opt)) {
                    std::wstring err;
                    auto found = scanBlackFrames(sourcePath, w, opt.minBlackSeconds,
                                                 opt.pixelThresholdPercent,
                                                 opt.scanTimeoutSeconds, &err);
                    intervals.insert(intervals.end(), found.begin(), found.end());
                    if (!err.empty()) { toolFailed = true; notes.push_back(err); break; }
                }
                if (!toolFailed) {
                    softScan = [&](double start, double end) {
                        std::wstring err;
                        return scanBlackFrames(sourcePath, { start, end },
                                               opt.softMinBlackSeconds,
                                               opt.softPixelThresholdPercent,
                                               opt.scanTimeoutSeconds, &err);
                    };
                }
            }
            plan = planCutBounds(duration, name.parts, runtimes, intervals, opt, softScan);
            if (plan.ok) {
                bounds = plan.bounds;
                detectStatus = plan.status;
                for (const auto& n : plan.notes) notes.push_back(n);
            } else {
                detectStatus = plan.status.empty() ? L"error" : plan.status;
                if (!plan.error.empty()) notes.push_back(plan.error);
            }
        }

        // A reused plan carries its bounds but not its part lengths, and the
        // grid and the encode job both want the lengths: recompute them rather
        // than storing them twice.
        std::vector<double> lengths = plan.lengths;
        if (lengths.empty() && bounds.size() == static_cast<size_t>(name.parts + 1))
            for (int i = 0; i < name.parts; ++i)
                lengths.push_back(bounds[static_cast<size_t>(i + 1)] -
                                  bounds[static_cast<size_t>(i)]);

        // ---- the outputs ---------------------------------------------------
        const std::wstring outDir =
            splitOutputDir(sourcePath, matchingSplitRoot(sourcePath, cfg), cfg.splitOutputRoot);
        const auto chunks = buildChunks(name, outDir, refs);

        std::vector<SplitChunkRow> chunkRows;
        for (size_t i = 0; i < chunks.size(); ++i) {
            const SplitChunk& c = chunks[i];
            const double start = i < bounds.size() ? bounds[i] : 0.0;
            const double stop = i + 1 < bounds.size() ? bounds[i + 1] : duration;
            SplitChunkRow row;
            row.sourcePath = sourcePath;
            row.which = c.which;
            row.season = c.season;
            row.episode = c.episode;
            row.title = c.title;
            row.outPath = c.outPath;
            row.start = start;
            row.stop = stop;
            row.length = stop > start ? stop - start : 0.0;
            row.status = L"planned";
            if (bounds.empty() || row.length <= 0.0) {
                row.status = L"planned";
                row.note = L"cut points not resolved";
            } else if (outputAlreadyMade(c.outPath, row.length)) {
                row.status = L"done";
                row.note = L"already on disk";
                ++doneChunks;
            } else {
                ++plannedChunks;
            }
            for (const auto& problem : checkPathLengths(c.outPath, cfg.maxPathLength,
                                                        cfg.maxNameLength)) {
                row.note = row.note.empty() ? problem : row.note + L"; " + problem;
                ++chunkPathsTooLong;
            }
            chunkRows.push_back(row);
        }

        if (detectStatus == L"error") ++errored;
        else if (detectStatus == L"flag") ++flagged;

        // The source row is built whether or not this is an apply run: the report
        // table and the split_sources table say the same thing, so the row is
        // built once and put in one of them.
        SplitSourceRow src;
        src.sourcePath = sourcePath;
        src.fileId = fileId;
        src.seriesQuery = name.seriesQuery;
        src.tvdbSeries = si.label;
        src.tvdbId = si.tvdbId;
        src.prefix = name.prefix;
        src.outDir = outDir;
        src.detectStatus = detectStatus;
        src.notes = joinWith(notes, L"; ");
        src.year = name.year;
        src.season = name.season;
        src.epFirst = name.firstEpisode;
        src.epLast = name.lastEpisode;
        src.parts = name.parts;
        src.duration = duration;
        // Two decimals is hundredths of a second, which is finer than the encoder
        // works in, and short enough to read in a grid column.
        src.bounds = fmtNums(bounds, 2);
        src.lengths = fmtNums(lengths, 1);
        src.plannedAt = hadPrior && !prior.plannedAt.empty() ? prior.plannedAt
                                                             : wideFromUtf8(nowIso());
        src.updatedAt = wideFromUtf8(nowIso());

        table.rows.push_back(splitSourceCells(src, chunkRows));

        if (apply) {
            std::wstring err;
            if (!db.upsertSplitSource(src, &err))
                log.error(L"[SPLIT] Could not store the plan for " + sourcePath + L": " + err);
            else if (!db.replaceSplitChunks(sourcePath, chunkRows, &err))
                log.error(L"[SPLIT] Could not store the parts of " + sourcePath + L": " + err);
            db.logAction(kSplitScript, ctx.mode, L"PLAN", sourcePath,
                         splitEpisodeLabel(chunkRows) + L" -> " +
                         std::to_wstring(chunkRows.size()) + L" file(s)",
                         true);
        }
    }

    ctx.plan = table;
    ctx.stats = {
        { L"split files found", static_cast<long long>(candidates.size()) },
        { L"cut plans reused", reused },
        { L"cut plans flagged", flagged },
        { L"cut plans failed", errored },
        { L"episodes to encode", plannedChunks },
        { L"episodes already on disk", doneChunks },
        { L"output paths too long", chunkPathsTooLong },
    };

    std::wstring stamp = L"none";
    try {
        const auto paths = writePlan(cfg, kSplitScript, L"split_plan", table);
        stamp = baseNameOf(paths.first);
    } catch (...) {
        log.warning(L"[SPLIT] Could not write the plan report.");
    }

    std::wstring summary = std::to_wstring(candidates.size()) + L" split file(s), " +
                           std::to_wstring(plannedChunks) + L" episode file(s) planned";
    if (doneChunks) summary += L", " + std::to_wstring(doneChunks) + L" already on disk";
    if (reused) summary += L", " + std::to_wstring(reused) + L" cut plan(s) reused";
    if (flagged) summary += L", " + std::to_wstring(flagged) + L" flagged for a look";
    if (errored) summary += L", " + std::to_wstring(errored) + L" could not be cut";
    if (!apply) summary += L". Dry run: nothing staged.";
    else summary += L". Staged on the Split Files tab.";
    if (cancelled) summary += L" (cancelled)";
    summary += L" Report: " + stamp;
    ctx.summary = summary;
    out.ok = true;
    out.message = summary;
    // A file whose seam could not be found is a finding the user has to see,
    // not a job failure: the run did what it could and said so.
    return out;
}

} // namespace mo
