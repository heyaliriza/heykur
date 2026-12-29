// Konsolu PC'ye MTP aygıtı olarak tanıtan USB hattı (usb:ds, firmware 5.0+).
#pragma once

#include "mtp/transport.hpp"

#include <cstdint>
#include <memory>

namespace platform {

// Açılamazsa boş döner ve rc dolar. Silinince USB aygıtı kapanır.
std::unique_ptr<mtp::Transport> openMtpDevice(std::uint32_t& rc);

} // namespace platform
