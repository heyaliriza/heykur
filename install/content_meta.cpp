#include "install/content_meta.hpp"

#include <algorithm>
#include <cstring>

namespace install {
namespace {

constexpr std::size_t kHeaderSize = 0x20;
constexpr std::size_t kInfoSize = 0x38;

template <typename T>
T load(std::span<const std::uint8_t> data, std::size_t offset) {
    T value{};
    std::memcpy(&value, data.data() + offset, sizeof(value));
    return value;
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

bool isInstallable(std::uint8_t type) {
    return type == kApplication || type == kPatch || type == kAddOn || type == kDataPatch;
}

std::optional<ContentMeta> parseContentMeta(std::span<const std::uint8_t> data) {
    if (data.size() < kHeaderSize) {
        return std::nullopt;
    }
    ContentMeta out;
    out.key = {load<std::uint64_t>(data, 0), load<std::uint32_t>(data, 8), data[0xC]};
    std::copy_n(data.begin() + 0xE, out.header.size(), out.header.begin());
    const std::size_t extended = load<std::uint16_t>(data, 0xE);
    const std::size_t count = load<std::uint16_t>(data, 0x10);
    if (extended < 0x10 || count == 0 || data.size() < kHeaderSize + extended + count * kInfoSize) {
        return std::nullopt;
    }
    const auto header = data.subspan(kHeaderSize, extended);
    out.extendedHeader.assign(header.begin(), header.end());
    switch (out.key.type) {
    case kApplication:
        out.applicationId = out.key.id;
        out.requiredSystem = load<std::uint32_t>(header, 8);
        break;
    case kPatch:
        out.applicationId = load<std::uint64_t>(header, 0);
        out.requiredSystem = load<std::uint32_t>(header, 8);
        break;
    case kAddOn:
        out.applicationId = load<std::uint64_t>(header, 0);
        break;
    case kDataPatch:
        out.applicationId = load<std::uint64_t>(header, 8);
        break;
    default:
        return std::nullopt; // sistem paketleri ve bağımsız fark paketleri kurulmaz
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = data.subspan(kHeaderSize + extended + i * kInfoSize, kInfoSize);
        ContentInfo info;
        std::copy_n(at.begin(), info.hash.size(), info.hash.begin());
        std::copy_n(at.begin() + 0x20, info.raw.size(), info.raw.begin());
        std::copy_n(at.begin() + 0x20, info.id.size(), info.id.begin());
        info.size = load<std::uint32_t>(at, 0x30) | static_cast<std::uint64_t>(at[0x34]) << 32;
        info.type = at[0x36];
        out.contents.push_back(info);
    }
    return out;
}

Bytes buildMetaRecord(const ContentMeta& meta, const ContentId& metaId, std::uint64_t metaSize) {
    std::uint16_t count = 1; // CNMT'nin kendisi
    for (const auto& info : meta.contents) {
        count += info.type != kDeltaFragment;
    }
    Bytes out(meta.header.begin(), meta.header.end());
    std::memcpy(out.data() + 2, &count, sizeof(count));
    out[7] = 0; // depolama alanı kayıtta tutulmaz
    out.insert(out.end(), meta.extendedHeader.begin(), meta.extendedHeader.end());

    std::array<std::uint8_t, 0x18> self{}; // tür 0: Meta
    std::copy(metaId.begin(), metaId.end(), self.begin());
    std::memcpy(self.data() + 0x10, &metaSize, 5);
    out.insert(out.end(), self.begin(), self.end());
    for (const auto& info : meta.contents) {
        if (info.type != kDeltaFragment) {
            out.insert(out.end(), info.raw.begin(), info.raw.end());
        }
    }
    return out;
}

std::optional<ContentId> contentIdFromName(std::string_view name) {
    ContentId out{};
    if (name.size() < out.size() * 2 + 1 || name[out.size() * 2] != '.') {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        const int high = hexValue(name[i * 2]);
        const int low = hexValue(name[i * 2 + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        out[i] = static_cast<std::uint8_t>(high << 4 | low);
    }
    return out;
}

std::string toHex(std::span<const std::uint8_t> data) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (const auto byte : data) {
        out += digits[byte >> 4];
        out += digits[byte & 0xF];
    }
    return out;
}

std::string systemVersionText(std::uint32_t version) {
    return std::to_string(version >> 26) + "." + std::to_string(version >> 20 & 0x3F) + "." +
           std::to_string(version >> 16 & 0xF);
}

} // namespace install
