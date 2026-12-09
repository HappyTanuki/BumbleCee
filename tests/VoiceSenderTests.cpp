#include <Audio/VoiceSender.hpp>

#include <cstdint>
#include <cstring>
#include <iostream>
#include <span>

namespace {
class RecordingSink final : public bumbleBee::VoicePacketSink {
public:
    bool terminating() const override { return false; }
    bool ready() const override { return true; }

    void sendOpus(std::span<const uint8_t> packet) override {
        if (packet.size() >= 8 &&
            (!std::memcmp(packet.data(), "OpusHead", 8) ||
             !std::memcmp(packet.data(), "OpusTags", 8))) {
            metadataWasSent = true;
        }
        ++packetCount;
    }

    int packetCount{0};
    bool metadataWasSent{false};
};
}

int main() {
    RecordingSink sink;
    bumbleBee::VoiceSender sender;
    const bumbleBee::VoiceSendResult result = sender.send(
        TEST_FIXTURE_PATH,
        sink,
        [] { return true; }
    );

    if (result != bumbleBee::VoiceSendResult::Eof) {
        std::cerr << "sender did not report EOF\n";
        return 1;
    }
    if (sink.packetCount == 0) {
        std::cerr << "sender emitted no audio packets\n";
        return 2;
    }
    if (sink.metadataWasSent) {
        std::cerr << "Ogg metadata was sent as audio\n";
        return 3;
    }
    return 0;
}
