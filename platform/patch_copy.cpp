#include "platform/patch_copy.hpp"

#include "core/listing.hpp"
#include "core/patch.hpp"
#include "core/title.hpp"
#include "platform/directory_reader.hpp"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

namespace platform {
namespace {

constexpr std::size_t kBufferSize = 1024 * 1024;

int lastError() {
    return errno ? errno : EIO;
}

bool exists(const std::string& path) {
    struct stat st {};
    return stat(path.c_str(), &st) == 0;
}

// macOS'un kopyalarken bıraktıkları.
bool isJunk(const std::string& name) {
    return name.starts_with("._") || name == ".DS_Store";
}

void collect(const std::string& from, const std::string& to, bool top, const std::atomic<bool>& cancel, PatchPlan& out) {
    const auto listing = readDirectory(from, cancel, true);
    if (listing.error || listing.cancelled) {
        out.error = listing.error ? listing.error : ECANCELED;
        out.failedPath = from;
        return;
    }
    for (const auto& entry : listing.entries) {
        if (isJunk(entry.name) || (top && !core::isPatchPart(entry.name, entry.isDir))) {
            continue;
        }
        const std::string source = core::joinPath(from, entry.name);
        const std::string target = core::joinPath(to, entry.name);
        if (entry.isDir) {
            collect(source, target, false, cancel, out);
            if (out.error) {
                return;
            }
            continue;
        }
        out.files.push_back({source, target, entry.size});
        out.bytes += entry.size;
        out.existing += exists(target);
    }
}

// Eksik üst klasörleri sırayla oluşturur ("sdmc:/a/b").
void makeFolders(const std::string& path) {
    for (std::size_t slash = path.find('/', path.find('/') + 1); slash != std::string::npos; slash = path.find('/', slash + 1)) {
        mkdir(path.substr(0, slash).c_str(), 0777);
    }
    mkdir(path.c_str(), 0777);
}

int copyData(int in, int out, std::uint64_t size, char* buffer, const std::atomic<bool>& cancel,
             const std::function<void(std::uint64_t)>& moved, bool& sourceFailed) {
    std::uint64_t done = 0;
    for (;;) {
        if (cancel.load()) {
            return ECANCELED;
        }
        errno = 0;
        const ssize_t got = read(in, buffer, kBufferSize);
        if (got < 0) {
            sourceFailed = true;
            return lastError();
        }
        if (got == 0) {
            sourceFailed = done != size;
            return done == size ? 0 : EIO; // eksik okunan dosya tam sayılmaz
        }
        for (ssize_t at = 0; at < got;) {
            errno = 0;
            const ssize_t put = write(out, buffer + at, static_cast<std::size_t>(got - at));
            if (put <= 0) {
                return errno ? errno : ENOSPC;
            }
            at += put;
        }
        done += static_cast<std::uint64_t>(got);
        moved(static_cast<std::uint64_t>(got));
    }
}

int copyFile(const PatchPlan::File& file, char* buffer, const std::atomic<bool>& cancel,
             const std::function<void(std::uint64_t)>& moved, bool& sourceFailed) {
    errno = 0;
    const int in = open(file.from.c_str(), O_RDONLY);
    if (in < 0) {
        sourceFailed = true;
        return lastError();
    }
    const std::string temp = file.to + ".tmp";
    const int out = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) {
        const int error = lastError();
        close(in);
        return error;
    }
    int error = copyData(in, out, file.size, buffer, cancel, moved, sourceFailed);
    close(in);
    errno = 0;
    if (close(out) != 0 && !error) {
        error = lastError();
    }
    if (!error) {
        std::remove(file.to.c_str()); // SD karttaki rename var olanın üzerine yazmaz
        errno = 0;
        if (std::rename(temp.c_str(), file.to.c_str()) != 0) {
            error = lastError();
        }
        struct stat st {}; // "kopyalandı" demeden önce kartta gerçekten tam mı
        if (!error && (stat(file.to.c_str(), &st) != 0 || static_cast<std::uint64_t>(st.st_size) != file.size)) {
            error = EIO;
        }
    }
    if (error) {
        std::remove(temp.c_str());
    }
    return error;
}

} // namespace

