#include "platform/scanner.hpp"

#include "platform/directory_reader.hpp"
#include "platform/package_reader.hpp"
#include "platform/text_file.hpp"

#include <algorithm>
#include <map>

namespace platform {
namespace {

struct SplitFolder {
    bool isSplit = false;
    bool complete = false;
    std::uint32_t parts = 0;
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
};

// Yalnız "00", "01", ... dosyalarından oluşan klasör tek pakettir.
SplitFolder inspectSplit(const std::vector<core::Entry>& entries) {
    SplitFolder out;
    std::vector<std::uint32_t> parts;
    for (const auto& entry : entries) {
        const auto index = entry.isDir ? std::nullopt : core::splitPartIndex(entry.name);
        if (!index) {
            return {};
        }
        parts.push_back(*index);
        out.size += entry.size;
        out.mtime = std::max(out.mtime, entry.mtime);
    }
    if (parts.empty()) {
        return {};
    }
    std::sort(parts.begin(), parts.end());
    out.isSplit = true;
    out.parts = static_cast<std::uint32_t>(parts.size());
    out.complete = true;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        out.complete = out.complete && parts[i] == i;
    }
    return out;
}

// Başlığı açar; uzantısız bölünmüş klasörde türü de başlıktan bulur.
void probe(core::Package& package, const std::string& path, const ReadTitles& readTitles) {
    core::identify(package, {});
    const bool named = package.problem == core::Problem::None && package.kind != core::PackageKind::None;
    // Sürümlü base hemen hep adına base kimliği yazılmış update'tir; pakete sorulur.
    const bool doubtful = named && readTitles && core::titleType(package.titleId) == core::TitleType::Base &&
                          package.version.value_or(0) > 0;
    if (named && !doubtful) {
        return; // kimlik adda var, dosyayı açmaya gerek yok
    }
    const PackageReader file(path);
    if (doubtful) {
        core::identifyByContent(package, readTitles(file.reader()));
        return;
    }
    const auto files = core::listContainer(file.reader());
    if (!files) {
        package.problem = file.ioFailed() ? core::Problem::Unreadable : core::Problem::NotPackage;
        return;
    }
    if (package.kind == core::PackageKind::None) {
        const bool compressed =
            std::any_of(files->begin(), files->end(), [](const auto& f) { return f.name.ends_with(".ncz"); });
        std::uint32_t magic = 0;
        if (file.read(0, &magic, sizeof(magic)) && magic == 0x30534650) { // "PFS0"
            package.kind = compressed ? core::PackageKind::Nsz : core::PackageKind::Nsp;
        } else {
            package.kind = compressed ? core::PackageKind::Xcz : core::PackageKind::Xci;
        }
    }
    package.problem = core::Problem::None;
    core::identify(package, core::ticketTitleIds(*files));
    if (package.problem != core::Problem::None && readTitles) {
        core::identifyByContent(package, readTitles(file.reader()));
        if (package.problem != core::Problem::None && file.ioFailed()) {
            package.problem = core::Problem::Unreadable;
        }
    }
}

// Aynı oyunun birden çok base'i görünüyorsa biri adı yanlış update olabilir.
// Base sanılıp seçilirse asıl base hiç yüklenmez; hangisi olduğu pakete sorulur.
void verifyRepeatedBases(std::vector<core::Package>& packages, const std::string& root, const std::atomic<bool>& cancel,
                         const ReadTitles& readTitles) {
    std::map<std::uint64_t, std::vector<core::Package*>> bases;
    for (auto& package : packages) {
        if (package.problem == core::Problem::None && core::titleType(package.titleId) == core::TitleType::Base) {
            bases[package.titleId].push_back(&package);
        }
    }
    for (const auto& [id, same] : bases) {
        for (auto* package : same) {
            if (cancel.load()) {
                return;
            }
            if (same.size() > 1 && package->source != core::IdSource::Content) {
                const PackageReader file(core::joinPath(root, package->path));
                core::identifyByContent(*package, readTitles(file.reader()));
            }
        }
    }
}

} // namespace

