#include "mtp/dataset.hpp"

namespace mtp {
namespace {

constexpr std::uint32_t kBad = 0xFFFD;

// Bozuk UTF-8 baytı U+FFFD olur; ad yine de listelenir.
std::u16string toUtf16(const std::string& text) {
    std::u16string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i++]);
        const int more = lead < 0x80 ? 0 : lead >> 5 == 6 ? 1 : lead >> 4 == 14 ? 2 : lead >> 3 == 30 ? 3 : -1;
        std::uint32_t code = more < 0 ? kBad : more == 0 ? lead : lead & (0x3F >> more);
        for (int n = 0; n < more; ++n) {
            if (i >= text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
                code = kBad;
                break;
            }
            code = code << 6 | (static_cast<unsigned char>(text[i++]) & 0x3F);
        }
        if (code > 0x10FFFF || (code >= 0xD800 && code < 0xE000)) {
            code = kBad;
        }
        if (code >= 0x10000) {
            out += static_cast<char16_t>(0xD800 + ((code - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + ((code - 0x10000) & 0x3FF));
        } else {
            out += static_cast<char16_t>(code);
        }
    }
    return out;
}

void appendUtf8(std::string& out, std::uint32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | code >> 6);
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | code >> 12);
        out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | code >> 18);
        out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
        out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

} // namespace

void Writer::string(const std::string& utf8) {
    auto text = toUtf16(utf8);
    if (text.empty()) {
        u8(0);
        return;
    }
    if (text.size() > 254) {
        text.resize(254);
    }
    u8(static_cast<std::uint8_t>(text.size() + 1)); // sondaki sıfır sayılır
    for (const char16_t c : text) {
        u16(c);
    }
    u16(0);
}

void Writer::array16(const std::vector<std::uint16_t>& values) {
    u32(static_cast<std::uint32_t>(values.size()));
    for (const auto value : values) {
        u16(value);
    }
}

void Writer::array32(const std::vector<std::uint32_t>& values) {
    u32(static_cast<std::uint32_t>(values.size()));
    for (const auto value : values) {
        u32(value);
    }
}

std::uint64_t Reader::get(std::size_t bytes) {
    if (!m_ok || m_data.size() - m_at < bytes) {
        m_ok = false;
        return 0;
    }
    std::uint64_t out = 0;
    for (std::size_t i = 0; i < bytes; ++i) {
        out |= static_cast<std::uint64_t>(m_data[m_at++]) << (8 * i);
    }
    return out;
}

void Reader::skip(std::size_t bytes) {
    if (!m_ok || m_data.size() - m_at < bytes) {
        m_ok = false;
    } else {
        m_at += bytes;
    }
}

std::string Reader::string() {
    const auto count = static_cast<std::size_t>(get(1));
    std::string out;
    std::uint32_t high = 0;
    bool ended = false;
    for (std::size_t i = 0; i < count && m_ok; ++i) {
        const std::uint32_t c = u16();
        if (c == 0) {
            ended = true;
        }
        if (ended) {
            continue; // kalanını da tüket
        }
        if (c >= 0xD800 && c < 0xDC00) {
            high = c;
            continue;
        }
        if (c >= 0xDC00 && c < 0xE000) {
            appendUtf8(out, high ? 0x10000 + ((high - 0xD800) << 10 | (c - 0xDC00)) : kBad);
        } else {
            appendUtf8(out, c);
        }
        high = 0;
    }
    return m_ok ? out : std::string{};
}

} // namespace mtp
