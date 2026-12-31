// Kurulu oyunu kaldırma: sistemin "oldu" demesine güvenmez, konsoldan yeniden okur.
#pragma once

#include "install/target.hpp"

#include <functional>

namespace install {

struct RemovalOps {
    std::function<Rc()> askSystem;                       // ns: oyunu bütünüyle sil
    std::function<Rc(std::vector<MetaKey>& out)> remaining; // konsolda duran base, update, DLC
    std::function<Rc(const MetaKey& key)> removePart;    // kaydı ve başka oyunun kullanmadığı içerikleri
    std::function<Rc()> dropRecord;                      // ana ekran kaydı
    std::function<void()> wait;                          // sistem silmeyi bitiriyor olabilir
};

struct RemovalResult {
    Rc error = 0;           // sistemin hata kodu
    std::size_t left = 0;   // sonunda hâlâ duran paket; 0 ve error 0 ise oyun gerçekten gitti
    std::size_t direct = 0; // sistemin bırakıp doğrudan silinen paket
    Rc system = 0;          // sistemin ilk yanıtı, log için
    bool ok() const { return error == 0 && left == 0; }
};

// ns: oyunun kaydı yok. İçerikleri yine de duruyor olabilir.
constexpr Rc kNoApplicationRecord = 0x410;

// Sistem reddederse (kNoApplicationRecord dışında) zorlamaz, kodu döner.
RemovalResult removeGame(const RemovalOps& ops);

} // namespace install
