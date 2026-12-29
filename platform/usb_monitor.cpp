#include "platform/usb_monitor.hpp"

#include <usbhsfs.h>

#include <cstdio>

namespace platform {
namespace {

std::vector<UsbDrive> listDrives() {
    std::vector<UsbDrive> out;
    std::vector<UsbHsFsDevice> devices(usbHsFsGetMountedDeviceCount());
    if (devices.empty()) {
        return out;
    }
    devices.resize(usbHsFsListMountedDevices(devices.data(), static_cast<u32>(devices.size())));

    for (const auto& device : devices) {
        UsbDrive drive;
        drive.root = std::string(device.name) + "/";
        char id[32];
        std::snprintf(id, sizeof(id), "%04x-%04x-%u-%u-", device.vid, device.pid, device.lun, device.fs_idx);
        drive.id = std::string(id) + device.serial_number;
        drive.label = device.manufacturer;
        if (device.product_name[0]) {
            if (!drive.label.empty()) {
                drive.label += ' ';
            }
            drive.label += device.product_name;
        }
        drive.fsName = LIBUSBHSFS_FS_TYPE_STR(device.fs_type);
        drive.capacity = device.capacity;
        drive.readOnly = (device.flags & UsbHsFsMountFlags_ReadOnly) != 0;
        out.push_back(std::move(drive));
    }
    return out;
}

} // namespace

UsbMonitor::~UsbMonitor() {
    stop();
}

Result UsbMonitor::start(Callback callback, bool writable) {
    if (m_started) {
        return 0;
    }
    m_callback = std::move(callback); // hata olsa da restart() için saklanır
    // Bağlamadan ÖNCE ayarlanmalı. Düzenleme modu dışında diske yazılamaz:
    // FatFs, salt okunur bağlı diskte her yazmayı kendisi reddeder.
    usbHsFsSetFileSystemMountFlags(writable ? 0 : UsbHsFsMountFlags_ReadOnly);

    const Result rc = usbHsFsInitialize(0);
    if (R_FAILED(rc)) {
        return rc;
    }
    ueventCreate(&m_exitEvent, false);
    m_writable = writable;
    m_started = true;
    m_thread = std::thread([this] { run(); });
    return 0;
}

void UsbMonitor::stop() {
    if (!m_started) {
        return;
    }
    ueventSignal(&m_exitEvent);
    m_thread.join();
    usbHsFsExit();
    m_started = false;
}

Result UsbMonitor::restart(bool writable) {
    Callback callback = m_callback;
    stop();
    return start(std::move(callback), writable);
}

void UsbMonitor::run() {
    const Waiter status = waiterForUEvent(usbHsFsGetStatusChangeUserEvent());
    const Waiter exit = waiterForUEvent(&m_exitEvent);

    for (;;) {
        s32 index = -1;
        if (R_FAILED(waitMulti(&index, UINT64_MAX, status, exit))) {
            continue;
        }
        if (index == 1) {
            return;
        }
        m_callback(listDrives(), m_writable);
    }
}

} // namespace platform
