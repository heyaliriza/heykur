#include "ui/list_activity.hpp"

#include "ui/text.hpp"

#include <algorithm>

namespace ui {
namespace {

constexpr float kRowHeight = 76;

NVGcolor color(const char* name) {
    return brls::Application::getTheme().getColor(name);
}

NVGcolor toneColor(Tone tone) {
    return color(tone == Tone::Accent ? "app/accent" : tone == Tone::Warning ? "app/warning" : "app/subtle");
}

NVGcolor toneBackground(Tone tone) {
    return color(tone == Tone::Accent    ? "app/accent_soft"
                 : tone == Tone::Warning ? "app/warning_soft"
                                         : "app/neutral_soft");
}

class RowCell : public brls::RecyclerCell {
public:
    RowCell() { inflateFromXMLRes("xml/row.xml"); }

    BRLS_BIND(brls::Box, badge, "row/badge");
    BRLS_BIND(brls::Label, icon, "row/icon");
    BRLS_BIND(brls::Label, title, "row/title");
    BRLS_BIND(brls::Label, subtitle, "row/subtitle");
    BRLS_BIND(brls::Label, detail, "row/detail");
};

} // namespace

ListActivity::~ListActivity() {
    m_closed->store(true);
}

void ListActivity::onContentAvailable() {
    m_list->estimatedRowHeight = kRowHeight;
    m_list->registerCell("Row", [] { return new RowCell(); });
    m_list->setDataSource(this, false);
    m_loading->setVisibility(brls::Visibility::GONE);
    setChip({});
    setPanel({});
    m_root->registerAction(
        tr("app/back"), brls::BUTTON_B,
        [this](brls::View*) {
            brls::sync([this, closed = closedFlag()] {
                if (!closed->load() && isOnTop()) {
                    onBack();
                }
            });
            return true;
        },
        false, false, brls::SOUND_BACK);
    onReady();
}

bool ListActivity::isOnTop() const {
    const auto activities = brls::Application::getActivitiesStack();
    return !m_leaving && !activities.empty() && activities.back() == this;
}

// Kapanma animasyonu bitene kadar ekran yığında kalır; o sırada odak alırsa
// silinen bir öğe odakta kalır.
void ListActivity::leave(std::function<void()> then) {
    if (!isOnTop()) {
        return;
    }
    m_leaving = true;
    brls::Application::popActivity(brls::TransitionAnimation::FADE, [then = std::move(then)] {
        if (then) {
            brls::sync(then);
        }
    });
}

void ListActivity::takeFocus() {
    if (isOnTop()) { // açık bir pencere varsa odağı ondan çalma
        brls::Application::giveFocus(m_isLoading ? static_cast<brls::View*>(m_loading) : m_list);
    }
}

// Üstteki pencere açıkken liste yenilendiyse eski odak artık listede değildir.
void ListActivity::onResume() {
    brls::delay(400, [this, closed = closedFlag()] { // pencerenin kapanma animasyonundan sonra
        if (closed->load()) {
            return;
        }
        auto* focus = brls::Application::getCurrentFocus();
        if (!focus || focus->getParentActivity() != this) {
            takeFocus();
        }
    });
}

void ListActivity::setHeader(const std::string& title, const std::string& subtitle) {
    m_title->setText(title);
    setTextOrHide(m_subtitle, subtitle);
}

void ListActivity::setChip(const std::string& text, Tone tone) {
    setTextOrHide(m_chipText, text);
    m_chip->setVisibility(text.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    m_chip->setBackgroundColor(toneBackground(tone));
    m_chipText->setTextColor(toneColor(tone));
}

void ListActivity::setPanel(const std::optional<Panel>& panel) {
    m_panel->setVisibility(panel ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    if (!panel) {
        return;
    }
    const auto percent = [](float fraction) { return std::clamp(fraction * 100.0F, 1.0F, 100.0F); };
    m_panelTitle->setText(panel->title);
    setTextOrHide(m_panelDetail, panel->detail);
    m_panelBar->setWidthPercentage(percent(panel->fraction));
    m_panelTotal->setText(panel->total);
    setTextOrHide(m_panelSpeed, panel->speed);
    m_panelTotalBar->setWidthPercentage(percent(panel->totalFraction));
}

// Liste hiç boş kalmamalı: RecyclerFrame sıfır satırda dizi dışına okur ve
// odaklanacak öğe kalmayınca kumanda tuşları çalışmaz.
void ListActivity::setRows(std::vector<Row> rows, std::size_t focus) {
    m_isLoading = false;
    ++m_loadingTicket;
    m_rows = std::move(rows);
    if (m_rows.empty()) {
        m_rows.push_back(Row{});
    }
    m_loading->setVisibility(brls::Visibility::GONE);
    m_list->setAlpha(1);
    m_list->setDefaultCellFocus(brls::IndexPath(0, focus));
    m_list->reloadData();
    takeFocus();
}

void ListActivity::showLoading(const std::string& text) {
    m_isLoading = true;
    const std::uint64_t ticket = ++m_loadingTicket;
    m_loadingText->setText(text);
    setLoadingDetail({});
    m_loading->setAlpha(0);
    m_loading->setVisibility(brls::Visibility::VISIBLE);
    takeFocus();
    brls::delay(200, [this, ticket, closed = closedFlag()] {
        if (!closed->load() && ticket == m_loadingTicket) {
            m_list->setAlpha(0);
            m_loading->setAlpha(1);
        }
    });
}

void ListActivity::setLoadingDetail(const std::string& text) {
    setTextOrHide(m_loadingDetail, text);
}

void ListActivity::addAction(brls::ControllerButton button, const std::string& hint, std::function<void()> action, bool hidden) {
    m_root->registerAction(hint, button, [this, action = std::move(action)](brls::View*) {
        // Satırlar tuş işlenirken değişmesin diye bir sonraki kareye bırakılır.
        brls::sync([this, action, closed = closedFlag()] {
            if (!closed->load() && isOnTop() && !m_isLoading) {
                action();
            }
        });
        return true;
    }, hidden);
}

void ListActivity::setAction(brls::ControllerButton button, const std::string& hint, bool available) {
    m_root->updateActionHint(button, hint);
    m_root->setActionAvailable(button, available);
    brls::Application::getGlobalHintsUpdateEvent()->fire();
}

std::optional<std::size_t> ListActivity::focusedRow() const {
    const auto* cell = dynamic_cast<RowCell*>(brls::Application::getCurrentFocus());
    if (!cell || m_isLoading) {
        return std::nullopt;
    }
    const auto row = static_cast<std::size_t>(cell->getIndexPath().row);
    return row < m_rows.size() ? std::optional(row) : std::nullopt;
}

int ListActivity::numberOfRows(brls::RecyclerFrame*, int) {
    return static_cast<int>(m_rows.size());
}

brls::RecyclerCell* ListActivity::cellForRow(brls::RecyclerFrame* recycler, brls::IndexPath index) {
    auto* cell = recycler->dequeueReusableCell("Row");
    fillCell(cell, static_cast<std::size_t>(index.row));
    return cell;
}

void ListActivity::updateRow(std::size_t index, Row row) {
    m_rows.at(index) = std::move(row);
    for (auto* view : m_list->getChildren()) {
        auto* box = dynamic_cast<brls::Box*>(view);
        if (!box) {
            continue;
        }
        for (auto* child : box->getChildren()) { // yalnız görünen hücreler
            auto* cell = dynamic_cast<RowCell*>(child);
            if (cell && static_cast<std::size_t>(cell->getIndexPath().row) == index) {
                fillCell(cell, index);
            }
        }
    }
}

void ListActivity::refreshRows(std::vector<Row> rows, std::size_t focus) {
    if (m_isLoading || rows.size() != m_rows.size()) {
        return setRows(std::move(rows), focus);
    }
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows[i] != m_rows[i]) {
            updateRow(i, std::move(rows[i]));
        }
    }
}

void ListActivity::fillCell(brls::RecyclerCell* view, std::size_t index) const {
    auto* cell = static_cast<RowCell*>(view);
    const Row& row = m_rows.at(index);
    cell->badge->setVisibility(row.icon.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    cell->badge->setBackgroundColor(toneBackground(row.tone));
    cell->icon->setText(row.icon);
    cell->icon->setTextColor(toneColor(row.tone));
    cell->title->setText(row.title);
    setTextOrHide(cell->subtitle, row.subtitle);
    setTextOrHide(cell->detail, row.detail);
    const std::string action = rowAction(index);
    cell->updateActionHint(brls::BUTTON_A, action.empty() ? tr("app/select") : action);
    cell->setActionAvailable(brls::BUTTON_A, !action.empty());
}

void ListActivity::didSelectRowAt(brls::RecyclerFrame*, brls::IndexPath index) {
    const auto row = static_cast<std::size_t>(index.row);
    brls::sync([this, row, closed = closedFlag()] {
        if (!closed->load() && isOnTop() && !m_isLoading && row < m_rows.size()) {
            onRow(row);
        }
    });
}

} // namespace ui
