// Boyut hesabı: diskten okunacak ve kurulunca kaplanacak alan.
#pragma once

#include "core/container.hpp"
#include "core/library.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace core {

// NCA'ların açılmış toplamı. NSZ/XCZ'de açılmış boyut, her .ncz'nin bölüm
// tablosundan okunur; tablo bozuksa boş döner.
std::optional<std::uint64_t> installedBytes(const ReadAt& read, const std::vector<ContainerFile>& files);

struct SizePair {
    std::uint64_t read = 0;
    std::uint64_t installed = 0;
    bool estimated = false;

    SizePair& operator+=(const SizePair& other);
};

// installed: installedBytes sonucu; okunamadıysa boş, o zaman tahmin edilir.
// Update'ler hep tahminidir: içlerindeki fark parçaları kurulmayabilir, bunu
// yalnız CNMT söyler. Gösterilen değer üst sınırdır.
SizePair packageSize(const Package& package, std::optional<std::uint64_t> installed);

struct PlanItem {
    std::size_t game = 0; // Library::games sırası
    bool removed = false;
    SizePair base;
    SizePair update;
    SizePair dlc;

    SizePair total(bool includeDlc) const;
};

SizePair planTotal(const std::vector<PlanItem>& items, bool includeDlc);

// Eksik alan; sığıyorsa 0.
std::uint64_t shortfall(std::uint64_t needed, std::uint64_t free);

} // namespace core