PatchPlan planPatches(const std::vector<PatchJob>& jobs, const std::atomic<bool>& cancel) {
    PatchPlan out;
    for (const auto& job : jobs) {
        const std::size_t before = out.files.size();
        collect(job.source, job.target, true, cancel, out);
        if (out.error) {
            break;
        }
        if (out.files.size() == before && out.empty.empty() && !cancel) {
            out.empty = job.source;
        }
    }
    return out;
}

PatchResult copyPatches(const PatchPlan& plan, const std::atomic<bool>& cancel,
                        const std::function<void(std::uint64_t)>& progress) {
    PatchResult out;
    const auto buffer = std::make_unique<char[]>(kBufferSize);
    std::uint64_t done = 0;
    std::string folder;
    for (const auto& file : plan.files) {
        if (const auto parent = core::parentPath(file.to); parent && *parent != folder) {
            folder = *parent;
            makeFolders(folder);
        }
        const int error = copyFile(file, buffer.get(), cancel, [&](std::uint64_t bytes) {
            done += bytes;
            if (progress) {
                progress(done);
            }
        }, out.sourceFailed);
        if (error) {
            out.cancelled = error == ECANCELED;
            out.error = out.cancelled ? 0 : error;
            out.failedPath = file.to;
            return out;
        }
        ++out.copied;
    }
    return out;
}

void undoPatch(const PatchPlan& plan, std::size_t copied, const std::string& target) {
    std::set<std::string, std::greater<>> folders; // tersten: alt klasör üstünden önce gelir
    for (std::size_t i = 0; i < plan.files.size(); ++i) {
        const auto& to = plan.files[i].to;
        if (i < copied) {
            std::remove(to.c_str());
        }
        for (auto parent = core::parentPath(to); parent && parent->size() >= target.size(); parent = core::parentPath(*parent)) {
            folders.insert(*parent);
        }
    }
    for (const auto& folder : folders) {
        rmdir(folder.c_str()); // dolu klasör silinmez
    }
}

bool hasPatch(const std::string& target) {
    return exists(target + "/romfs") || exists(target + "/exefs") || exists(target + "/romfs.bin") || exists(target + "/exefs.nsp");
}

namespace {

std::string patchFolder(const install::Job& job, const std::string& contents) {
    return core::joinPath(contents, core::formatTitleId(job.titleId));
}

PatchPlan planJob(const install::Job& job, const std::string& root, const std::string& contents, const std::atomic<bool>& cancel,
                  install::PatchResult& out) {
    auto plan = planPatches({{core::joinPath(root, job.path), patchFolder(job, contents)}}, cancel);
    out.bytes = plan.bytes;
    out.cancelled = cancel.load();
    if (plan.error) {
        out.failure = {install::Step::Open, install::Reason::ReadFailed, static_cast<install::Rc>(plan.error), plan.failedPath};
    } else if (plan.files.empty()) {
        out.failure = {install::Step::Open, install::Reason::MissingContent, 0, job.path};
    }
    return plan;
}

} // namespace

install::PatchResult measurePatchJob(const install::Job& job, const std::string& root, const std::string& contents,
                                     const std::atomic<bool>& cancel) {
    install::PatchResult out;
    planJob(job, root, contents, cancel, out);
    return out;
}

install::PatchResult runPatchJob(const install::Job& job, const std::string& root, const std::string& contents,
                                 const std::atomic<bool>& cancel, const std::function<void(const install::Progress&)>& progress) {
    install::PatchResult out;
    const auto plan = planJob(job, root, contents, cancel, out);
    if (out.cancelled || out.failure.reason != install::Reason::None) {
        return out;
    }
    const auto result = copyPatches(plan, cancel, [&](std::uint64_t bytes) { progress({bytes, plan.bytes}); });
    out.cancelled = result.cancelled;
    if (result.error) {
        const auto reason = result.sourceFailed        ? install::Reason::ReadFailed
                            : result.error == ENOSPC ? install::Reason::NoSpace
                                                     : install::Reason::WriteFailed;
        out.failure = {install::Step::Copy, reason, static_cast<install::Rc>(result.error), result.failedPath};
    }
    if ((result.error || result.cancelled) && plan.existing == 0) {
        undoPatch(plan, result.copied, patchFolder(job, contents)); // yarım yama oyunu bozar
    }
    return out;
}

} // namespace platform
