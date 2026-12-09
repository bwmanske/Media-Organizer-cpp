#include "core/FileOps.h"
#include "core/PathSafety.h"

#include <algorithm>
#include <filesystem>
#include <set>

namespace mo {

namespace fs = std::filesystem;

static bool winMove(const std::wstring& src, const std::wstring& dst,
                    std::wstring* error) {
    if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED))
        return true;
    const DWORD err = GetLastError();
    // Fallback: explicit copy + delete (handles cases COPY_ALLOWED refuses,
    // e.g. some reparse points), same net effect as shutil.move.
    std::error_code ec;
    fs::copy_file(fs::path(src), fs::path(dst),
                  fs::copy_options::overwrite_existing, ec);
    if (!ec) {
        fs::remove(fs::path(src), ec);
        return true;
    }
    if (error)
        *error = L"Win32 error " + std::to_wstring(err) + L" (" +
                 wideFromUtf8(ec.message()) + L")";
    return false;
}

MoveResult safeMove(Database& db, Logger& log, const std::wstring& script,
                    const std::wstring& mode, const std::wstring& src,
                    const std::wstring& dstDir, const std::wstring& newName,
                    const Config& cfg, std::optional<long long> fileId) {
    MoveResult result;
    std::vector<std::wstring>& notes = result.notes;
    createDirectories(dstDir);
    std::wstring name = newName;
    std::wstring dst = joinPath(dstDir, name);

    // 1. Validate / shorten the target.
    auto violations = checkPathLengths(dst, cfg.maxPathLength, cfg.maxNameLength);
    if (!violations.empty()) {
        notes.push_back(L"target too long: " + joinWith(violations, L"; "));
        name = shortenName(name, cfg.maxNameLength, cfg.nameShortenKeepExtension);
        dst = joinPath(dstDir, name);
        const long long over =
            static_cast<long long>(dst.size()) - cfg.maxPathLength;
        if (over > 0) {
            const int newLen = static_cast<int>(name.size()) - static_cast<int>(over);
            name = shortenName(name, newLen, cfg.nameShortenKeepExtension);
            dst = joinPath(dstDir, name);
            notes.push_back(L"shortened further for full-path limit: " + name);
        }
        violations = checkPathLengths(dst, cfg.maxPathLength, cfg.maxNameLength);
        if (!violations.empty()) {
            notes.push_back(L"STILL TOO LONG after shortening: " +
                            joinWith(violations, L"; "));
            log.error(L"[" + mode + L"] safe_move FAILED (name still too long): " +
                      src + L" -> " + dst);
            if (fileId)
                db.logAction(script, mode, L"MOVE_FAILED", src,
                             L"name still too long: " + joinWith(violations, L"; "),
                             false);
            return result;
        }
        notes.push_back(L"shortened name to fit: " + name);
    }

    // 2. Avoid clobbering an existing destination.
    if (pathExists(dst)) {
        const std::wstring realExt = fs::path(name).extension().wstring();
        const std::wstring realStem = name.substr(0, name.size() - realExt.size());
        int i = 1;
        while (pathExists(joinPath(dstDir, realStem + L" (" + std::to_wstring(i) + L")" + realExt)))
            ++i;
        name = realStem + L" (" + std::to_wstring(i) + L")" + realExt;
        dst = joinPath(dstDir, name);
        notes.push_back(L"destination existed, renamed to: " + name);
    }

    // 3. Stage through the temp dir when the source path is too long.
    std::wstring srcToUse = src;
    if (static_cast<long long>(src.size()) > cfg.maxPathLength) {
        createDirectories(cfg.tmpWorkDir);
        const std::wstring staged = joinPath(cfg.tmpWorkDir, baseNameOf(src));
        notes.push_back(L"source path too long (" + std::to_wstring(src.size()) +
                        L" chars), staging via " + cfg.tmpWorkDir);
        std::wstring err;
        if (!winMove(toLongPath(src, cfg.maxPathLength), staged, &err)) {
            notes.push_back(L"staging move FAILED: " + err);
            log.error(L"[" + mode + L"] safe_move FAILED (staging): " + src + L" :: " + err);
            if (fileId)
                db.logAction(script, mode, L"MOVE_FAILED", src,
                             L"staging move failed: " + err, false);
            return result;
        }
        srcToUse = staged;
    }

    // 4. Final move.
    std::wstring err;
    if (!winMove(toLongPath(srcToUse, cfg.maxPathLength),
                 toLongPath(dst, cfg.maxPathLength), &err)) {
        notes.push_back(L"final move FAILED: " + err);
        log.error(L"[" + mode + L"] safe_move FAILED: " + srcToUse + L" -> " + dst +
                  L" :: " + err);
        if (fileId)
            db.logAction(script, mode, L"MOVE_FAILED", srcToUse, err, false);
        return result;
    }

    for (const auto& note : notes)
        log.warning(L"[" + mode + L"] safe_move note: " + note);
    if (fileId) {
        std::wstring detail = L"-> " + dst;
        if (!notes.empty())
            detail += L" (notes: " + joinWith(notes, L"; ") + L")";
        db.logAction(script, mode, L"MOVE", srcToUse, detail, true);
    }
    result.ok = true;
    result.finalPath = dst;
    return result;
}

