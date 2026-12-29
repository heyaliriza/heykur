// NCZ'yi özgün NCA'ya geri açar. Sonuç bayt bayt aynı olmalı; bunu çağıran
// SHA-256 ile denetler.
#pragma once

#include "core/ncz.hpp"
#include "install/target.hpp"

#include <functional>

namespace install {

struct NczStreams {
    // Sıradaki ham parça: önce ilk 0x4000 bayt, sonra dataOffset'ten başlayan veri.
    std::function<bool(Bytes&)> pull;
    std::function<bool(Bytes&)> takeFree; // boş tampon; false: durduruldu
    std::function<void(Bytes&&)> push;    // açılmış parça
};

// size: açılmış NCA'nın boyutu. Veri bozuksa, erken biterse ya da durdurulursa false.
bool decodeNcz(const core::NczInfo& info, std::uint64_t size, Target& target, const NczStreams& streams);

} // namespace install
