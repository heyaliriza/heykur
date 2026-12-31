#include "install/removal.hpp"

namespace install {

RemovalResult removeGame(const RemovalOps& ops) {
    RemovalResult out;
    out.system = ops.askSystem();
    if (out.system && out.system != kNoApplicationRecord) {
        out.error = out.system;
    }

    std::vector<MetaKey> parts;
    const auto read = [&] {
        parts.clear();
        const Rc rc = ops.remaining(parts);
        out.left = parts.size();
        return rc;
    };
    if (const Rc rc = read()) { // denetlenemeyen kaldırma başarılı sayılmaz
        out.error = out.error ? out.error : rc;
        return out;
    }
    if (out.error) {
        return out;
    }
    constexpr int kTries = 3;
    for (int i = 0; i < kTries && !parts.empty(); ++i) {
        ops.wait();
        if (const Rc rc = read()) {
            out.error = rc;
            return out;
        }
    }

    if (!parts.empty()) {
        Rc failure = 0;
        for (const auto& key : parts) {
            if (const Rc rc = ops.removePart(key)) {
                failure = failure ? failure : rc;
            } else {
                ++out.direct;
            }
        }
        const Rc rc = read();
        out.error = failure ? failure : rc;
    }
    // Sistemde kayıt kaldıysa ana ekranda açılmayan bir simge kalırdı.
    if (out.ok() && (out.direct || out.system)) {
        const Rc rc = ops.dropRecord();
        out.error = rc == kNoApplicationRecord ? 0 : rc;
    }
    return out;
}

} // namespace install
