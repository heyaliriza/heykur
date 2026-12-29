#include "ui/frame.hpp"

#include "core/listing.hpp"
#include "ui/logo.hpp"
#include "ui/signature.hpp"
#include "ui/text.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <chrono>

namespace ui {
namespace {

const StorageWatch* g_watch = nullptr;

const std::string kMeterXml = R"xml(
<brls:Box width="auto" height="auto" axis="column" shrink="0">
    <brls:Box width="auto" height="auto" axis="row">
        <brls:Label id="meter/name" width="auto" height="auto" fontSize="14" shrink="0" singleLine="true"
            textColor="@theme/app/subtle" />
        <brls:Label id="meter/text" width="auto" height="auto" grow="1.0" fontSize="14" singleLine="true"
            horizontalAlign="right" />
    </brls:Box>
    <brls:Box width="auto" height="4" axis="row" cornerRadius="2" marginTop="6" backgroundColor="@theme/app/track">
        <brls:Box id="meter/used" width="1%" height="4" cornerRadius="2" />
    </brls:Box>
</brls:Box>
)xml";

class Meter : public brls::Box {
public:
    Meter(const std::string& name, float width) {
        inflateFromXMLString(kMeterXml);
        setWidth(width);
        m_name->setText(name);
        m_text->setText("…");
    }
    void show(const std::optional<std::uint64_t>& free, std::uint64_t total) {
        const double used = free && total ? 1.0 - static_cast<double>(std::min(*free, total)) / static_cast<double>(total) : 0.0;
        m_text->setText(free ? tr("home/free", core::formatBytes(*free)) : tr("app/no_storage"));
        m_used->setWidthPercentage(static_cast<float>(std::max(used * 100.0, 1.0)));
        m_used->setBackgroundColor(brls::Application::getTheme().getColor(used > 0.9 ? "app/warning" : "app/accent"));
    }

private:
    BRLS_BIND(brls::Label, m_name, "meter/name");
    BRLS_BIND(brls::Label, m_text, "meter/text");
    BRLS_BIND(brls::Box, m_used, "meter/used");
};

class Footer : public brls::BottomBar {
public:
    Footer() {
        // Saat ve wifi yer kaplayıp tuş yazılarını kestiriyordu; solda pil ile hafıza durumu kalır.
        auto* time = getView("brls/hints/time");
        time->setVisibility(brls::Visibility::GONE);
        getView("brls/wireless")->setVisibility(brls::Visibility::GONE);
        auto* left = time->getParent();
        left->setShrink(0);
        // Genişlikler "1023,9 GB boş" sığacak kadardır.
        left->addView(m_sd = new Meter("SD", 134));
        left->addView(m_nand = new Meter("NAND", 158));
        m_nand->setMarginLeft(22);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override {
        platform::StorageSpace space;
        if (const unsigned version = g_watch->current(space); version != m_shown) {
            m_shown = version;
            m_sd->show(space.sdCard, space.sdCardTotal);
            m_nand->show(space.internal, space.internalTotal);
        }
        BottomBar::draw(vg, x, y, width, height, style, ctx);
    }

private:
    Meter* m_sd;
    Meter* m_nand;
    unsigned m_shown = 0;
};

class Frame : public brls::AppletFrame {
public:
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override {
        if (getFooter()->getVisibility() == brls::Visibility::VISIBLE) { // pencerelerde yok
            static const std::string author = signature::kAuthor.text();
            NVGcolor color = ctx->theme.getColor("brls/text");
            color.a = 0.05F * getAlpha();
            nvgSave(vg);
            nvgTranslate(vg, x + width / 2, y + height / 2);
            nvgRotate(vg, -0.3F);
            nvgFontFaceId(vg, brls::Application::getDefaultFont());
            nvgFontSize(vg, 250);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, color);
            nvgText(vg, 0, 0, author.c_str(), nullptr);
            nvgRestore(vg);
        }
        AppletFrame::draw(vg, x, y, width, height, style, ctx);
    }
};

} // namespace

StorageWatch::StorageWatch(Read read) : m_read(std::move(read)), m_thread([this] { run(); }) {}

StorageWatch::~StorageWatch() {
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

unsigned StorageWatch::current(platform::StorageSpace& out) const {
    const std::lock_guard lock(m_mutex);
    out = m_space;
    return m_version;
}

void StorageWatch::run() {
    std::unique_lock lock(m_mutex);
    while (!m_stop) {
        lock.unlock();
        const auto space = m_read();
        lock.lock();
        if (m_version == 0 || space != m_space) {
            m_space = space;
            ++m_version;
        }
        m_wake.wait_for(lock, std::chrono::seconds(4), [this] { return m_stop; });
    }
}

void registerFrame(const StorageWatch& watch) {
    g_watch = &watch;
    brls::Application::registerXMLView("brls:BottomBar", [] { return static_cast<brls::View*>(new Footer()); });
    brls::Application::registerXMLView("brls:AppletFrame", [] { return static_cast<brls::View*>(new Frame()); });
    brls::Application::registerXMLView("app:Banner", createBanner);
}

} // namespace ui
