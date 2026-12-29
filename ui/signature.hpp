// Programı yapanın adı. Destek satırı resimdir (ui/logo.hpp). Dil dosyasında ya da başka bir kaynakta
// değil, derlenmiş kodun içinde ve kodlanmış durur; .nro'da metin aranarak bulunmaz.
// Bu atıf GPLv3 md. 7(b) uyarınca korunmalıdır, bak: ATIF.md.
#pragma once

#include <array>
#include <cstddef>
#include <string>

namespace ui::signature {

template <std::size_t N>
struct Hidden {
    std::array<unsigned char, N> data{};
    consteval explicit Hidden(const char (&text)[N]) {
        for (std::size_t i = 0; i < N; ++i) {
            data[i] = static_cast<unsigned char>(static_cast<unsigned char>(text[i]) ^ key(i));
        }
    }
    static constexpr unsigned char key(std::size_t i) { return static_cast<unsigned char>(0xA7 + i * 29); }
    std::string text() const {
        std::string out(N - 1, '\0');
        for (std::size_t i = 0; i + 1 < N; ++i) {
            out[i] = static_cast<char>(data[i] ^ key(i));
        }
        return out;
    }
};

inline constexpr Hidden kAuthor{"heyaliriza"};

} // namespace ui::signature
