#include "platform/directory_reader.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#ifdef __SWITCH__
#include <sys/iosupport.h>
#endif

namespace platform {
namespace {

void append(ReadResult& out, const char* name, const struct stat& st, bool includeHidden) {
    if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) {
        return;
    }
    if (!includeHidden && core::isHiddenName(name)) {
        return;
    }
    core::Entry entry;
    entry.name = name;
    entry.isDir = S_ISDIR(st.st_mode);
    if (!entry.isDir) {
        entry.size = static_cast<std::uint64_t>(st.st_size);
        entry.kind = core::packageKindFromName(entry.name);
    }
    entry.mtime = static_cast<std::int64_t>(st.st_mtime);
    out.entries.push_back(std::move(entry));
}

#ifdef __SWITCH__
// readdir() yerine sürücünün dirnext_r'si doğrudan çağrılır, iki nedenle:
//  - boyut ve tarih girdiyle birlikte gelir; dosya başına stat() gerekmez
//    (FAT'te her stat klasörü baştan tarar).
//  - dirent::d_name 256 bayttır, exFAT adları UTF-8'de 765 bayta çıkabilir.
void readAll(DIR* dir, ReadResult& out, const std::atomic<bool>& cancel, bool includeHidden) {
    struct _reent* r = __getreent();
    std::vector<char> name(4096);

    for (;;) {
        if (cancel.load()) {
            out.cancelled = true;
            return;
        }
        const devoptab_t* device = devoptab_list[dir->dirData->device];
        if (!device || !device->dirnext_r) {
            out.error = ENODEV;
            return;
        }
        struct stat st {};
        name[0] = '\0';
        errno = 0;
        r->deviceData = device->deviceData;
        if (device->dirnext_r(r, dir->dirData, name.data(), &st) != 0) {
            // Liste sonu ENOENT ile bildirilir.
            out.error = (errno == ENOENT || errno == 0) ? 0 : errno;
            return;
        }
        append(out, name.data(), st, includeHidden);
    }
}
#else
void readAll(DIR* dir, ReadResult& out, const std::atomic<bool>& cancel, bool includeHidden) {
    for (;;) {
        if (cancel.load()) {
            out.cancelled = true;
            return;
        }
        errno = 0;
        const dirent* item = readdir(dir);
        if (!item) {
            out.error = errno;
            return;
        }
        struct stat st {};
        if (fstatat(dirfd(dir), item->d_name, &st, 0) == 0) {
            append(out, item->d_name, st, includeHidden);
        }
    }
}
#endif

} // namespace

ReadResult readDirectory(const std::string& path, const std::atomic<bool>& cancel, bool includeHidden) {
    ReadResult out;
    errno = 0;
    DIR* dir = opendir(path.c_str());
    if (!dir) {
        out.error = errno ? errno : EIO;
        return out;
    }
    readAll(dir, out, cancel, includeHidden);
    closedir(dir);
    core::sortEntries(out.entries);
    return out;
}

FindResult findFiles(const std::string& root, const std::string& folder, const std::function<bool(const std::string&)>& matches,
                     std::size_t limit, const std::atomic<bool>& cancel,
                     const std::function<void(std::size_t, std::size_t)>& progress) {
    FindResult out;
    std::vector<std::string> pending{folder};
    std::size_t folders = 0;
    while (!pending.empty() && !out.more) {
        const std::string current = std::move(pending.back());
        pending.pop_back();
        const auto listing = readDirectory(current.empty() ? root : core::joinPath(root, current), cancel);
        if (listing.cancelled || cancel.load()) {
            out.cancelled = true;
            return out;
        }
        if (listing.error) {
            if (current == folder) {
                out.error = listing.error;
                return out;
            }
            ++out.failedFolders;
            continue;
        }
        for (const auto& entry : listing.entries) {
            const std::string path = current.empty() ? entry.name : core::joinPath(current, entry.name);
            if (matches(entry.name)) {
                if (out.files.size() == limit) {
                    out.more = true;
                    break;
                }
                out.files.push_back({path, entry});
            }
            if (entry.isDir) {
                pending.push_back(path);
            }
        }
        if (progress) {
            progress(++folders, out.files.size());
        }
    }
    std::sort(out.files.begin(), out.files.end(), [](const FoundFile& a, const FoundFile& b) {
        return a.entry.name == b.entry.name ? core::naturalLess(a.path, b.path) : core::naturalLess(a.entry.name, b.entry.name);
    });
    return out;
}

std::optional<std::uint64_t> freeBytes(const std::string& path) {
    struct statvfs info {};
    if (statvfs(path.c_str(), &info) != 0) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(info.f_bavail) * info.f_frsize;
}

} // namespace platform
