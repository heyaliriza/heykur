// Başlık + etiket + kaydırılan liste: Dosyalar ve Oyunlar ekranlarının ortak yapısı.
#pragma once

#include <borealis.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ui {

enum class Tone { Neutral, Accent, Warning };

struct Row {
    std::string icon = {}; // ui/icons.hpp
    std::string title = {};
    std::string subtitle = {};
    std::string detail = {};
    Tone tone = Tone::Neutral;
    bool operator==(const Row&) const = default;
};

// Listenin üstündeki ilerleme kartı: süren paket ve toplam.
struct Panel {
    std::string title;
    std::string detail;
    float fraction = 0; // 0..1
    std::string total;
    std::string speed;
    float totalFraction = 0;
};

class ListActivity : public brls::Activity, private brls::RecyclerDataSource {
public:
    ListActivity() = default;
    ~ListActivity() override;

    CONTENT_FROM_XML_RES("list.xml");
    void onContentAvailable() final;
    void onResume() override;

protected:
    virtual void onReady() = 0;
    virtual void onRow(std::size_t) {}
    // A tuşunun bu satırda ne yaptığı; boşsa tuş soluk görünür. Satırlar kurulurken sorulur.
    virtual std::string rowAction(std::size_t) const { return {}; }
    virtual void onBack() { leave(); }

    void setHeader(const std::string& title, const std::string& subtitle);
    void setChip(const std::string& text, Tone tone = Tone::Neutral);
    void setRows(std::vector<Row> rows, std::size_t focus = 0);
    // Yalnız bu satırı yeniler; kaydırma ve odak yerinde kalır.
    void updateRow(std::size_t index, Row row);
    // Satır sayısı aynıysa yalnız değişenleri yeniler; değilse listeyi baştan kurar.
    void refreshRows(std::vector<Row> rows, std::size_t focus);
    void setPanel(const std::optional<Panel>& panel);
    // Listeyi kilitler; iş 200 ms'den uzun sürerse bekleme göstergesi çıkar.
    void showLoading(const std::string& text);
    void setLoadingDetail(const std::string& text);
    void leave(std::function<void()> then = {}); // bu ekranı kapatır; then kapandıktan sonra çalışır

    // hidden: tuş çalışır ama alt çubukta yazmaz (yer yoksa menüde yazar).
    void addAction(brls::ControllerButton button, const std::string& hint, std::function<void()> action, bool hidden = false);
    void setAction(brls::ControllerButton button, const std::string& hint, bool available = true);

    std::optional<std::size_t> focusedRow() const;
    // Ekran silindikten sonra gelen arka plan sonuçları bununla elenir.
    std::shared_ptr<const std::atomic<bool>> closedFlag() const { return m_closed; }

private:
    int numberOfRows(brls::RecyclerFrame* recycler, int section) override;
    brls::RecyclerCell* cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) override;
    void didSelectRowAt(brls::RecyclerFrame* recycler, brls::IndexPath index) override;
    void fillCell(brls::RecyclerCell* cell, std::size_t index) const;
    bool isOnTop() const; // kapanmakta olan ekran sayılmaz
    void takeFocus();

    BRLS_BIND(brls::Box, m_root, "list/root");
    BRLS_BIND(brls::Label, m_title, "list/title");
    BRLS_BIND(brls::Label, m_subtitle, "list/subtitle");
    BRLS_BIND(brls::Box, m_chip, "list/chip");
    BRLS_BIND(brls::Label, m_chipText, "list/chip_text");
    BRLS_BIND(brls::Box, m_panel, "list/panel");
    BRLS_BIND(brls::Label, m_panelTitle, "list/panel_title");
    BRLS_BIND(brls::Label, m_panelDetail, "list/panel_detail");
    BRLS_BIND(brls::Box, m_panelBar, "list/panel_bar");
    BRLS_BIND(brls::Label, m_panelTotal, "list/panel_total");
    BRLS_BIND(brls::Label, m_panelSpeed, "list/panel_speed");
    BRLS_BIND(brls::Box, m_panelTotalBar, "list/panel_total_bar");
    BRLS_BIND(brls::RecyclerFrame, m_list, "list/rows");
    BRLS_BIND(brls::Box, m_loading, "list/loading");
    BRLS_BIND(brls::Label, m_loadingText, "list/loading_text");
    BRLS_BIND(brls::Label, m_loadingDetail, "list/loading_detail");

    std::vector<Row> m_rows{Row{}};
    std::uint64_t m_loadingTicket = 0;
    bool m_isLoading = false;
    bool m_leaving = false;
    std::shared_ptr<std::atomic<bool>> m_closed = std::make_shared<std::atomic<bool>>(false);
};

// Yalnız gösteren liste: oyun ayrıntısı, tanınmayanlar.
class InfoListActivity : public ListActivity {
public:
    InfoListActivity(std::string title, std::string subtitle, std::vector<Row> rows)
        : m_title(std::move(title)), m_subtitle(std::move(subtitle)), m_rows(std::move(rows)) {}

private:
    void onReady() override {
        setHeader(m_title, m_subtitle);
        setRows(std::move(m_rows));
    }

    std::string m_title;
    std::string m_subtitle;
    std::vector<Row> m_rows;
};

} // namespace ui
