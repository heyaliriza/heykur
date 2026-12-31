#include "platform/crash_report.hpp"

#include <cstdio>

namespace platform {

std::size_t writeCrash(std::span<char> out, const char* package, std::uint32_t kind, std::span<const std::uint64_t> places) {
    std::size_t used = 0;
    const auto add = [&](const char* format, auto value) {
        if (used < out.size()) {
            const int size = std::snprintf(out.data() + used, out.size() - used, format, value);
            used += size > 0 ? static_cast<std::size_t>(size) : 0;
        }
    };
    add("%s\n", package);
    add("%X", kind);
    for (const auto place : places) {
        add(" %llX", static_cast<unsigned long long>(place));
    }
    return used < out.size() ? used : out.size() - 1; // sığmayan kısım kesilir
}

std::optional<Crash> parseCrash(std::string_view text) {
    const auto end = text.find('\n');
    if (end == std::string_view::npos || end + 1 == text.size()) {
        return std::nullopt;
    }
    const auto code = text.substr(end + 1);
    return Crash{std::string(text.substr(0, end)), std::string(code.substr(0, code.find('\n')))};
}

} // namespace platform
