// MTP konuşmasının altındaki USB hattı. Konsolda platform/usb_device, testlerde sahte PC.
#pragma once

#include <cstddef>

namespace mtp {

enum class Link {
    Ok,
    Stopped,      // kullanıcı kapattı
    Disconnected, // kablo çıktı ya da PC bağlantıyı sıfırladı
    Cancelled,    // PC süren aktarımı iptal etti
    Failed,
};

class Transport {
public:
    // Arabellekler bu hizada olmalı (usb:ds'nin koşulu).
    static constexpr std::size_t kAlignment = 0x1000;

    virtual ~Transport() = default;
    virtual std::size_t packetSize() = 0;
    // size, packetSize'ın katıdır. Arabellek dolunca ya da kısa paket gelince biter.
    virtual Link read(void* buffer, std::size_t size, std::size_t& received) = 0;
    // last: aktarımın son parçası; tam pakette biterse ardından boş paket gider.
    virtual Link write(const void* data, std::size_t size, bool last) = 0;
    // Başka thread'den: bekleyen okuma ve yazma Stopped ile döner.
    virtual void stop() = 0;
};

} // namespace mtp
