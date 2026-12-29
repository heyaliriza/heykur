#include "core/plan.hpp"

#include "core/ncz.hpp"
#include "core/title.hpp"

#include <algorithm>

namespace core {
namespace {

constexpr std::uint64_t kMaxNca = std::uint64_t{1} << 40;

} // namespace

std::optional<std::uint64_t> installedBytes(const ReadAt& read, const std::vector<ContainerFile>& files) {
    std::uint64_t total = 0;
    for (const auto& file : files) {
        if (file.name.ends_with(".nca")) {
            if (file.size > kMaxNca) {
                return std::nullopt;
            }
            total += file.size;
        } else if (file.name.ends_with(".ncz")) {
            const auto info = readNczInfo(read, file);
            if (!info) {
                return std::nullopt;
            }
            total += info->size;
        }
    }
    return total ? std::optional(total) : std::nullopt;
}

SizePair& SizePair::operator+=(const SizePair& other) {
    read += other.read;
    installed += other.installed;
    estimated = estimated || other.estimated;
    return *this;
}

SizePair packageSize(const Package& package, std::optional<std::uint64_t> installed) {
    SizePair out{package.size, installed.value_or(package.size), !installed || titleType(package.titleId) == TitleType::Update};
    if (!installed && (package.kind == PackageKind::Nsz || package.kind == PackageKind::Xcz)) {
        out.installed = package.size / 5 * 8; // sıkıştırma çoğu oyunda bundan azdır
    }
    return out;
}

SizePair PlanItem::total(bool includeDlc) const {
    SizePair out = base;
    out += update;
    if (includeDlc) {
        out += dlc;
    }
    return out;
}

SizePair planTotal(const std::vector<PlanItem>& items, bool includeDlc) {
    SizePair out;
    for (const auto& item : items) {
        if (!item.removed) {
            out += item.total(includeDlc);
        }
    }
    return out;
}

std::uint64_t shortfall(std::uint64_t needed, std::uint64_t free) {
    return needed > free ? needed - free : 0;
}

} // namespace core
