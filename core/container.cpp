#include "core/container.hpp"

#include "core/title.hpp"

#include <algorithm>
#include <cstring>

namespace core {
namespace {

constexpr std::uint32_t kPfs0 = 0x30534650; // "PFS0"
constexpr std::uint32_t kHfs0 = 0x30534648; // "HFS0"
constexpr std::uint32_t kHead = 0x44414548; // "HEAD"
constexpr std::uint32_t kMaxFiles = 8192;
constexpr std::uint32_t kMaxStrings = 1024 * 1024;

template <typename T>
T load(const std::uint8_t* data) {
    T value;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

std::optional<std::vector<ContainerFile>> readTable(const ReadAt& read, std::uint64_t base) {
    std::uint8_t header[0x10];
    if (!read(base, header, sizeof(header))) {
        return std::nullopt;
    }
    const auto magic = load<std::uint32_t>(header);
    const auto count = load<std::uint32_t>(header + 4);
    const auto stringSize = load<std::uint32_t>(header + 8);
    if ((magic != kPfs0 && magic != kHfs0) || count > kMaxFiles || stringSize > kMaxStrings) {
        return std::nullopt;
    }
    const std::size_t entrySize = magic == kPfs0 ? 0x18 : 0x40;
    std::vector<std::uint8_t> table(count * entrySize + stringSize);
    if (!table.empty() && !read(base + sizeof(header), table.data(), table.size())) {
        return std::nullopt;
    }
    const auto* strings = reinterpret_cast<const char*>(table.data() + count * entrySize);
    const std::uint64_t data = base + sizeof(header) + table.size();

    std::vector<ContainerFile> out;
    out.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* entry = table.data() + i * entrySize;
        const auto nameOffset = load<std::uint32_t>(entry + 0x10);
        if (nameOffset >= stringSize) {
            return std::nullopt;
        }
        const char* start = strings + nameOffset;
        std::string name(start, strnlen(start, stringSize - nameOffset));
        // Bazı araçlar "ABCD.NCA" yazar; içerikler küçük harfli adla aranır.
        std::transform(name.begin(), name.end(), name.begin(),
                       [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
        out.push_back({std::move(name), data + load<std::uint64_t>(entry),
                       load<std::uint64_t>(entry + 8)});
    }
    return out;
}

} // namespace

std::optional<std::vector<ContainerFile>> listContainer(const ReadAt& read) {
    std::uint32_t magic = 0;
    if (!read(0, &magic, sizeof(magic))) {
        return std::nullopt;
    }
    if (magic == kPfs0) {
        return readTable(read, 0);
    }
    // Bazı XCI dökümlerinin başında 0x1000 baytlık anahtar alanı bulunur.
    for (const std::uint64_t start : {std::uint64_t{0}, std::uint64_t{0x1000}}) {
        std::uint64_t root = 0;
        if (!read(start + 0x100, &magic, sizeof(magic)) || magic != kHead ||
            !read(start + 0x130, &root, sizeof(root)) || root > (std::uint64_t{1} << 40)) {
            continue;
        }
        const auto partitions = readTable(read, start + root);
        if (!partitions) {
            return std::nullopt;
        }
        for (const auto& partition : *partitions) {
            if (partition.name == "secure") {
                return readTable(read, partition.offset);
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::vector<std::uint64_t> ticketTitleIds(const std::vector<ContainerFile>& files) {
    std::vector<std::uint64_t> out;
    for (const auto& file : files) {
        if (file.name.size() != 36 || !file.name.ends_with(".tik")) {
            continue;
        }
        const auto id = parseTitleId(std::string_view(file.name).substr(0, 16));
        if (id && std::find(out.begin(), out.end(), *id) == out.end()) {
            out.push_back(*id);
        }
    }
    return out;
}

} // namespace core
