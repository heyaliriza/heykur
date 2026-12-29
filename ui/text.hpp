// Metin ve küçük pencere yardımcıları.
#pragma once

#include <borealis.hpp>

#include <functional>
#include <string>
#include <utility>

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
