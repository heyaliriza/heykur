#include "platform/package_reader.hpp"

#include "core/library.hpp"
#include "core/listing.hpp"
#include "platform/directory_reader.hpp"

#include <algorithm>
#include <chrono>
#include <fcntl.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace platform {
namespace {

constexpr int kAttempts = 3;
constexpr auto kRetryDelay = std::chrono::milliseconds(150);

std::shared_ptr<const int> openFile(const std::string& file) {
    const int fd = open(file.c_str(), O_RDONLY);
    if (fd < 0) {
        return nullptr;
    }
    return {new int(fd), [](const int* p) {
                close(*p);
                delete p;
            }};
}

} // namespace

PackageReader::PackageReader(const std::string& path) {
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) {
        m_ioFailed = true;
        return;
    }
    if (!S_ISDIR(st.st_mode)) {
        add(path);
        return;
    }
    // Adlar "00", "01", ... olduğundan liste zaten sıralıdır.
    for (const auto& entry : readDirectory(path, std::atomic<bool>{false}).entries) {
        if (!entry.isDir && core::splitPartIndex(entry.name)) {
            add(core::joinPath(path, entry.name));
        }
    }
}

void PackageReader::add(const std::string& file) {
    auto fd = openFile(file);
    if (!fd) {
        m_ioFailed = true;
        m_parts.push_back({nullptr, 0, file});
        return;
    }
    // fstat değil: USB sürücüsü (libusbhsfs) onu desteklemez, her dosya boş görünür.
    const off_t end = lseek(*fd, 0, SEEK_END);
    m_ioFailed = m_ioFailed || end < 0;
    m_parts.push_back({std::move(fd), end > 0 ? static_cast<std::uint64_t>(end) : 0, file});
}

// USB'de bir anlık hata paketi bozuk göstermesin: dosya yeniden açılıp denenir.
// Aynı fd ile denemek yetmez, FatFs hatadan sonra o dosyayı hep reddeder.
bool PackageReader::readPart(Part& part, std::uint64_t offset, char* out, std::uint64_t size) const {
    for (int attempt = 1;; ++attempt) {
        bool ok = lseek(*part.fd, static_cast<off_t>(offset), SEEK_SET) == static_cast<off_t>(offset);
        while (ok && size > 0) {
            const ssize_t got = ::read(*part.fd, out, static_cast<std::size_t>(size));
            ok = got > 0;
            if (ok) {
                out += got;
                offset += static_cast<std::uint64_t>(got);
                size -= static_cast<std::uint64_t>(got);
            }
        }
        if (ok) {
            return true;
        }
        if (attempt < kAttempts) {
            std::this_thread::sleep_for(kRetryDelay);
            if (auto fd = openFile(part.file)) { // açılmıyorsa disk gitmiştir
                part.fd = std::move(fd);
                continue;
            }
        }
        m_ioFailed = true;
        return false;
    }
}

bool PackageReader::read(std::uint64_t offset, void* out, std::size_t size) const {
    auto* at = static_cast<char*>(out);
    for (auto& part : m_parts) {
        if (!part.fd) {
            return false; // eksik parçadan sonrasının yeri bilinemez
        }
        if (offset >= part.size) {
            offset -= part.size;
            continue;
        }
        const std::uint64_t here = std::min<std::uint64_t>(size, part.size - offset);
        if (here > 0 && !readPart(part, offset, at, here)) {
            return false;
        }
        at += here;
        size -= static_cast<std::size_t>(here);
        if (size == 0) {
            return true;
        }
        offset = 0;
    }
    return size == 0 && !m_parts.empty();
}

core::ReadAt PackageReader::reader() const {
    return [this](std::uint64_t offset, void* out, std::size_t size) { return read(offset, out, size); };
}

} // namespace platform
