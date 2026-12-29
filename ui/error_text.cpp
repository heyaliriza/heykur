#include "ui/error_text.hpp"

#include "ui/text.hpp"

#include <cerrno>
#include <cstring>

namespace ui {

std::string errorText(int error) {
    switch (error) {
    case EEXIST:
        return tr("files/error_exists");
    case ENOENT:
        return tr("files/error_missing");
    case EINVAL:
        return tr("files/error_inside");
    case EROFS:
        return tr("files/error_read_only");
    case EACCES:
        return tr("files/error_access");
    default:
        return tr("files/error_other", error, std::strerror(error));
    }
}

std::string nameErrorText(core::NameError error) {
    switch (error) {
    case core::NameError::Empty:
        return tr("files/name_empty");
    case core::NameError::TooLong:
        return tr("files/name_long");
    case core::NameError::BadCharacter:
        return tr("files/name_character");
    case core::NameError::BadEnding:
        return tr("files/name_ending");
    case core::NameError::None:
        break;
    }
    return {};
}

std::string trim(const std::string& text) {
    const auto first = text.find_first_not_of(' ');
    return first == std::string::npos ? std::string{} : text.substr(first, text.find_last_not_of(' ') - first + 1);
}

} // namespace ui
