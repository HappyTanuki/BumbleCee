#include <Audio/VoicePacketPump.hpp>

#include <filesystem>
#include <iostream>

int main() {
    bumbleBee::VoicePacketPump pump;
    if (!pump.open(TEST_FIXTURE_PATH, 7)) {
        std::cerr << "fixture open failed\n";
        return 1;
    }

    const auto first = pump.next(7);
    if (first.status != bumbleBee::PumpStatus::Packet || first.packet.empty() || first.durationMs == 0) {
        std::cerr << "first timed audio packet missing\n";
        return 2;
    }
    if (first.packet.size() >= 8 &&
        (std::string(first.packet.begin(), first.packet.begin() + 8) == "OpusHead" ||
         std::string(first.packet.begin(), first.packet.begin() + 8) == "OpusTags")) {
        std::cerr << "container header leaked\n";
        return 3;
    }

    if (pump.next(8).status != bumbleBee::PumpStatus::Stale) {
        std::cerr << "stale generation accepted\n";
        return 4;
    }

    auto result = pump.next(7);
    while (result.status == bumbleBee::PumpStatus::Packet)
        result = pump.next(7);
    if (result.status != bumbleBee::PumpStatus::Eof) {
        std::cerr << "EOF missing\n";
        return 5;
    }
    return 0;
}
