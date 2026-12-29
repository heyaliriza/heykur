// NSP/NSZ (PFS0) ve XCI/XCZ (HFS0) içindeki dosya adlarını okur.
// Yalnız başlıklar okunur; içerik çözülmez.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace core {

// offset'ten tam size bayt okuyamazsa false döner.
using ReadAt = std::function<bool(std::uint64_t offset, void* out, std::size_t size)>;

struct ContainerFile {
    std::string name;
    std::uint64_t offset = 0; // paketin başına göre
    std::uint64_t size = 0;
};

// Tanınmayan ya da bozuk başlıkta boş döner.
std::optional<std::vector<ContainerFile>> listContainer(const ReadAt& read);

// "<16 hex title id><16 hex>.tik" adlarındaki farklı Title ID'ler.
std::vector<std::uint64_t> ticketTitleIds(const std::vector<ContainerFile>& files);

} // namespace core