std::wstring quarantineDirFor(const std::wstring& mediaType,
                              const std::wstring& reason) {
    std::wstring typeDir = L"UNKNOWN";
    if (iequals(mediaType, L"TV")) typeDir = L"TV";
    else if (iequals(mediaType, L"MOVIE")) typeDir = L"Movies";
    return typeDir + L"\\" + sanitizeWindowsName(reason);
}

MoveResult moveToQuarantine(Database& db, Logger& log, const std::wstring& script,
                            const std::wstring& mode, const std::wstring& src,
                            const std::wstring& mediaType, const std::wstring& reason,
                            const Config& cfg, std::optional<long long> fileId) {
    MoveResult result;
    if (!cfg.isQuarantineReason(reason)) {
        result.notes.push_back(L"Unknown quarantine reason: " + reason);
        log.error(L"[" + mode + L"] invalid quarantine reason: " + reason);
        return result;
    }
    const std::wstring qdir = joinPath(cfg.quarantineDir, quarantineDirFor(mediaType, reason));
    result = safeMove(db, log, script, mode, src, qdir, baseNameOf(src), cfg, fileId);
    if (result.ok && fileId) {
        db.updateFile(*fileId, {
            { "status", SqlValue::of(std::wstring(status::QUARANTINED)) },
            { "quarantine_reason", SqlValue::of(reason) },
            { "file_path", SqlValue::of(result.finalPath) },
            { "target_path", SqlValue::of(result.finalPath) },
        });
    }
    return result;
}

bool renameDirectory(const std::wstring& srcDir, const std::wstring& dstDir,
                     const Config& cfg) {
    std::wstring err;
    return winMove(toLongPath(srcDir, cfg.maxPathLength),
                   toLongPath(dstDir, cfg.maxPathLength), &err);
}

void removeEmptyDirs(const Config& cfg, Logger& log) {
    if (!cfg.removeEmptySourceDirs) return;
    std::set<std::wstring> protectedDirs;
    for (const std::wstring* p : { &cfg.tvDestinationRoot, &cfg.movieDestinationRoot,
                                   &cfg.quarantineDir, &cfg.tmpWorkDir }) {
        std::error_code ec;
        if (!p->empty())
            protectedDirs.insert(
                fs::weakly_canonical(fs::path(apiPath(*p)), ec).wstring());
    }

    int removed = 0;
    for (const auto& root : cfg.sourceDrives) {
        if (!isDirectory(root)) continue;
        std::error_code ec;
        const std::wstring rootAbs =
            fs::weakly_canonical(fs::path(apiPath(root)), ec).wstring();
        std::vector<std::wstring> dirs;
        std::vector<fs::path> stack{ fs::path(root) };
        while (!stack.empty()) {
            const fs::path current = stack.back();
            stack.pop_back();
            std::error_code itEc;
            for (fs::directory_iterator it(current, itEc), end;
                 it != end && !itEc; it.increment(itEc)) {
                std::error_code isEc;
                if (it->is_directory(isEc)) {
                    dirs.push_back(it->path().wstring());
                    stack.push_back(it->path());
                }
            }
        }
        // Deepest first.
        std::sort(dirs.begin(), dirs.end(),
                  [](const std::wstring& a, const std::wstring& b) {
                      return a.size() > b.size();
                  });
        for (const auto& dir : dirs) {
            std::error_code canonEc;
            // Canonicalize and operate through apiPath() so both sides of the
            // protected-directory comparison are in the same form, and so a
            // directory deeper than 260 characters can be opened at all.
            const std::wstring abs =
                fs::weakly_canonical(fs::path(apiPath(dir)), canonEc).wstring();
            if (abs == rootAbs || protectedDirs.count(abs)) continue;
            std::error_code emptyEc;
            fs::directory_iterator it(fs::path(apiPath(dir)), emptyEc);
            if (emptyEc) continue; // cannot enumerate: leave it alone
            if (it != fs::directory_iterator()) continue; // not empty
            std::error_code rmEc;
            fs::remove(fs::path(apiPath(dir)), rmEc);
            if (!rmEc) {
                ++removed;
                log.info(L"[TIDY] Removed empty directory: " + dir);
            } else {
                log.warning(L"[TIDY] Could not remove " + dir + L": " +
                            wideFromUtf8(rmEc.message()));
            }
        }
    }
    if (removed)
        log.info(L"[TIDY] Removed " + std::to_wstring(removed) + L" empty director(y/ies).");
}

} // namespace mo
