#pragma once
#include <cstdint>

namespace be {
class AudioDevice final {
    bool initialized_ = false;
    uint32_t id_ = 0;
public:
    AudioDevice();
    ~AudioDevice();
    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;
    uint32_t id() const { return id_; }
    bool available() const { return id_ != 0; }
};
} // namespace be
