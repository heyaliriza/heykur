#include "ui/logo.hpp"

#include <borealis/core/cache_helper.hpp>

#include <cstdint>
#include <string>

// LOGO_DIR CMake'ten gelir. Çevirici dosyayı olduğu gibi nesne dosyasına koyar.
#define EMBED(name, file)                                                                          \
    asm(".pushsection .rodata." #name ",\"a\"\n.balign 16\n.global " #name "\n.global " #name       \
        "_end\n" #name ":\n.incbin \"" LOGO_DIR "/" file "\"\n" #name "_end:\n.byte 0\n.popsection\n"); \
    extern "C" const unsigned char name[];                                                          \
    extern "C" const unsigned char name##_end[];

EMBED(logo_wordmark_dark, "yazi-koyu.png")
EMBED(logo_wordmark_light, "yazi-acik.png")
EMBED(logo_tagline_dark, "alt-koyu.png")
EMBED(logo_tagline_light, "alt-acik.png")
EMBED(logo_support_dark, "destek-koyu.png")
EMBED(logo_support_light, "destek-acik.png")
EMBED(logo_contact, "numara.png")
#undef EMBED

namespace ui {
namespace {

const std::string kBannerXml = R"xml(
<brls:Box width="auto" height="60" axis="row" alignItems="center" shrink="0">
    <brls:Image id="banner/logo" width="216" height="60" shrink="0" scalingType="fit" />
    <brls:Image id="banner/tagline" width="300" height="23" shrink="0" marginLeft="18" marginTop="25" scalingType="fit" />
    <brls:Box width="auto" height="auto" grow="1.0" />
    <brls:Image id="banner/support_logo" width="121" height="26.5" shrink="0" scalingType="fit" />
    <brls:Image id="banner/contact" width="306" height="26.5" shrink="0" scalingType="fit" />
</brls:Box>
)xml";

class Banner : public brls::Box {
public:
    Banner() {
        inflateFromXMLString(kBannerXml);
        // Resimler her ekranda yeniden açılmaz; dokuyu borealis'in önbelleği tutar.
        const auto set = [](brls::Image* view, const unsigned char* begin, const unsigned char* end) {
            const std::string key = "logo/" + std::to_string(reinterpret_cast<std::uintptr_t>(begin));
            view->setFreeTexture(false);
            auto& cache = brls::TextureCache::instance();
            if (const int texture = cache.getCache(key); texture > 0) {
                view->innerSetImage(texture);
            } else {
                view->setImageFromMem(begin, static_cast<int>(end - begin));
                cache.addCache(key, static_cast<std::size_t>(view->getTexture()));
            }
        };
        if (brls::Application::getThemeVariant() == brls::ThemeVariant::DARK) {
            set(m_logo, logo_wordmark_dark, logo_wordmark_dark_end);
            set(m_tagline, logo_tagline_dark, logo_tagline_dark_end);
            set(m_supportLogo, logo_support_dark, logo_support_dark_end);
        } else {
            set(m_logo, logo_wordmark_light, logo_wordmark_light_end);
            set(m_tagline, logo_tagline_light, logo_tagline_light_end);
            set(m_supportLogo, logo_support_light, logo_support_light_end);
        }
        set(m_contact, logo_contact, logo_contact_end); // neon mavi iki temada da aynı
    }

private:
    BRLS_BIND(brls::Image, m_logo, "banner/logo");
    BRLS_BIND(brls::Image, m_tagline, "banner/tagline");
    BRLS_BIND(brls::Image, m_supportLogo, "banner/support_logo");
    BRLS_BIND(brls::Image, m_contact, "banner/contact");
};

} // namespace

brls::View* createBanner() {
    return new Banner();
}

} // namespace ui
