// Paketi tek dosyaymış gibi okur: normal dosya ya da "00", "01", ... parçalı
// klasör. Salt okunur.
#pragma once

#include "core/container.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace platform {

class PackageReader {
public:
    explicit PackageReader(const std::string& path);

    bool read(std::uint64_t offset, void* out, std::size_t size) const;
    core::ReadAt reader() const; // nesne yaşadığı sürece geçerli
    // Disk hata verdi mi? Dosya sonunun ötesini okumak buna girmez.
    bool ioFailed() const { return m_ioFailed; }

private:
    struct Part {
        std::shared_ptr<const int> fd;
        std::uint64_t size;
        std::string file;
    };
    void add(const std::string& file);
    bool readPart(Part& part, std::uint64_t offset, char* out, std::uint64_t size) const;

    mutable std::vector<Part> m_parts; // hatadan sonra dosya yeniden açılır
    mutable std::atomic<bool> m_ioFailed{false};
};

} // namespace platform
