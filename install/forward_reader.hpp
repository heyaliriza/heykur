// Yalnız ileri giden bir akışı (PC'den gelen dosya) ReadAt gibi okutur.
// Başlıklar sonradan yeniden okunur; keep açıkken geçen baytlar bunun için saklanır.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace install {

class ForwardReader {
public:
    // Tam size bayt verir; akış biterse false.
    using Pull = std::function<bool(void* out, std::size_t size)>;
    explicit ForwardReader(Pull pull) : m_pull(std::move(pull)) {}

    void keep(bool on) { m_keep = on; }
    // Geçilmiş ve saklanmamış yer okunamaz: false.
    bool read(std::uint64_t offset, void* out, std::size_t size);

private:
    bool skipTo(std::uint64_t offset);
    bool pull(std::uint8_t* out, std::size_t size);

    Pull m_pull;
    std::uint64_t m_at = 0;
    bool m_keep = false;
    std::map<std::uint64_t, std::vector<std::uint8_t>> m_kept; // başlangıç -> bayt; çakışmaz
};

} // namespace install
