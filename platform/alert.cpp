#include "platform/alert.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace platform {
namespace {

constexpr u32 kRate = 48000;
constexpr std::size_t kChannels = 2;
constexpr u64 kMillisecond = 1'000'000;

struct Note {
    double hertz;
    double seconds;
};

// Notaları sırayla çalar; başında ve sonunda yumuşatır ki çıtırtı olmasın.
void playNotes(const std::vector<Note>& notes) {
    std::size_t frames = 0;
    for (const auto& note : notes) frames += static_cast<std::size_t>(note.seconds * kRate);
    const std::size_t bytes = frames * kChannels * sizeof(s16);
    const std::size_t size = (bytes + 0xFFF) & ~std::size_t{0xFFF};
    auto* samples = static_cast<s16*>(std::aligned_alloc(0x1000, size));
    if (!samples) return;
    std::fill_n(samples, size / sizeof(s16), s16{0});
    std::size_t at = 0;
    for (const auto& note : notes) {
        const auto count = static_cast<std::size_t>(note.seconds * kRate);
        for (std::size_t i = 0; i < count; ++i, ++at) {
            const double fade = std::min({1.0, static_cast<double>(i) / 480, static_cast<double>(count - i) / 4800});
            const double wave = std::sin(2 * M_PI * note.hertz * static_cast<double>(i) / kRate);
            samples[at * 2] = samples[at * 2 + 1] = static_cast<s16>(wave * fade * 9000);
        }
    }
    AudioOutBuffer buffer{};
    buffer.buffer = samples;
    buffer.buffer_size = size;
    buffer.data_size = bytes;
    if (R_SUCCEEDED(audoutInitialize())) {
        if (R_SUCCEEDED(audoutStartAudioOut())) {
            if (R_SUCCEEDED(audoutAppendAudioOutBuffer(&buffer))) {
                AudioOutBuffer* released = nullptr;
                u32 count = 0;
                audoutWaitPlayFinish(&released, &count, 2000 * kMillisecond);
            }
            audoutStopAudioOut();
        }
        audoutExit();
    }
    std::free(samples); // servis kapandı, tamponu artık kimse okumaz
}

class Rumble {
public:
    Rumble() {
        add(HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld, 2);
        const u32 styles = hidGetNpadStyleSet(HidNpadIdType_No1);
        if (styles & HidNpadStyleTag_NpadFullKey) add(HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey, 2);
        if (styles & HidNpadStyleTag_NpadJoyDual) add(HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual, 2);
        if (styles & HidNpadStyleTag_NpadJoyLeft) add(HidNpadIdType_No1, HidNpadStyleTag_NpadJoyLeft, 1);
        if (styles & HidNpadStyleTag_NpadJoyRight) add(HidNpadIdType_No1, HidNpadStyleTag_NpadJoyRight, 1);
    }
    void set(float strength) {
        const HidVibrationValue value{strength, 160.0F, strength, 320.0F};
        for (const auto& handle : m_handles) hidSendVibrationValue(handle, &value);
    }

private:
    void add(HidNpadIdType id, HidNpadStyleTag style, s32 count) {
        HidVibrationDeviceHandle handles[2];
        if (R_SUCCEEDED(hidInitializeVibrationDevices(handles, count, id, style))) {
            m_handles.insert(m_handles.end(), handles, handles + count);
        }
    }
    std::vector<HidVibrationDeviceHandle> m_handles;
};

} // namespace

void playAlert(bool ok, bool sound, bool rumble) {
    if (rumble) {
        Rumble motor;
        const int pulses = ok ? 1 : 2;
        for (int i = 0; i < pulses; ++i) {
            motor.set(0.5F);
            svcSleepThread(static_cast<s64>((ok ? 200 : 150) * kMillisecond));
            motor.set(0);
            if (i + 1 < pulses) svcSleepThread(static_cast<s64>(100 * kMillisecond));
        }
    }
    if (sound) {
        playNotes(ok ? std::vector<Note>{{880, 0.15}, {1175, 0.35}} : std::vector<Note>{{440, 0.2}, {294, 0.45}});
    }
}

std::uint32_t sleepConsole() {
    return appletRequestToSleep();
}

} // namespace platform
