#include "platform/storage_space.hpp"

#include <switch.h>

namespace platform {
namespace {

void read(NcmStorageId storage, std::optional<std::uint64_t>& free, std::uint64_t& total) {
    s64 all = 0;
    s64 left = 0;
    if (R_SUCCEEDED(nsGetStorageSize(storage, &all, &left)) && all > 0 && left >= 0) {
        free = static_cast<std::uint64_t>(left);
        total = static_cast<std::uint64_t>(all);
    }
}

// ns yanıt vermezse kartın dosya sistemine sorulur.
void readSdCard(StorageSpace& out) {
    s64 all = 0;
    s64 left = 0;
    char root[FS_MAX_PATH]{"/"};
    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    if (fs && R_SUCCEEDED(fsFsGetTotalSpace(fs, root, &all)) && R_SUCCEEDED(fsFsGetFreeSpace(fs, root, &left))) {
        out.sdCard = static_cast<std::uint64_t>(left);
        out.sdCardTotal = static_cast<std::uint64_t>(all);
    }
}

} // namespace

StorageSpace storageSpace() {
    StorageSpace out;
    if (R_SUCCEEDED(nsInitialize())) {
        read(NcmStorageId_SdCard, out.sdCard, out.sdCardTotal);
        read(NcmStorageId_BuiltInUser, out.internal, out.internalTotal);
        nsExit();
    }
    if (!out.sdCard) {
        readSdCard(out);
    }
    return out;
}

} // namespace platform
