// PC'nin "yükle" deposuna attığı paketleri alan taraf. Hepsi yanıtlayıcının thread'inde çağrılır.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace mtp {

class PackageSink {
public:
    virtual ~PackageSink() = default;
    virtual bool accepts(const std::string& name) const = 0;
    virtual void begin(const std::string& name, std::optional<std::uint64_t> size) = 0;
    // Yer açılana dek bekletebilir. Paket reddedildiyse veriyi yutar; sonucu end() söyler.
    virtual void write(const std::uint8_t* data, std::size_t size) = 0;
    // complete: dosya sonuna dek geldi. Dönüş: paket sağlam.
    virtual bool end(bool complete) = 0;
};

} // namespace mtp
