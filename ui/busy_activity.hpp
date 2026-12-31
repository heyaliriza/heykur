// Arka planda iş sürerken açılan bekleme penceresi.
#pragma once

#include <borealis.hpp>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace ui {

class BusyActivity : public brls::Activity {
public:
    using Cancel = std::shared_ptr<std::atomic<bool>>;

    // cancellable: B ile durdurulabilir. cancel, pencere silinirken de kurulur;
    // uygulamadan çıkılırsa iş yarıda kesilir.
    // question doluysa ilk B yalnız onu gösterir, kısa sürede ikinci B durdurur.
    BusyActivity(std::string text, Cancel cancel, bool cancellable, std::string question);
    ~BusyActivity() override;

    CONTENT_FROM_XML_RES("busy.xml");
    void onContentAvailable() override;
    void willAppear(bool resetState) override;
    bool isTranslucent() override { return true; }

    void setDetail(const std::string& text);
    void setProgress(float fraction); // 0..1, çubuğu gösterir
    std::shared_ptr<const std::atomic<bool>> closedFlag() const { return m_closed; }

    static BusyActivity* open(std::string text, Cancel cancel = {}, bool cancellable = false, std::string question = {});
    // Pencereyi kapatır, sonra next'i çalıştırır.
    void close(std::function<void()> next);

private:
    BRLS_BIND(brls::Box, m_root, "busy/root");
    BRLS_BIND(brls::Label, m_text, "busy/text");
    BRLS_BIND(brls::Label, m_detail, "busy/detail");
    BRLS_BIND(brls::Label, m_hint, "busy/hint");
    BRLS_BIND(brls::Box, m_track, "busy/track");
    BRLS_BIND(brls::Box, m_bar, "busy/bar");

    void onCancel();

    const std::string m_message;
    const Cancel m_cancel;
    const bool m_cancellable;
    const std::string m_question;
    bool m_asked = false;
    std::shared_ptr<std::atomic<bool>> m_closed = std::make_shared<std::atomic<bool>>(false);
};

// work(cancel, report) arka planda, done(sonuç) pencere kapandıktan sonra ana
// thread'de çalışır. report(metin[, 0..1]) ilerlemeyi pencereye yazar.
template <typename Work, typename Done>
void runBusy(const std::string& text, bool cancellable, Work work, Done done, const std::string& question = {}) {
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto* busy = BusyActivity::open(text, cancel, cancellable, question);
    // Tek nesne: seçilen dosyalar gibi uzun listeler her adımda kopyalanmasın.
    auto finish = std::make_shared<Done>(std::move(done));
    brls::async([busy, closed = busy->closedFlag(), cancel, work = std::move(work), finish] {
        const auto onScreen = [busy, closed](std::function<void()> action) {
            brls::sync([closed, action = std::move(action)] {
                if (!closed->load()) {
                    action();
                }
            });
        };
        const auto report = [onScreen, busy](std::string detail, float fraction = -1.0F) {
            onScreen([busy, fraction, detail = std::move(detail)] {
                busy->setDetail(detail);
                if (fraction >= 0) {
                    busy->setProgress(fraction);
                }
            });
        };
        auto result = std::make_shared<decltype(work(*cancel, report))>(work(*cancel, report));
        onScreen([busy, result, finish] { busy->close([result, finish] { (*finish)(*result); }); });
    });
}

} // namespace ui
