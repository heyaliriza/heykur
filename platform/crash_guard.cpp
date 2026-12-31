// Yöntem libnx'in "exception-handler" örneğinden.
#include <cstdint>

#include "platform/crash_guard.hpp"
#include "platform/crash_report.hpp"

#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>

namespace platform {
namespace {

// Çökme anında bellek ayrılamaz; hepsi önceden hazırdır.
char g_path[FS_MAX_PATH]{};
char g_package[1024]{};
char g_text[1536]{};
std::uint64_t g_base = 0;
std::uint64_t g_end = 0;
std::atomic<bool> g_recorded{false};

bool readable(std::uint64_t address, std::size_t size) {
    MemoryInfo info{};
    u32 page = 0;
    return address % 8 == 0 && R_SUCCEEDED(svcQueryMemory(&info, &page, address)) && (info.perm & Perm_R) &&
           address + size <= info.addr + info.size;
}

// Kodun içindeki adresler .elf'teki yere çevrilir; dışındakiler olduğu gibi kalır.
std::uint64_t place(std::uint64_t address) {
    return address >= g_base && address < g_end ? address - g_base : address;
}

void record(std::uint32_t kind, std::uint64_t pc, std::uint64_t lr, std::uint64_t fault, std::uint64_t frame) {
    if (!g_path[0] || g_recorded.exchange(true)) { // ilk hata asıl nedendir
        return;
    }
    std::uint64_t places[14]{fault, place(pc), place(lr)};
    std::size_t count = 3;
    while (count < std::size(places) && frame && readable(frame, 16)) {
        const auto* at = reinterpret_cast<const std::uint64_t*>(frame);
        places[count++] = place(at[1]);
        if (at[0] <= frame) { // çağrı zinciri hep yukarı gider
            break;
        }
        frame = at[0];
    }
    const std::size_t size = writeCrash(g_text, g_package, kind, std::span(places, count));

    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    FsFile file;
    if (!fs) {
        return;
    }
    fsFsDeleteFile(fs, g_path);
    if (R_SUCCEEDED(fsFsCreateFile(fs, g_path, static_cast<s64>(size), 0)) &&
        R_SUCCEEDED(fsFsOpenFile(fs, g_path, FsOpenMode_Write, &file))) {
        fsFileWrite(&file, 0, g_text, size, FsWriteOption_Flush);
        fsFileClose(&file);
    }
}

} // namespace

void startCrashGuard(const std::string& sdPath) {
    MemoryInfo info{};
    u32 page = 0;
    if (R_FAILED(svcQueryMemory(&info, &page, reinterpret_cast<u64>(&startCrashGuard)))) {
        return;
    }
    g_base = info.addr;
    g_end = info.addr + info.size;
    sdPath.copy(g_path, sizeof(g_path) - 1);
}

void setCrashPackage(const std::string& path) {
    std::memset(g_package, 0, sizeof(g_package));
    path.copy(g_package, sizeof(g_package) - 1);
}

void recordAbort(std::uint32_t kind) {
    const auto here = reinterpret_cast<std::uint64_t>(__builtin_return_address(0));
    record(kind, here, here, 0, reinterpret_cast<std::uint64_t>(__builtin_frame_address(0)));
}

} // namespace platform

extern "C" {

alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

void __libnx_exception_handler(ThreadExceptionDump* dump) {
    platform::record(dump->error_desc, dump->pc.x, dump->lr.x, dump->far.x, dump->fp.x);
}

// libnx ve deko3d ağır hatada bunu çağırır (-wrap).
void NX_NORETURN __real_diagAbortWithResult(Result rc);
void NX_NORETURN __wrap_diagAbortWithResult(Result rc) {
    platform::recordAbort(rc);
    __real_diagAbortWithResult(rc);
}

}
