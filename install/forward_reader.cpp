#include "install/forward_reader.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace install {
namespace {

constexpr std::uint64_t kSmallGap = 64 * 1024; // bundan büyük boşluk saklanmaz (XCI'nin update bölümü gibi)
constexpr std::size_t kSkipSize = 256 * 1024;

} // namespace

bool ForwardReader::pull(std::uint8_t* out, std::size_t size) {
    if (!m_pull(out, size)) {
        return false;
    }
    if (m_keep) {
        m_kept.emplace(m_at, std::vector<std::uint8_t>(out, out + size));
    }
    m_at += size;
    return true;
}

bool ForwardReader::skipTo(std::uint64_t offset) {
    const bool keep = std::exchange(m_keep, m_keep && offset - m_at <= kSmallGap);
    std::vector<std::uint8_t> buffer(static_cast<std::size_t>(std::min<std::uint64_t>(offset - m_at, kSkipSize)));
    bool ok = true;
    while (ok && m_at < offset) {
        ok = pull(buffer.data(), static_cast<std::size_t>(std::min<std::uint64_t>(offset - m_at, buffer.size())));
    }
    m_keep = keep;
    return ok;
}

bool ForwardReader::read(std::uint64_t offset, void* out, std::size_t size) {
    auto* to = static_cast<std::uint8_t*>(out);
    if (offset > m_at && !skipTo(offset)) {
        return false;
    }
    while (size > 0 && offset < m_at) {
        auto it = m_kept.upper_bound(offset);
        if (it == m_kept.begin()) {
            return false;
        }
        --it;
        const std::uint64_t inside = offset - it->first;
        if (inside >= it->second.size()) {
            return false;
        }
        const std::size_t part = std::min(size, it->second.size() - static_cast<std::size_t>(inside));
        std::memcpy(to, it->second.data() + inside, part);
        to += part;
        offset += part;
        size -= part;
    }
    return size == 0 || pull(to, size);
}

} // namespace install
