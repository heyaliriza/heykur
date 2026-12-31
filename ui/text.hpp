// Metin ve küçük pencere yardımcıları.
#pragma once

#include <borealis.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ui {

template <typename... Args>
std::string tr(const std::string& key, Args&&... args) {
    return brls::getStr(key, std::forward<Args>(args)...);
}

// Boş metinli Label, borealis'te kalan bütün alanı kaplar; boşsa gizlenir.
inline void setTextOrHide(brls::Label* label, const std::string& text) {
    label->setText(text);
    label->setVisibility(text.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
}

constexpr std::size_t kNameInDialog = 32; // pencerede tek satıra sığan ad

// Soruda ve hata penceresinde: ilk birkaçı, sonra "ve N tane daha". Pencere
// ekrandan taşarsa düğmeler görünmez; adlar bu yüzden kısaltılıp verilir.
inline std::string shortList(const std::vector<std::string>& lines, std::size_t shown = 5) {
    std::string out;
    for (std::size_t i = 0; i < lines.size() && i < shown; ++i) {
        out += (i ? "\n" : "") + lines[i];
    }
    return lines.size() > shown ? out + "\n" + tr("app/more", lines.size() - shown) : out;
}

inline void showMessage(const std::string& text) {
    auto* dialog = new brls::Dialog(text);
    dialog->addButton(tr("app/ok"), [] {});
    dialog->open();
}

// Odak "Vazgeç"te başlar: yanlışlıkla basılan A hiçbir şey yapmaz.
inline void confirm(const std::string& text, const std::string& action, std::function<void()> onYes) {
    auto* dialog = new brls::Dialog(text);
    dialog->addButton(tr("app/cancel"), [] {});
    // Pencere kapanırken yeni ekran açılmasın diye bir sonraki kareye bırakılır.
    dialog->addButton(action, [onYes = std::move(onYes)] { brls::sync(onYes); });
    dialog->open();
}

} // namespace ui
