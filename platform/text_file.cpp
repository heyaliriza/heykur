#include "platform/text_file.hpp"

#include "core/game_list.hpp"
#include "platform/directory_reader.hpp"

#include <cerrno>
#include <cstdio>

namespace platform {

TextFile readTextFile(const std::string& path, std::size_t maxSize) {
    TextFile out;
    errno = 0;
    std::FILE* in = std::fopen(path.c_str(), "rb");
    if (!in && errno == ENOENT) {
        // writeTextFile eskisini silip yenisini adlandıramadan kesildiyse tam kayıt burada kalır.
        in = std::fopen((path + ".tmp").c_str(), "rb");
    }
    if (!in) {
        out.error = errno ? errno : EIO;
        return out;
    }
    char buf[16384];
    while (const std::size_t got = std::fread(buf, 1, sizeof(buf), in)) {
        if (out.text.size() + got > maxSize) {
            out.error = EFBIG;
            break;
        }
        out.text.append(buf, got);
    }
    if (!out.error && std::ferror(in)) {
        out.error = EIO;
    }
    std::fclose(in);
    return out;
}

bool writeTextFile(const std::string& path, const std::string& text) {
    const std::string temp = path + ".tmp";
    std::FILE* out = std::fopen(temp.c_str(), "wb");
    if (!out) {
        return false;
    }
    const bool written = std::fwrite(text.data(), 1, text.size(), out) == text.size();
    if (std::fclose(out) != 0 || !written) {
        std::remove(temp.c_str());
        return false;
    }
    std::remove(path.c_str()); // SD karttaki rename var olanın üzerine yazmaz
    return std::rename(temp.c_str(), path.c_str()) == 0;
}

std::vector<std::string> findLists(const std::string& dir) {
    std::vector<std::string> out;
    for (const auto& entry : readDirectory(dir, std::atomic<bool>{false}).entries) {
        if (!entry.isDir && core::listFormatFromName(entry.name)) {
            out.push_back(entry.name);
        }
    }
    return out;
}

} // namespace platform
