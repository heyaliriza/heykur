#include "platform/file_ops.hpp"

#include "core/file_name.hpp"
#include "core/listing.hpp"
#include "platform/directory_reader.hpp"

#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

namespace platform {
namespace {

int lastError() {
    return errno ? errno : EIO;
}

void measure(const std::string& path, const std::atomic<bool>& cancel, TreeSize& out) {
    const auto listing = readDirectory(path, cancel, true);
    if (listing.error || listing.cancelled) {
        out.error = listing.error ? listing.error : ECANCELED;
        return;
    }
    for (const auto& entry : listing.entries) {
        if (!entry.isDir) {
            ++out.files;
            out.bytes += entry.size;
            continue;
        }
        ++out.dirs;
        measure(core::joinPath(path, entry.name), cancel, out);
        if (out.error) {
            return;
        }
    }
}

bool removeOne(const std::string& path, bool isDir, RemoveResult& out) {
    errno = 0;
    if ((isDir ? rmdir(path.c_str()) : unlink(path.c_str())) != 0) {
        out.error = lastError();
        out.failedPath = path;
        return false;
    }
    ++out.removed;
    return true;
}

bool removeInside(const std::string& path, const std::atomic<bool>& cancel,
                  const std::function<void(std::uint64_t)>& progress, RemoveResult& out) {
    // Önce liste tamamlanır ve klasör kapanır; açık klasörden silinmez.
    const auto listing = readDirectory(path, cancel, true);
    if (listing.error) {
        out.error = listing.error;
        out.failedPath = path;
        return false;
    }
    for (const auto& entry : listing.entries) {
        if (cancel.load()) {
            break;
        }
        const std::string child = core::joinPath(path, entry.name);
        if (entry.isDir && !removeInside(child, cancel, progress, out)) {
            return false;
        }
        if (!removeOne(child, entry.isDir, out)) {
            return false;
        }
        if (progress) {
            progress(out.removed);
        }
    }
    out.cancelled = cancel.load();
    return !out.cancelled;
}

} // namespace

TreeSize measureTree(const std::string& path, bool isDir, const std::atomic<bool>& cancel) {
    TreeSize out;
    if (isDir) {
        out.dirs = 1;
        measure(path, cancel, out);
        return out;
    }
    struct stat st {};
    errno = 0;
    if (stat(path.c_str(), &st) != 0) {
        out.error = lastError();
        return out;
    }
    out.files = 1;
    out.bytes = static_cast<std::uint64_t>(st.st_size);
    return out;
}

RemoveResult removeTree(const std::string& path, bool isDir, const std::atomic<bool>& cancel,
                        const std::function<void(std::uint64_t)>& progress) {
    RemoveResult out;
    if (!core::isModifiablePath(path)) {
        out.error = EINVAL;
        out.failedPath = path;
        return out;
    }
    if (!isDir || removeInside(path, cancel, progress, out)) {
        removeOne(path, isDir, out);
    }
    return out;
}

int renamePath(const std::string& from, const std::string& to) {
    if (from == to) {
        return 0;
    }
    if (!core::isModifiablePath(from) || !core::isModifiablePath(to)) {
        return EINVAL;
    }
    struct stat source {};
    errno = 0;
    if (stat(from.c_str(), &source) != 0) {
        return lastError();
    }
    // "oyun" -> "Oyun": yalnız harf büyüklüğü değişiyorsa hedef zaten kendisidir.
    const bool onlyCase = core::isSameOrInside(from, to) && core::isSameOrInside(to, from);
    if (!onlyCase) {
        if (S_ISDIR(source.st_mode) && core::isSameOrInside(to, from)) {
            return EINVAL;
        }
        struct stat target {};
        if (stat(to.c_str(), &target) == 0) {
            return EEXIST;
        }
    }
    errno = 0;
    return std::rename(from.c_str(), to.c_str()) == 0 ? 0 : lastError();
}

int createTextFile(const std::string& path, const std::string& text) {
    if (!core::isModifiablePath(path)) {
        return EINVAL;
    }
    struct stat found {};
    if (stat(path.c_str(), &found) == 0) {
        return EEXIST;
    }
    if (const auto folder = core::parentPath(path); folder && stat(folder->c_str(), &found) != 0) {
        errno = 0;
        if (mkdir(folder->c_str(), 0777) != 0) {
            return lastError();
        }
    }
    errno = 0;
    std::FILE* out = std::fopen(path.c_str(), "wb");
    if (!out) {
        return lastError();
    }
    const bool written = std::fwrite(text.data(), 1, text.size(), out) == text.size();
    const int error = written ? 0 : lastError();
    if (std::fclose(out) != 0 || error) {
        const int failure = error ? error : lastError();
        std::remove(path.c_str());
        return failure;
    }
    return 0;
}

} // namespace platform
