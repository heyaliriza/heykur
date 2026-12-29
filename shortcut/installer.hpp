// Ana ekran kısayolunu kurar (yalnız konsolda).
#pragma once

#include <cstdint>
#include <string>

namespace shortcut {

inline constexpr std::uint64_t kTitleId = 0x05546F706C759000; // homebrew aralığı; loader.json ile aynı olmalı

struct InstallResult {
    enum class Status {
        Ok,
        RunningFromShortcut, // kendi üstüne yazılamaz
        MissingResource,
        Failed,   // kurulum adımı hata verdi
        Rejected, // sistem imzasız paketi açmayı reddetti; geri alındı
    };
    Status status = Status::Ok;
    std::uint32_t rc = 0;
    const char* step = "";
};

// nroPath: "sdmc:/.../uygulama.nro". Arka plan thread'inde çağrılır.
InstallResult install(const std::string& nroPath);

} // namespace shortcut
