#include "platform/keyboard.hpp"

#include <switch.h>

#include <vector>

namespace platform {

std::optional<std::string> askText(const std::string& title, const std::string& hint, const std::string& initial) {
    SwkbdConfig config;
    if (R_FAILED(swkbdCreate(&config, 0))) {
        return std::nullopt;
    }
    swkbdConfigMakePresetDefault(&config);
    swkbdConfigSetType(&config, SwkbdType_All);
    swkbdConfigSetHeaderText(&config, title.c_str());
    swkbdConfigSetSubText(&config, hint.c_str());
    swkbdConfigSetInitialText(&config, initial.c_str());
    swkbdConfigSetInitialCursorPos(&config, 1); // sona
    swkbdConfigSetStringLenMax(&config, 255);
    swkbdConfigSetBlurBackground(&config, true);

    std::vector<char> out(255 * 4 + 1);
    const Result rc = swkbdShow(&config, out.data(), out.size());
    swkbdClose(&config);
    if (R_FAILED(rc)) {
        return std::nullopt;
    }
    out.back() = '\0';
    return std::string(out.data());
}

} // namespace platform
