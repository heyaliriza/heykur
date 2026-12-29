// Son birkaç saniyeye göre hız ve kalan süre.
#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

namespace core {

class TransferRate {
public:
    void add(std::uint64_t milliseconds, std::uint64_t totalBytes) {
        m_samples.emplace_back(milliseconds, totalBytes);
        while (m_samples.size() > 2 && milliseconds - m_samples[1].first >= kWindow) {
            m_samples.pop_front();
        }
    }
    // İlk saniyede ve ilerleme yokken boş.
    std::optional<std::uint64_t> bytesPerSecond() const {
        if (m_samples.empty()) {
            return std::nullopt;
        }
        const auto time = m_samples.back().first - m_samples.front().first;
        const auto bytes = m_samples.back().second - m_samples.front().second;
        return time < 1000 || bytes == 0 ? std::nullopt : std::optional(bytes * 1000 / time);
    }
    std::optional<std::uint64_t> secondsLeft(std::uint64_t total) const {
        const auto rate = bytesPerSecond();
        if (!rate || *rate == 0 || m_samples.back().second > total) {
            return std::nullopt;
        }
        return (total - m_samples.back().second + *rate - 1) / *rate;
    }

private:
    static constexpr std::uint64_t kWindow = 5000;
    std::deque<std::pair<std::uint64_t, std::uint64_t>> m_samples;
};

// Bütün yüklemenin ortalaması; tahmini süre için. Duraklatılan zaman sayılmaz.
class AverageRate {
public:
    void add(std::uint64_t milliseconds, std::uint64_t totalBytes, bool resumed) {
        if (!resumed && milliseconds > m_last) {
            m_active += milliseconds - m_last;
        }
        m_last = milliseconds;
        m_bytes = totalBytes;
    }
    std::uint64_t activeSeconds() const { return m_active / 1000; }
    // İlk saniyeler yanıltır: 10 saniye dolmadan boş.
    std::optional<std::uint64_t> bytesPerSecond() const {
        return m_active < 10'000 || m_bytes == 0 ? std::nullopt : std::optional(m_bytes * 1000 / m_active);
    }

private:
    std::uint64_t m_last = 0;
    std::uint64_t m_active = 0;
    std::uint64_t m_bytes = 0;
};

// Yukarı yuvarlanır; en az 1.
inline std::uint64_t estimatedMinutes(std::uint64_t bytes, std::uint64_t bytesPerSecond) {
    return bytesPerSecond ? std::max<std::uint64_t>(1, (bytes / bytesPerSecond + 59) / 60) : 1;
}

} // namespace core
