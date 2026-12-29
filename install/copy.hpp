// Paketten hedefe sınırlı tamponla kopyalar. Okuma ve (NCZ ise) açma ayrı
// thread'lerde, hash ve yazma çağıran thread'de.
#pragma once

#include "core/container.hpp"
#include "core/ncz.hpp"
#include "install/target.hpp"

#include <atomic>
#include <functional>

namespace install {

struct CopyResult {
    enum class Status { Ok, Cancelled, ReadFailed, DecodeFailed, WriteFailed };
    Status status = Status::Ok;
    Rc rc = 0; // WriteFailed
    Hash hash{};
};

inline constexpr std::size_t kCopyBufferSize = 4 * 1024 * 1024;
inline constexpr std::size_t kCopyBufferCount = 4;

// ncz doluysa dosya açılarak yazılır. size: yazılacak bayt (açılmış boyut).
CopyResult copyContent(const core::ReadAt& read, const core::ContainerFile& file, const core::NczInfo* ncz,
                       std::uint64_t size, Target& target, const Placeholder& placeholder,
                       const std::atomic<bool>& cancel, const std::function<void(std::uint64_t bytes)>& written = {});

} // namespace install