ScanResult scanDrive(const std::string& root, const PackageCache& cache, const std::atomic<bool>& cancel,
                     const std::function<void(const ScanProgress&)>& progress, const ReadTitles& readTitles) {
    ScanResult out;
    ScanProgress state;
    std::vector<std::string> pending{""};
    bool unreadable = false;
    // Disk tarama sürerken çıktıysa okunamayanlar bozuk değildir, sonuç da eksiktir.
    const auto driveGone = [&] { return (out.rootError = readDirectory(root, cancel).error) != 0; };

    const auto accept = [&](core::Package package, const std::string& path) {
        if (const auto* old = core::findUnchanged(cache, package)) {
            package = *old;
            ++out.reused;
        } else if (package.problem == core::Problem::None) {
            probe(package, path, readTitles);
            unreadable = unreadable || package.problem == core::Problem::Unreadable;
        }
        out.packages.push_back(std::move(package));
        ++state.packages;
    };

    while (!pending.empty()) {
        const std::string folder = std::move(pending.back());
        pending.pop_back();
        const std::string full = folder.empty() ? root : core::joinPath(root, folder);
        ++state.folders;
        state.folder = folder;
        if (progress) {
            progress(state);
        }

        const auto listing = readDirectory(full, cancel);
        if (listing.cancelled || cancel.load()) {
            out.cancelled = true;
            return out;
        }
        if (listing.error) {
            if (folder.empty()) {
                out.rootError = listing.error;
                return out;
            }
            if (driveGone()) {
                return out;
            }
            out.failedFolders.push_back(folder);
            continue;
        }

        if (const auto split = inspectSplit(listing.entries); split.isSplit && !folder.empty()) {
            core::Package package;
            package.path = folder;
            package.size = split.size;
            package.mtime = split.mtime;
            package.parts = split.parts;
            package.kind = core::packageKindFromName(core::baseName(folder));
            if (!split.complete) {
                package.problem = core::Problem::MissingPart;
            }
            accept(std::move(package), full);
            continue;
        }

        // romfs binlerce dosya olabilir; gezilmez. exefs.nsp de oyun paketi değildir.
        const bool patch = core::isPatchFolder(listing.entries);
        if (patch && !folder.empty()) {
            out.patches.push_back({folder, core::patchTitleIdFromPath(folder)});
        }
        const auto skipped = [patch](const core::Entry& e) { return patch && core::isPatchPart(e.name, e.isDir); };

        // Ters eklenir ki klasörler ad sırasıyla gezilsin.
        for (auto it = listing.entries.rbegin(); it != listing.entries.rend(); ++it) {
            if (it->isDir && !skipped(*it)) {
                pending.push_back(folder.empty() ? it->name : core::joinPath(folder, it->name));
            }
        }
        for (const auto& entry : listing.entries) {
            if (entry.isDir || entry.kind == core::PackageKind::None || skipped(entry)) {
                continue;
            }
            if (cancel.load()) {
                out.cancelled = true;
                return out;
            }
            core::Package package;
            package.path = folder.empty() ? entry.name : core::joinPath(folder, entry.name);
            package.size = entry.size;
            package.mtime = entry.mtime;
            package.kind = entry.kind;
            accept(std::move(package), core::joinPath(full, entry.name));
        }
    }
    if (unreadable && driveGone()) {
        return out;
    }
    if (readTitles) {
        verifyRepeatedBases(out.packages, root, cancel, readTitles);
        out.cancelled = cancel.load();
    }
    return out;
}

PackageCache loadCache(const std::string& file) {
    return core::parseCache(readTextFile(file, 64 * 1024 * 1024).text);
}

bool saveCache(const std::string& file, const std::vector<core::Package>& packages) {
    return writeTextFile(file, core::serializeCache(packages));
}

} // namespace platform
