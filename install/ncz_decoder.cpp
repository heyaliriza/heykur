#include "install/ncz_decoder.hpp"

#include "install/copy.hpp"

#include <zstd.h>

#include <algorithm>
#include <cstring>

namespace install {
namespace {

class Input {
public:
    explicit Input(const std::function<bool(Bytes&)>& pull) : m_pull(pull) {}

    // En az bir bayt hazırsa true; veri bittiyse false.
    bool ready() {
        while (m_at == m_buffer.size()) {
            if (!m_pull(m_buffer)) {
                m_buffer.clear();
                m_at = 0;
                return false;
            }
            m_at = 0;
        }
        return true;
    }
    std::span<const std::uint8_t> data(std::uint64_t limit) const {
        return std::span(m_buffer).subspan(m_at, static_cast<std::size_t>(std::min<std::uint64_t>(limit, m_buffer.size() - m_at)));
    }
    void consume(std::size_t size) { m_at += size; }

private:
    const std::function<bool(Bytes&)>& m_pull;
    Bytes m_buffer;
    std::size_t m_at = 0;
};

// Tamponu doldurur, gönderirken şifreli bölümleri eski hâline getirir.
class Output {
public:
    Output(const core::NczInfo& info, std::uint64_t size, Target& target, const NczStreams& streams)
        : m_info(info), m_size(size), m_target(target), m_streams(streams) {}

    std::uint64_t left() const { return m_size - m_position - m_used; }

    // Yazılacak yer; durdurulduysa boş.
    std::span<std::uint8_t> space(std::uint64_t limit) {
        if (!m_open) {
            if (!m_streams.takeFree(m_buffer)) {
                return {};
            }
            m_buffer.resize(static_cast<std::size_t>(std::min<std::uint64_t>(kCopyBufferSize, m_size - m_position)));
            m_open = true;
            m_used = 0;
        }
        return std::span(m_buffer).subspan(m_used, static_cast<std::size_t>(std::min<std::uint64_t>(limit, m_buffer.size() - m_used)));
    }
    void wrote(std::size_t size) {
        m_used += size;
        if (m_open && m_used == m_buffer.size()) {
            encrypt();
            m_position += m_used;
            m_used = 0;
            m_open = false;
            m_streams.push(std::move(m_buffer));
        }
    }

private:
    void encrypt() {
        const std::uint64_t end = m_position + m_buffer.size();
        for (std::uint64_t at = std::max(m_position, core::kNczPlainSize); at < end;) {
            while (m_section < m_info.sections.size() &&
                   at >= m_info.sections[m_section].offset + m_info.sections[m_section].size) {
                ++m_section;
                m_cipher.reset();
            }
            if (m_section == m_info.sections.size()) {
                return;
            }
            const auto& section = m_info.sections[m_section];
            const std::uint64_t from = std::max(at, section.offset);
            const std::uint64_t to = std::min(end, section.offset + section.size);
            if (from < to && section.encrypted) {
                if (!m_cipher) {
                    // Sayacın alt yarısı, NCA içindeki yerin 16'da biridir (büyük uçlu).
                    auto counter = section.counter;
                    for (std::size_t i = 0; i < 8; ++i) {
                        counter[8 + i] = static_cast<std::uint8_t>(from >> 4 >> (56 - i * 8));
                    }
                    m_cipher = m_target.ctrCipher(section.key, counter);
                }
                m_cipher->crypt(m_buffer.data() + (from - m_position), static_cast<std::size_t>(to - from));
            }
            at = std::max(to, from);
        }
    }

    const core::NczInfo& m_info;
    const std::uint64_t m_size;
    Target& m_target;
    const NczStreams& m_streams;
    Bytes m_buffer;
    bool m_open = false;
    std::size_t m_used = 0;
    std::uint64_t m_position = 0; // gönderilmiş bayt
    std::size_t m_section = 0;
    std::unique_ptr<CtrCipher> m_cipher;
};

bool copyPlain(Input& in, Output& out, std::uint64_t size) {
    while (size > 0) {
        if (!in.ready()) {
            return false;
        }
        const auto space = out.space(size);
        const auto data = in.data(space.size());
        if (data.empty()) {
            return false;
        }
        std::memcpy(space.data(), data.data(), data.size());
        in.consume(data.size());
        out.wrote(data.size());
        size -= data.size();
    }
    return true;
}

bool skip(Input& in, std::uint64_t size) {
    while (size > 0) {
        if (!in.ready()) {
            return false;
        }
        const std::size_t part = in.data(size).size();
        in.consume(part);
        size -= part;
    }
    return true;
}

// compressed: bu bloktan okunabilecek en çok bayt; kalanı güncellenir.
bool inflate(ZSTD_DCtx* context, Input& in, Output& out, std::uint64_t& compressed, std::uint64_t size) {
    while (size > 0) {
        const bool more = compressed > 0 && in.ready();
        const auto data = more ? in.data(compressed) : std::span<const std::uint8_t>{};
        const auto space = out.space(size);
        if (space.empty()) {
            return false;
        }
        ZSTD_inBuffer from{data.data(), data.size(), 0};
        ZSTD_outBuffer to{space.data(), space.size(), 0};
        const std::size_t result = ZSTD_decompressStream(context, &to, &from);
        if (ZSTD_isError(result) || (from.pos == 0 && to.pos == 0)) {
            return false; // bozuk ya da eksik veri
        }
        in.consume(from.pos);
        compressed -= from.pos;
        out.wrote(to.pos);
        size -= to.pos;
    }
    return true;
}

} // namespace

bool decodeNcz(const core::NczInfo& info, std::uint64_t size, Target& target, const NczStreams& streams) {
    const std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> context(ZSTD_createDCtx(), ZSTD_freeDCtx);
    if (!context || size < core::kNczPlainSize) {
        return false;
    }
    ZSTD_DCtx_setParameter(context.get(), ZSTD_d_windowLogMax, 30); // "--long" ile sıkıştırılmış olabilir
    Input in(streams.pull);
    Output out(info, size, target, streams);
    if (!copyPlain(in, out, core::kNczPlainSize)) {
        return false;
    }
    if (info.blockSize == 0) {
        std::uint64_t unlimited = ~std::uint64_t{0};
        return inflate(context.get(), in, out, unlimited, out.left());
    }
    for (std::uint64_t compressed : info.blocks) {
        const std::uint64_t expected = std::min(info.blockSize, out.left());
        if (compressed >= expected) { // küçülmeyen blok sıkıştırılmadan durur
            if (compressed != expected || !copyPlain(in, out, expected)) {
                return false;
            }
            continue;
        }
        ZSTD_DCtx_reset(context.get(), ZSTD_reset_session_only);
        if (!inflate(context.get(), in, out, compressed, expected) || !skip(in, compressed)) {
            return false;
        }
    }
    return out.left() == 0;
}

} // namespace install
