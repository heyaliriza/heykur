#include "platform/usb_device.hpp"

#include <borealis/core/logger.hpp>
#include <switch.h>

#include <atomic>

namespace platform {
namespace {

using mtp::Link;

constexpr u64 kPoll = 100'000'000;        // 100 ms: durdurma ve kablo denetimi
constexpr u64 kCancelTimeout = 1'000'000'000;
constexpr u8 kRequestCancel = 0x64;       // Still Image sınıfı: aktarımı iptal et

// Kurulum sırası libnx'in usb_comms.c'sindeki (ISC) 5.0+ yoludur.
class MtpDevice : public mtp::Transport {
public:
    ~MtpDevice() override { usbDsExit(); }

    Result open() {
        Result rc = usbDsInitialize();
        if (R_FAILED(rc)) {
            return rc;
        }
        if (hosversionBefore(5, 0, 0)) {
            return MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
        }
        static const u16 languages[]{0x0409};
        u8 manufacturer = 0;
        u8 product = 0;
        u8 serial = 0;
        u8 name = 0;
        rc = usbDsAddUsbLanguageStringDescriptor(nullptr, languages, 1);
        if (R_SUCCEEDED(rc)) rc = usbDsAddUsbStringDescriptor(&manufacturer, "Nintendo");
        if (R_SUCCEEDED(rc)) rc = usbDsAddUsbStringDescriptor(&product, "Nintendo Switch");
        if (R_SUCCEEDED(rc)) rc = usbDsAddUsbStringDescriptor(&serial, "toplu-yukleyici");
        if (R_SUCCEEDED(rc)) rc = usbDsAddUsbStringDescriptor(&name, "MTP"); // Linux ve macOS araçları buna bakar

        usb_device_descriptor device{};
        device.bLength = USB_DT_DEVICE_SIZE;
        device.bDescriptorType = USB_DT_DEVICE;
        device.bcdUSB = 0x0110;
        device.bMaxPacketSize0 = 0x40;
        device.idVendor = 0x057E;
        device.idProduct = 0x4000;
        device.bcdDevice = 0x0100;
        device.iManufacturer = manufacturer;
        device.iProduct = product;
        device.iSerialNumber = serial;
        device.bNumConfigurations = 1;
        if (R_SUCCEEDED(rc)) rc = usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Full, &device);
        device.bcdUSB = 0x0200;
        if (R_SUCCEEDED(rc)) rc = usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_High, &device);
        device.bcdUSB = 0x0300;
        device.bMaxPacketSize0 = 0x09; // USB 3'te 2'nin kuvveti olarak yazılır
        if (R_SUCCEEDED(rc)) rc = usbDsSetUsbDeviceDescriptor(UsbDeviceSpeed_Super, &device);
        static const u8 bos[0x16]{
            0x05, USB_DT_BOS, 0x16, 0x00, 0x02,
            0x07, USB_DT_DEVICE_CAPABILITY, 0x02, 0x02, 0x00, 0x00, 0x00,
            0x0A, USB_DT_DEVICE_CAPABILITY, 0x03, 0x00, 0x0E, 0x00, 0x03, 0x00, 0x00, 0x00};
        if (R_SUCCEEDED(rc)) rc = usbDsSetBinaryObjectStore(bos, sizeof(bos));
        if (R_SUCCEEDED(rc)) rc = usbDsRegisterInterface(&m_interface);
        if (R_SUCCEEDED(rc)) rc = describe(name);
        if (R_SUCCEEDED(rc)) rc = usbDsInterface_EnableInterface(m_interface);
        if (R_SUCCEEDED(rc)) rc = usbDsEnable();
        return rc;
    }

    std::size_t packetSize() override {
        UsbDeviceSpeed speed = UsbDeviceSpeed_High;
        if (hosversionAtLeast(8, 0, 0)) {
            usbDsGetSpeed(&speed);
        }
        return speed == UsbDeviceSpeed_Super ? 1024 : speed == UsbDeviceSpeed_Full ? 64 : 512;
    }

