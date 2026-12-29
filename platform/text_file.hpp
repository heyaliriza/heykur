// Küçük metin dosyaları: listeler, önbellek, missing.txt.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace platform {

struct TextFile {
    std::string text;
    int error = 0; // errno; EFBIG = maxSize'dan büyük
};
TextFile readTextFile(const std::string& path, std::size_t maxSize);

// Önce geçici dosyaya yazar, sonra yerine koyar. Yalnız SD kart için kullanılır.
bool writeTextFile(const std::string& path, const std::string& text);

// Klasördeki .txt, .csv ve .json listelerinin adları. Klasör yoksa boş.
std::vector<std::string> findLists(const std::string& dir);

} // namespace platform
