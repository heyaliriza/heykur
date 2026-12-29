// Yükleme sonuçlarının metinleri; tek paket ve kuyruk ekranları kullanır.
#pragma once

#include "core/transfer_rate.hpp"
#include "install/queue.hpp"

#include <string>

namespace ui {

std::string stepText(install::Step step);
std::string reasonText(const install::Failure& failure);
std::string speedText(const core::TransferRate& rate, std::uint64_t left); // hız ve kalan süre; belli değilse boş
std::string estimateText(std::uint64_t minutes); // "72 dk (1 sa 12 dk)"
void logFailure(const install::Failure& failure);

std::string jobTitle(const install::Job& job); // "Update v65536"
std::string jobResult(const install::Job& job); // "Yüklendi", "zaten yüklü", hata nedeni ve kodu
std::string countsText(const install::QueueCounts& counts);
// SD karta yazılan sonuç: paket başına durum ve hata kodu.
std::string queueReport(const install::Queue& queue);

} // namespace ui