    Link read(void* buffer, std::size_t size, std::size_t& received) override {
        received = 0;
        return transfer(m_out, buffer, size, received);
    }

    Link write(const void* data, std::size_t size, bool last) override {
        // Son parça tam pakette biterse aktarımın bittiğini boş paket söyler.
        if (const Result rc = usbDsEndpoint_SetZlt(m_in, last); R_FAILED(rc)) {
            return failed("SetZlt", rc);
        }
        std::size_t sent = 0;
        const auto link = transfer(m_in, const_cast<void*>(data), size, sent);
        return link == Link::Ok && sent != size ? Link::Failed : link;
    }

    void stop() override { m_stop.store(true); }

private:
    Result describe(u8 name) {
        const u8 number = static_cast<u8>(m_interface->interface_index);
        const u8 in = static_cast<u8>(USB_ENDPOINT_IN | (number + 1));
        const u8 out = static_cast<u8>(USB_ENDPOINT_OUT | (number + 1));
        const u8 event = static_cast<u8>(USB_ENDPOINT_IN | (number + 2));

        usb_interface_descriptor face{};
        face.bLength = USB_DT_INTERFACE_SIZE;
        face.bDescriptorType = USB_DT_INTERFACE;
        face.bInterfaceNumber = number;
        face.bNumEndpoints = 3;
        face.bInterfaceClass = 6; // Still Image / PTP: Windows MTP sürücüsünü buna bağlar
        face.bInterfaceSubClass = 1;
        face.bInterfaceProtocol = 1;
        face.iInterface = name;

        const auto endpoint = [](u8 address, u8 type, u16 packet, u8 interval) {
            usb_endpoint_descriptor out{};
            out.bLength = USB_DT_ENDPOINT_SIZE;
            out.bDescriptorType = USB_DT_ENDPOINT;
            out.bEndpointAddress = address;
            out.bmAttributes = type;
            out.wMaxPacketSize = packet;
            out.bInterval = interval;
            return out;
        };
        Result rc = 0;
        for (const auto& [speed, packet] : {std::pair{UsbDeviceSpeed_Full, u16{0x40}}, std::pair{UsbDeviceSpeed_High, u16{0x200}},
                                            std::pair{UsbDeviceSpeed_Super, u16{0x400}}}) {
            const auto append = [this, &rc, speed = speed](const void* data, std::size_t size) {
                if (R_SUCCEEDED(rc)) rc = usbDsInterface_AppendConfigurationData(m_interface, speed, data, size);
            };
            const auto add = [&](const usb_endpoint_descriptor& descriptor, bool bulk) {
                append(&descriptor, USB_DT_ENDPOINT_SIZE);
                if (speed == UsbDeviceSpeed_Super) {
                    usb_ss_endpoint_companion_descriptor companion{};
                    companion.bLength = sizeof(companion);
                    companion.bDescriptorType = USB_DT_SS_ENDPOINT_COMPANION;
                    companion.bMaxBurst = bulk ? 0x0F : 0;
                    companion.wBytesPerInterval = bulk ? 0 : 0x1C;
                    append(&companion, USB_DT_SS_ENDPOINT_COMPANION_SIZE);
                }
            };
            append(&face, USB_DT_INTERFACE_SIZE);
            add(endpoint(in, USB_TRANSFER_TYPE_BULK, packet, 0), true);
            add(endpoint(out, USB_TRANSFER_TYPE_BULK, packet, 0), true);
            add(endpoint(event, USB_TRANSFER_TYPE_INTERRUPT, 0x1C, 6), false);
        }
        if (R_SUCCEEDED(rc)) rc = usbDsInterface_RegisterEndpoint(m_interface, &m_in, in);
        if (R_SUCCEEDED(rc)) rc = usbDsInterface_RegisterEndpoint(m_interface, &m_out, out);
        if (R_SUCCEEDED(rc)) rc = usbDsInterface_RegisterEndpoint(m_interface, &m_event, event); // tanımda var, kullanılmaz
        return rc;
    }

