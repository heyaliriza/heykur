// Ana ekran kısayolunun üç NCA'sını (program, control, meta) bellekte kurar.
// sphaira'nın (GPLv3) owo.cpp dosyasından uyarlandı. libnx'e bağlı değildir:
// SHA-256 ve başlık şifrelemesi dışarıdan verilir, böylece Mac'te test edilir.
//
// Paket Nintendo tarafından imzalı değildir ve imzalıymış gibi gösterilmez.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace shortcut {

using Bytes = std::vector<std::uint8_t>;
using Hash = std::array<std::uint8_t, 0x20>;

struct Crypto {
    std::function<Hash(std::span<const std::uint8_t>)> sha256;
    // 0xC00 baytlık NCA başlığını yerinde şifreler (AES-XTS).
    std::function<void(std::span<std::uint8_t>)> encryptHeader;
};

struct Input {
    std::uint64_t titleId = 0;
    std::uint8_t storageId = 0; // NcmStorageId
    Bytes loaderMain;           // exefs/main
    Bytes loaderNpdm;           // exefs/main.npdm
    Bytes nacp;                 // 0x4000
    Bytes icon;                 // 256x256 JPEG
    std::string nroPath;        // sdmc:/... .nro
};

enum class ContentType : std::uint8_t { Meta = 0, Program = 1, Control = 3 }; // NcmContentType

struct Nca {
    ContentType type;
    Bytes data;
    Hash hash; // ilk 16 baytı içerik kimliğidir
};

struct Package {
    std::vector<Nca> ncas; // meta sonda
    Bytes metaRecord;      // ncmContentMetaDatabaseSet'e verilen kayıt
};

Package build(const Input& input, const Crypto& crypto);

} // namespace shortcut
