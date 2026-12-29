#include "ui/busy_activity.hpp"

#include "ui/text.hpp"

#include <algorithm>

namespace ui {

BusyActivity::BusyActivity(std::string text, Cancel cancel, bool cancellable, std::string question)
    : m_message(std::move(text)), m_cancel(std::move(cancel)), m_cancellable(cancellable), m_question(std::move(question)) {}

BusyActivity::~BusyActivity() {
    m_closed->store(true);
    if (m_cancel) {
        m_cancel->store(true);
    }
}

void BusyActivity::onContentAvailable() {
    m_text->setText(m_message);
    setDetail({});
    setTextOrHide(m_hint, {});
    m_track->setVisibility(brls::Visibility::GONE);
    m_root->registerAction(
        tr("app/cancel"), brls::BUTTON_B,
        [this](brls::View*) {
            onCancel();
            return true; // alttaki ekrana ya da çıkış sorusuna geçmesin
        },
        !m_cancellable);
}

void BusyActivity::onCancel() {
    if (!m_cancellable || !m_cancel || m_cancel->load()) {
        return;
    }
    if (!m_question.empty() && !m_asked) {
        m_asked = true;
        setTextOrHide(m_hint, m_question);
        brls::delay(4000, [this, closed = closedFlag()] {
            if (!closed->load() && !m_cancel->load()) {
                m_asked = false;
                setTextOrHide(m_hint, {});
            }
        });
        return;
    }
    m_cancel->store(true);
    setTextOrHide(m_hint, tr("app/stopping"));
}

void BusyActivity::willAppear(bool resetState) {
    Activity::willAppear(resetState);
    // Çıkış tuşu ekran açılırken otomatik eklenir; iş sürerken kapalı olmalı.
    m_root->registerAction("", brls::BUTTON_START, [](brls::View*) { return true; }, true);
}

void BusyActivity::setDetail(const std::string& text) {
    setTextOrHide(m_detail, text);
}

void BusyActivity::setProgress(float fraction) {
    m_track->setVisibility(brls::Visibility::VISIBLE);
    m_bar->setWidthPercentage(std::clamp(fraction * 100.0F, 1.0F, 100.0F));
}

BusyActivity* BusyActivity::open(std::string text, Cancel cancel, bool cancellable, std::string question) {
    auto* busy = new BusyActivity(std::move(text), std::move(cancel), cancellable, std::move(question));
    brls::Application::pushActivity(busy, brls::TransitionAnimation::NONE);
    return busy;
}

void BusyActivity::close(std::function<void()> next) {
    brls::Application::popActivity(brls::TransitionAnimation::NONE);
    brls::sync(next);
}

} // namespace ui
