#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <vector>

namespace bumbleBee {

enum class PumpStatus { Packet, Eof, Stale, SourceError };

struct PumpResult {
    PumpStatus status{PumpStatus::SourceError};
    std::vector<uint8_t> packet;
    uint64_t durationMs{0};
};

struct TimedOpusPacket {
    std::vector<uint8_t> bytes;
    uint64_t durationMs{0};
};

class VoicePacketPump {
public:
    bool open(const std::filesystem::path& source, uint64_t generation);
    PumpResult next(uint64_t generation);
    void reset();

private:
    std::mutex mutex_;
    uint64_t generation_{0};
    std::vector<TimedOpusPacket> packets_;
    std::size_t cursor_{0};
    bool open_{false};
};

}
