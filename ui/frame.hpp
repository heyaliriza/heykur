// Bütün ekranların ortak çerçevesi: üstte logo şeridi (app:Banner, ui/logo.hpp), alt çubukta SD kart ve NAND durumu,
// arkada silik imza. XML'deki brls:AppletFrame ve brls:BottomBar bunlarla değişir.
#pragma once

#include "platform/storage_space.hpp"

#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace ui {

// Boş alanı kendi thread'inde birkaç saniyede bir ölçer: yükleme sürerken de tazelenir.
class StorageWatch {
public:
    using Read = std::function<platform::StorageSpace()>;
    explicit StorageWatch(Read read);
    ~StorageWatch();
    StorageWatch(const StorageWatch&) = delete;
    StorageWatch& operator=(const StorageWatch&) = delete;

    // Ölçüm değiştikçe artan sıra numarası; 0 ise henüz ölçülmedi.
    unsigned current(platform::StorageSpace& out) const;

private:
    void run();
    const Read m_read;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    platform::StorageSpace m_space;
    unsigned m_version = 0;
    bool m_stop = false;
    std::thread m_thread;
};

// Application::init'ten sonra, ilk ekrandan önce. watch ekranlardan uzun yaşamalı.
void registerFrame(const StorageWatch& watch);

} // namespace ui
