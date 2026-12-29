#include "ui/theme.hpp"

#include <borealis.hpp>

#include <cstdint>

namespace ui {
namespace {

NVGcolor hex(std::uint32_t rgb, unsigned char alpha = 255) {
    return nvgRGBA(rgb >> 16 & 0xFF, rgb >> 8 & 0xFF, rgb & 0xFF, alpha);
}

struct Palette {
    std::uint32_t background, card, text, subtle, accent, accentText, warning, track;
};

void apply(brls::Theme& theme, const Palette& p) {
    theme.addColor("app/card", hex(p.card));
    theme.addColor("app/subtle", hex(p.subtle));
    theme.addColor("app/accent", hex(p.accent));
    theme.addColor("app/accent_soft", hex(p.accent, 36));
    theme.addColor("app/warning", hex(p.warning));
    theme.addColor("app/warning_soft", hex(p.warning, 40));
    theme.addColor("app/neutral_soft", hex(p.subtle, 40));
    theme.addColor("app/track", hex(p.track));

    theme.addColor("brls/clear", hex(p.background));
    theme.addColor("brls/background", hex(p.background));
    theme.addColor("brls/text", hex(p.text));
    theme.addColor("brls/text_disabled", hex(p.subtle));
    theme.addColor("brls/accent", hex(p.accent));
    theme.addColor("brls/click_pulse", hex(p.accent, 38));
    // Tek renkli odak çerçevesi, ayırıcı çizgi yok.
    theme.addColor("brls/highlight/background", hex(p.card));
    theme.addColor("brls/highlight/color1", hex(p.accent));
    theme.addColor("brls/highlight/color2", hex(p.accent));
    theme.addColor("brls/applet_frame/separator", hex(0, 0));
    theme.addColor("brls/sidebar/separator", hex(0, 0));
    theme.addColor("brls/list/listItem_value_color", hex(p.accent));
    theme.addColor("brls/button/primary_enabled_background", hex(p.accent));
    theme.addColor("brls/button/primary_enabled_text", hex(p.accentText));
}

} // namespace

void applyTheme() {
    apply(brls::Theme::getLightTheme(),
          {0xF5F6F8, 0xFFFFFF, 0x1B1D22, 0x6B7280, 0x3B6EF5, 0xFFFFFF, 0xC2410C, 0xE3E6EB});
    apply(brls::Theme::getDarkTheme(),
          {0x14161A, 0x1E2127, 0xF2F4F7, 0x9AA3AF, 0x5B8CFF, 0x0B0D11, 0xFB923C, 0x2D323B});
}

} // namespace ui
