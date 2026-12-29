// USB diskleri bağlar, takma/çıkarma olaylarını bildirir.
// Disk salt okunurdur; yalnız düzenleme modu writable=true ile yeniden bağlar.
#pragma once

#include "platform/usb_drive.hpp"

#include <switch.h>

#include <functional>
#include <thread>
#include <vector>

namespace platform {

class UsbMonitor {
public:
    using Callback = std::function<void(std::vector<UsbDrive>, bool writable)>;

    UsbMonitor() = default;
    ~UsbMonitor();
    UsbMonitor(const UsbMonitor&) = delete;
    UsbMonitor& operator=(const UsbMonitor&) = delete;

    // callback arka plan thread'inde, bağlantının kipiyle birlikte çağrılır.
    Result start(Callback callback, bool writable = false);
    // Diskleri ayırır; yazılmış her şey bu sırada diske işlenmiş olur.
    void stop();
    // Bağlama kipi yalnız bağlanırken seçilebildiği için ayırıp yeniden bağlar.
    // Birkaç saniye sürebilir, arka plan thread'inde çağrılır.
    Result restart(bool writable);

private:
    void run();

    Callback m_callback;
    std::thread m_thread;
    UEvent m_exitEvent{};
    bool m_started = false;
    bool m_writable = false;
};

} // namespace platform
