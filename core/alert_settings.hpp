// Yükleme bitince ne olacağı; SD kartta küçük bir metin dosyasında durur.
#pragma once

#include <string>
#include <string_view>

namespace core {

struct AlertSettings {
    bool sound = true;
    bool rumble = true;
    bool sleep = false;
    bool operator==(const AlertSettings&) const = default;
};

inline std::string serializeAlerts(const AlertSettings& s) {
    const auto line = [](const char* name, bool on) { return std::string(name) + (on ? "=1\n" : "=0\n"); };
    return line("ses", s.sound) + line("titresim", s.rumble) + line("uyku", s.sleep);
}

// Eksik ya da bozuk satırda varsayılan kalır.
inline AlertSettings parseAlerts(std::string_view text) {
    AlertSettings out;
    const auto read = [text](std::string_view name, bool& value) {
        for (const bool on : {false, true}) {
            const std::string line = std::string(name) + (on ? "=1" : "=0");
            if (text.starts_with(line) || text.find("\n" + line) != std::string_view::npos) {
                value = on;
            }
        }
    };
    read("ses", out.sound);
    read("titresim", out.rumble);
    read("uyku", out.sleep);
    return out;
}

} // namespace core