    static UsbState state() {
        UsbState out = UsbState_Detached;
        return R_SUCCEEDED(usbDsGetState(&out)) ? out : UsbState_Detached;
    }
    // PC boştaki hattı uyutabilir (Suspended); oturum o sırada açık kalır.
    static bool lost() {
        const auto now = state();
        return now != UsbState_Configured && now != UsbState_Suspended;
    }

    static Link failed(const char* what, Result rc) {
        brls::Logger::warning("pc bağlantısı: {} 0x{:X}", what, rc);
        return Link::Failed;
    }

    // PC takılana dek bekler. Bağlantı bu arada koptuysa oturum da bitmiştir.
    Link waitReady() {
        while (state() != UsbState_Configured) {
            if (m_ready && lost()) {
                m_ready = false;
                return Link::Disconnected;
            }
            if (m_stop.load()) {
                return Link::Stopped;
            }
            if (R_SUCCEEDED(eventWait(usbDsGetStateChangeEvent(), kPoll))) {
                eventClear(usbDsGetStateChangeEvent());
            }
        }
        m_ready = true;
        return m_stop.load() ? Link::Stopped : Link::Ok;
    }

    // Denetim hattına gelen sınıf istekleri. Yanıtsız bırakılırsa PC zaman aşımını
    // bekler; hiçbiri zorunlu olmadığı için hepsi reddedilir, iptal ise uygulanır.
    bool cancelRequested() {
        if (R_FAILED(eventWait(&m_interface->SetupEvent, 0))) {
            return false;
        }
        eventClear(&m_interface->SetupEvent);
        u8 setup[8]{};
        const Result rc = usbDsInterface_GetSetupPacket(m_interface, setup, sizeof(setup));
        usbDsInterface_StallCtrl(m_interface);
        return R_SUCCEEDED(rc) && setup[1] == kRequestCancel;
    }

    Link abort(UsbDsEndpoint* endpoint, Link reason) {
        usbDsEndpoint_Cancel(endpoint);
        eventWait(&endpoint->CompletionEvent, kCancelTimeout);
        eventClear(&endpoint->CompletionEvent);
        UsbDsReportData report{};
        usbDsEndpoint_GetReportData(endpoint, &report);
        return reason;
    }

    Link transfer(UsbDsEndpoint* endpoint, void* buffer, std::size_t size, std::size_t& moved) {
        if (const auto link = waitReady(); link != Link::Ok) {
            return link;
        }
        u32 id = 0;
        if (const Result rc = usbDsEndpoint_PostBufferAsync(endpoint, buffer, size, &id); R_FAILED(rc)) {
            return failed("PostBuffer", rc);
        }
        while (R_FAILED(eventWait(&endpoint->CompletionEvent, kPoll))) {
            if (m_stop.load()) {
                return abort(endpoint, Link::Stopped);
            }
            if (lost()) {
                m_ready = false;
                return abort(endpoint, Link::Disconnected);
            }
            if (cancelRequested()) {
                return abort(endpoint, Link::Cancelled);
            }
        }
        eventClear(&endpoint->CompletionEvent);
        UsbDsReportData report{};
        u32 done = 0;
        Result rc = usbDsEndpoint_GetReportData(endpoint, &report);
        if (R_SUCCEEDED(rc)) rc = usbDsParseReportData(&report, id, nullptr, &done);
        if (R_FAILED(rc)) {
            if (lost()) {
                m_ready = false;
                return Link::Disconnected;
            }
            return failed("aktarım", rc);
        }
        moved = done;
        return Link::Ok;
    }

    UsbDsInterface* m_interface = nullptr;
    UsbDsEndpoint* m_in = nullptr;
    UsbDsEndpoint* m_out = nullptr;
    UsbDsEndpoint* m_event = nullptr;
    std::atomic<bool> m_stop{false};
    bool m_ready = false;
};

} // namespace

std::unique_ptr<mtp::Transport> openMtpDevice(std::uint32_t& rc) {
    auto device = std::make_unique<MtpDevice>();
    rc = device->open();
    if (R_FAILED(rc)) {
        return nullptr;
    }
    return device;
}

} // namespace platform
