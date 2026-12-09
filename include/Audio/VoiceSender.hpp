#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>

namespace bumbleBee {

class VoicePacketSink {
public:
    virtual ~VoicePacketSink() = default;
    virtual bool terminating() const = 0;
    virtual bool ready() const = 0;
    virtual void sendOpus(std::span<const uint8_t> packet) = 0;
};

enum class VoiceSendResult {
    Eof,
    Cancelled,
    SourceError
};

class VoiceSender {
public:
    VoiceSendResult send(
        const std::filesystem::path& source,
        VoicePacketSink& sink,
        const std::function<bool()>& continueSending
    ) const;
};

}
